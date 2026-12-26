// Copyright 2008 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Core/Core.h"
#include "Common/BigPicture/PresentationState.h"

#include <algorithm>
#include <atomic>
#include <functional>
#include <future>
#include <mutex>
#include <optional>
#include <queue>
#include <utility>
#include <variant>

#include <fmt/chrono.h>
#include <fmt/format.h>

#ifdef _WIN32
#include <windows.h>
#endif

#include "AudioCommon/AudioCommon.h"

#include "Common/Assert.h"
#include "Common/TimeUtil.h"
#include "Core/HW/AddressSpace.h"
#include "Common/CPUDetect.h"
#include "Common/CommonPaths.h"
#include "Common/CommonTypes.h"
#include "Common/FatFsUtil.h"
#include "Common/FileUtil.h"
#include "Common/Logging/Log.h"
#include "Common/MsgHandler.h"
#include "Common/ScopeGuard.h"
#include "Common/StringUtil.h"
#include "Common/Thread.h"
#include "Common/TimeUtil.h"
#include "Common/Version.h"

#include "Core/AchievementManager.h"
#include "Core/Boot/Boot.h"
#include "Core/BootManager.h"
#include "Core/CPUThreadConfigCallback.h"
#include "Core/CommonTitles.h"
#include "Core/Config/MainSettings.h"
#include "Core/ConfigManager.h"
#include "Core/CoreTiming.h"
#include "Core/DSPEmulator.h"
#include "Core/DolphinAnalytics.h"
#include "Core/FifoPlayer/FifoPlayer.h"
#include "Core/FreeLookManager.h"
#include "Core/HLE/HLE.h"
#include "Core/HW/CPU.h"
#include "Core/HW/DSP.h"
#include "Core/HW/EXI/EXI.h"
#include "Core/HW/GBAPad.h"
#include "Core/HW/GCKeyboard.h"
#include "Core/HW/GCMemcard/CloudSync.h"
#include "Core/HW/GCPad.h"
#include "Core/HW/HW.h"
#include "Core/HW/SystemTimers.h"
#include "Core/HW/VideoInterface.h"
#include "Core/HW/Wiimote.h"
#include "Core/Host.h"
#include "Core/IOS/IOS.h"
#include "Core/MemTools.h"
#include "Core/Movie.h"
#include "Core/NetPlayClient.h"
#include "Core/NetPlayProto.h"
#include "Core/PatchEngine.h"
#include "Core/PowerPC/GDBStub.h"
#include "Core/PowerPC/JitInterface.h"
#include "Core/PowerPC/MMU.h"
#include "Core/PowerPC/PowerPC.h"
#include "Core/State.h"
#include "Core/System.h"
#include "Core/TimePlayed.h"
#include "Core/WiiRoot.h"

//#include "Core/LocalPlayers.h"
#include "Core/LocalPlayersConfig.h"


#ifdef USE_MEMORYWATCHER
#include "Core/MemoryWatcher.h"
#endif

#include "DiscIO/RiivolutionPatcher.h"
#include "Core/MSB_StatTracker.h"
#include "Core/MSB_GenerateQuickMatchSetupGeckoCode.h"

#include "InputCommon/ControlReference/ControlReference.h"
#include "InputCommon/ControllerInterface/ControllerInterface.h"
#include "InputCommon/GCAdapter.h"

#include "VideoCommon/AsyncRequests.h"
#include "VideoCommon/Fifo.h"
#include "VideoCommon/FrameDumper.h"
#include "VideoCommon/OnScreenDisplay.h"
#include "VideoCommon/PerformanceMetrics.h"
#include "VideoCommon/VideoBackendBase.h"
#include "VideoCommon/VideoEvents.h"
#include "VideoCommon/VideoConfig.h"

#include "Common/TagSet.h"
#include "Core/GeckoCodeConfig.h"

namespace Core
{
static bool s_wants_determinism;

// Declarations and definitions
static std::thread s_emu_thread;
static Common::HookableEvent<Core::State> s_state_changed_event;

static bool s_is_throttler_temp_disabled = false;
static bool s_frame_step = false;
static std::atomic<bool> s_stop_frame_step;

// Threads other than the CPU thread must hold this when taking on the role of the CPU thread.
// The CPU thread is not required to hold this when doing normal work, but must hold it if writing
// to s_state.
static std::recursive_mutex s_core_mutex;

// The value Paused is never stored in this variable. The core is considered to be in
// the Paused state if this variable is Running and the CPU reports that it's stepping.
static std::atomic<State> s_state = State::Uninitialized;
static std::optional<TagSet> tagset_local = std::nullopt;
static std::optional<TagSet> tagset_netplay = std::nullopt;
static bool previousContactMade = false;
static bool runNetplayGameFunctions = true;

static int avgPing = 0;
static int nPing = 0;
static int nLagSpikes = 0;
static int previousPing = 50;

static int draftTimer = 0;
static int nextGolferID = 0;

#ifdef USE_MEMORYWATCHER
static std::unique_ptr<MemoryWatcher> s_memory_watcher;
#endif

static void Callback_FramePresented(const PresentInfo& present_info);
static std::unique_ptr<StatTracker> s_stat_tracker;
static GameName mGameBeingPlayed = GameName::UnknownGame;
static const std::map<std::string, GameName> mGameMap = {
    {"GYQE01", GameName::MarioBaseball},
    {"GFTE01", GameName::ToadstoolTour},
    {"GFTJ01", GameName::ToadstoolTour},
    {"GFTP01", GameName::ToadstoolTour},
};

struct HostJob
{
  std::function<void(Core::System&)> job;
  bool run_after_stop;
};
static std::mutex s_host_jobs_lock;
static std::queue<HostJob> s_host_jobs_queue;

static thread_local bool tls_is_cpu_thread = false;
static thread_local bool tls_is_gpu_thread = false;

static void EmuThread(Core::System& system, std::unique_ptr<BootParameters> boot,
                      WindowSystemInfo wsi);

bool GetIsThrottlerTempDisabled()
{
  return s_is_throttler_temp_disabled;
}

void SetIsThrottlerTempDisabled(bool disable)
{
  s_is_throttler_temp_disabled = disable;
}

void FrameUpdateOnCPUThread()
{
  if (NetPlay::IsNetPlayRunning() && Core::IsRunningOrStarting(Core::System::GetInstance()))
  {
    if (mGameBeingPlayed != GameName::MarioBaseball)
      NetPlay::NetPlayClient::SendTimeBase();

    else if (s_stat_tracker)
    {
      // Figure out if client is hosting via netplay settings. Could use local player as well
      //bool is_hosting = NetPlay::GetNetSettings().m_IsHosting;
      std::string opponent_name = "";
      /*
      for (auto player : NetPlay::NetPlayClient::GetPlayers()){
        if (!NetPlay::NetPlayClient::IsLocalPlayer(player.pid)){
          opponent_name = player.name;
          break;
        }
      }*/
      s_stat_tracker->setNetplaySession(true, opponent_name);
    }
  }
  else if (s_stat_tracker && mGameBeingPlayed == GameName::MarioBaseball)
  {
    s_stat_tracker->setNetplaySession(false);
  }
}

// this function is called from PatchEngine.cpp (ApplyFramePatches()) safely
// we can do memory reads/writes without worrying
// anything that needs to read or write to memory should be getting run from here
void RunRioFunctions(const Core::CPUThreadGuard& guard)
{
  auto& system = Core::System::GetInstance();
  u64 frame = system.GetMovie().GetCurrentFrame();

  if (mGameBeingPlayed == GameName::MarioBaseball)
  {
    s_stat_tracker->Run(guard);

    // Boot to main menu if there is an active tagset
    if (PowerPC::MMU::HostRead<u16>(guard, aRelState) == 0 && isTagSetActive())
    {
      PowerPC::MMU::HostWrite<u32>(guard, 0x38600005, 0x8063F964);
    }
    if (PowerPC::MMU::HostRead<u32>(guard, aGameId) == 0)
    {
      runNetplayGameFunctions = true;
    }

    if (NetPlay::IsNetPlayRunning())
    {
      // send checksum for desync detection
      if (frame % 60)
      {
        u8 checksumId = (frame / 60) & 0xF;
        u32 checksum = PowerPC::MMU::HostRead<u32>(guard, 0x802EBFB8);
        // TODO: ProjectRio NetPlay: NetPlay::NetPlayClient::SendChecksum(checksumId, frame, checksum);
      }
      if (runNetplayGameFunctions)
      {
        SetNetplayerUserInfo();
        // TODO: ProjectRio NetPlay: NetPlay::NetPlayClient::SendGameID(PowerPC::MMU::HostRead<u32>(guard, aGameId));
        runNetplayGameFunctions = false;
      }
    }
    SetAvgPing(guard);
    if (frame % 60 == 0) // if it's the 1st frame of second
      RunDraftTimer(guard);
  }

  DisplayPlayerNames(guard);
  if (Gecko::isLoadingFromHUD)
    MSBQuickMatchBattingOrderMsg(guard, Gecko::HUDState);
  AutoGolfMode(guard);
  TrainingMode(guard);
}

void OnFrameEnd(Core::System& system)
{
#ifdef USE_MEMORYWATCHER
  if (s_memory_watcher)
  {
    ASSERT(IsCPUThread());
    const CPUThreadGuard guard(system);

    s_memory_watcher->Step(guard);
  }
#endif
}

void AutoGolfMode(const Core::CPUThreadGuard& guard)
{
  switch (mGameBeingPlayed) {
  case GameName::MarioBaseball:
    MSSBCalculateNextGolfer(guard, nextGolferID);
    break;
  case GameName::ToadstoolTour:
    MGTTCalculateNextGolfer(guard, nextGolferID);
    break;
  }
}

void MSSBCalculateNextGolfer(const Core::CPUThreadGuard& guard, int& nextGolfer)
{
  u8 BatterPort = PowerPC::MMU::HostRead<u8>(guard, aBatterPort);
  u8 FielderPort = PowerPC::MMU::HostRead<u8>(guard, aFielderPort);
  bool isField = PowerPC::MMU::HostRead<u8>(guard, aIsField) == 1;

  // means game hasn't started yet
  if (BatterPort == 0)
    return;

  // makes the player who paused the golfer
  if (PowerPC::MMU::HostRead<u8>(guard, aWhoPaused) == 2)
    isField = true;

  // add minigame functionality
  int minigameId = PowerPC::MMU::HostRead<u8>(guard, aMinigameID);
  if (minigameId == 3 || minigameId == 1)
  {
    BatterPort = PowerPC::MMU::HostRead<u8>(guard, aBarrelBatterPort) + 1;
    isField = false;
  }
  else if (minigameId == 2)
  {
    FielderPort = PowerPC::MMU::HostRead<u8>(guard, aWallBallPort) + 1;
    isField = true;
  }

  // evaluate which player should be golfer here
  nextGolfer = isField ? FielderPort - 1 : BatterPort - 1;  // subtract 1 since m_pad_map uses 0->3 instead of 1->4
}

void MGTTCalculateNextGolfer(const Core::CPUThreadGuard& guard, int& nextGolfer)
{
  u8 golferIndex = PowerPC::MMU::HostRead<u8>(guard, aCurrentGolfer);
  switch(golferIndex) {
    case 0:
      nextGolfer = PowerPC::MMU::HostRead<u8>(guard, aPlayer1Port);
      break;
    case 1: 
      nextGolfer = PowerPC::MMU::HostRead<u8>(guard, aPlayer2Port);
      break;
    case 2:
      nextGolfer = PowerPC::MMU::HostRead<u8>(guard, aPlayer3Port);
      break;
    case 3:
      nextGolfer = PowerPC::MMU::HostRead<u8>(guard, aPlayer4Port);
      break;
    default:
      break;
  }
}

bool IsGolfMode()
{
  bool out = false;
  if (NetPlay::IsNetPlayRunning())
    out = false; // TODO: ProjectRio NetPlay: NetPlay::NetPlayClient::isGolfMode();

  return out;
}

// TODO: add stats for the following: base runner coordinates; ball coords frame before being caught, character coords after diving/jumping/wall jumping
void TrainingMode(const Core::CPUThreadGuard& guard)
{
  // if training mode config is on and not ranked netplay
  // using this feature on ranked can be considered an unfair advantage
  if (!g_ActiveConfig.bTrainingModeOverlay || isTagSetActive())
    return;

  if (mGameBeingPlayed == GameName::MarioBaseball)
  {
    // bool isPitchThrown = PowerPC::MMU::HostRead<u8>(0x80895D6C) == 1 ? true : false;
    bool isField = PowerPC::MMU::HostRead<u8>(guard, aIsField) == 1 ? true : false;
    bool isInGame = PowerPC::MMU::HostRead<u8>(guard, aIsInGame) == 1 ? true : false;
    bool ContactMade = PowerPC::MMU::HostRead<u8>(guard, aContactMade) == 1 ? true : false;

    // Batting Training Mode stats
    if (ContactMade && !previousContactMade)
    {
      u8 BatterPort = PowerPC::MMU::HostRead<u8>(guard, aBatterPort);
      if (BatterPort > 0)
        BatterPort--;
      u32 stickDirectionAddr = 0x8089392D + (0x10 * BatterPort);
      float contactQuality = std::bit_cast<float>(PowerPC::MMU::HostRead<u32>(guard, aAB_ContactQuality));
      u16 contactFrame = PowerPC::MMU::HostRead<u16>(guard, aContactFrame);
      u8 typeOfContact_Value = PowerPC::MMU::HostRead<u8>(guard, aTypeOfContact);
      std::string typeOfContact;
      u8 inputDirection_Value = PowerPC::MMU::HostRead<u8>(guard, stickDirectionAddr) & 0xF;
      std::string inputDirection;
      int chargeUp =
          static_cast<int>(roundf(u32ToFloat(PowerPC::MMU::HostRead<u32>(guard, aChargeUp)) * 100));
      int chargeDown = static_cast<int>(
          roundf(u32ToFloat(PowerPC::MMU::HostRead<u32>(guard, aChargeDown)) * 100));

      float angle = roundf((float)PowerPC::MMU::HostRead<u16>(guard, aBallAngle) * 36000 / 4096) /
                    100;  // 0x400 == 90°, 0x800 == 180°, 0x1000 == 360°
      float xVelocity =
          roundf(u32ToFloat(PowerPC::MMU::HostRead<u32>(guard, aBallVelocity_X)) * 6000) /
          100;  // * 60 cause default units are meters per frame
      float yVelocity =
          roundf(u32ToFloat(PowerPC::MMU::HostRead<u32>(guard, aBallVelocity_Y)) * 6000) / 100;
      float zVelocity =
          roundf(u32ToFloat(PowerPC::MMU::HostRead<u32>(guard, aBallVelocity_Z)) * 6000) / 100;
      float netVelocity = vectorMagnitude(xVelocity, yVelocity, zVelocity);

      // convert type of contact to string
      if (typeOfContact_Value == 0)
        typeOfContact = "Sour - Left";
      else if (typeOfContact_Value == 1)
        typeOfContact = "Nice - Left";
      else if (typeOfContact_Value == 2)
        typeOfContact = "Perfect";
      else if (typeOfContact_Value == 3)
        typeOfContact = "Nice - Right";
      else  // typeOfContact_Value == 4
        typeOfContact = "Sour - Right";

      // convert input direction to string
      if (inputDirection_Value == 0)
        inputDirection = "None";
      else if (inputDirection_Value == 1)
        inputDirection = "Left";
      else if (inputDirection_Value == 2)
        inputDirection = "Right";
      else if (inputDirection_Value == 4)
        inputDirection = "Down";
      else if (inputDirection_Value == 8)
        inputDirection = "Up";
      else if (inputDirection_Value == 5)
        inputDirection = "Down/Left";
      else if (inputDirection_Value == 9)
        inputDirection = "Up/Left";
      else if (inputDirection_Value == 6)
        inputDirection = "Down/Right";
      else if (inputDirection_Value == 10)
        inputDirection = "Up/Right";
      else if (inputDirection_Value == 3)
        inputDirection = "Left/Right";
      else if (inputDirection_Value == 12)
        inputDirection = "Up/Down";
      else
        inputDirection = "Unknown";

      int totalCharge;
      chargeUp == 100 ? totalCharge = chargeDown : totalCharge = chargeUp;

      OSD::AddTypedMessage(OSD::MessageType::TrainingModeBatting,
                           fmt::format("Batting Data:                    \n"
                                       "Contact Frame:  {}\n"
                                       "Type of Contact:  {}\n"
                                       "Contact Quality: {}\n"
                                       "Input Direction:  {}\n"
                                       "Charge Percent:  {}%\n"
                                       "Ball Angle:  {}°\n\n"
                                       "Exit Velocities:  \n"
                                       "X :  {} m/s  -->  {} mph\n"
                                       "Y:  {} m/s  -->  {} mph\n"
                                       "Z :  {} m/s  -->  {} mph\n"
                                       "Net:  {} m/s  -->  {} mph",
                                       contactFrame, typeOfContact, contactQuality, inputDirection,
                                       totalCharge, angle, xVelocity, ms_to_mph(xVelocity),
                                       yVelocity, ms_to_mph(yVelocity), zVelocity,
                                       ms_to_mph(zVelocity), netVelocity, ms_to_mph(netVelocity)),
                           8000);  // message time & color
    }

    // Coordinate data
    if (isInGame)
    {
      float BallPos_X =
          roundf(u32ToFloat(PowerPC::MMU::HostRead<u32>(guard, aBallPosition_X)) * 100) / 100;
      float BallPos_Y =
          roundf(u32ToFloat(PowerPC::MMU::HostRead<u32>(guard, aBallPosition_Y)) * 100) / 100;
      float BallPos_Z =
          roundf(u32ToFloat(PowerPC::MMU::HostRead<u32>(guard, aBallPosition_Z)) * 100) / 100;
      float BallVel_X =
          isField ?
              roundf(u32ToFloat(PowerPC::MMU::HostRead<u32>(guard, aBallVelocity_X)) * 6000) / 100 :
              roundf(u32ToFloat(PowerPC::MMU::HostRead<u32>(guard, aPitchedBallVelocity_X)) * 6000) /
                  100;
      float BallVel_Y =
          isField ? RoundZ(u32ToFloat(PowerPC::MMU::HostRead<u32>(guard, aBallVelocity_Y)) * 6000) /
                        100 :  // floor small decimal to prevent weirdness
              RoundZ(u32ToFloat(PowerPC::MMU::HostRead<u32>(guard, aPitchedBallVelocity_Y)) * 6000) /
                  100;
      float BallVel_Z =
          isField ?
              roundf(u32ToFloat(PowerPC::MMU::HostRead<u32>(guard, aBallVelocity_Z)) * 6000) / 100 :
              roundf(u32ToFloat(PowerPC::MMU::HostRead<u32>(guard, aPitchedBallVelocity_Z)) * 6000) /
                  100;
      float BallVel_Net = roundf(vectorMagnitude(BallVel_X, BallVel_Y, BallVel_Z) * 100) / 100;

      int baseOffset = 0x268 * PowerPC::MMU::HostRead<u8>(
                                   guard, 0x80892801);  // used to get offsed for baseFielderAddr
      u32 baseFielderAddr = 0x8088F368 + baseOffset;    // 0x0 == x; 0x8 == y; 0xc == z

      float FielderPos_X =
          roundf(u32ToFloat(PowerPC::MMU::HostRead<u32>(guard, baseFielderAddr)) * 100) / 100;
      float FielderPos_Y =
          roundf(u32ToFloat(PowerPC::MMU::HostRead<u32>(guard, baseFielderAddr + 0xc)) * 100) / 100;
      float FielderPos_Z =
          roundf(u32ToFloat(PowerPC::MMU::HostRead<u32>(guard, baseFielderAddr + 0x8)) * 100) / 100;
      float FielderVel_X =
          roundf(u32ToFloat(PowerPC::MMU::HostRead<u32>(guard, baseFielderAddr + 0x30)) * 6000) /
          100;
      // float FielderVel_Y = roundf(u32ToFloat(PowerPC::MMU::HostRead<u32>(baseFielderAddr + 0x15C))
      // * 6000) / 100; // this addr is wrong
      float FielderVel_Z =
          roundf(u32ToFloat(PowerPC::MMU::HostRead<u32>(guard, baseFielderAddr + 0x34)) * 6000) /
          100;
      float FielderVel_Net =
          roundf(vectorMagnitude(FielderVel_X, 0 /*FielderVel_Y*/, FielderVel_Z) * 100) / 100;

      OSD::AddTypedMessage(
          OSD::MessageType::TrainingModeBallCoordinates,
          fmt::format("Ball Coordinates:                \n"
                      "X:  {}\n"
                      "Y:  {}\n"
                      "Z:  {}\n\n"
                      "Ball Velocity:  \n"
                      "X:  {} m/s  -->  {} mph\n"
                      "Y:  {} m/s  -->  {} mph\n"
                      "Z:  {} m/s  -->  {} mph\n"
                      "Net:  {} m/s  -->  {} mph\n",
                      BallPos_X, BallPos_Y, BallPos_Z, BallVel_X, ms_to_mph(BallVel_X), BallVel_Y,
                      ms_to_mph(BallVel_Y), BallVel_Z, ms_to_mph(BallVel_Z), BallVel_Net,
                      ms_to_mph(BallVel_Net)),
          200, OSD::Color::CYAN);  // short time cause we don't want this info to linger

      OSD::AddTypedMessage(OSD::MessageType::TrainingModeFielderCoordinates,
                           fmt::format("Fielder Coordinates:             \n"
                                       "X:  {}\n"
                                       "Y:  {}\n"
                                       "Z:  {}\n\n"
                                       "Fielder Velocity: \n"
                                       "X:  {} m/s  -->  {} mph\n"
                                       //"Y:  {} m/s  -->  {} mph\n"
                                       "Z:  {} m/s  -->  {} mph\n"
                                       "Net:  {} m/s  -->  {} mph",
                                       FielderPos_X, FielderPos_Y, FielderPos_Z, FielderVel_X,
                                       ms_to_mph(FielderVel_X),
                                       // FielderVel_Y, ms_to_mph(FielderVel_Y),
                                       FielderVel_Z, ms_to_mph(FielderVel_Z), FielderVel_Net,
                                       ms_to_mph(FielderVel_Net)),
                           200, OSD::Color::CYAN);
    }

    previousContactMade = ContactMade;
  }
  else if (mGameBeingPlayed == GameName::ToadstoolTour)
  {
    float DistanceRemainingToHole = std::bit_cast<float>(PowerPC::MMU::HostRead<u32>(guard, aDistanceRemainingToHole));
    int ShotAccuracy = PowerPC::MMU::HostRead<u32>(guard, aShotAccuracy);
    u32 PowerMeterDistance = PowerPC::MMU::HostRead<u32>(guard, aPowerMeterDistance);
    float CurrentShotAimAngle = std::bit_cast<float>(PowerPC::MMU::HostRead<u32>(guard, aCurrentShotAimAngle));
    float SimLineEndpointX = std::bit_cast<float>(PowerPC::MMU::HostRead<u32>(guard, aSimLineEndpointX));
    float SimLineEndpointZ = std::bit_cast<float>(PowerPC::MMU::HostRead<u32>(guard, aSimLineEndpointZ));
    float SimLineEndpointY = std::bit_cast<float>(PowerPC::MMU::HostRead<u32>(guard, aSimLineEndpointY));
    int PreShotVerticalAdjustment = PowerPC::MMU::HostRead<u32>(guard, aPreShotVerticalAdjustment);
    int PreShotHorizontalAdjustment =
        PowerPC::MMU::HostRead<u32>(guard, aPreShotHorizontalAdjustment);
    int ActiveShotVerticalAdjustment =
        PowerPC::MMU::HostRead<u32>(guard, aActiveShotVerticalAdjustment);
    int ActiveShotHorizontalAdjustment =
        PowerPC::MMU::HostRead<u32>(guard, aActiveShotHorizontalAdjustment);

    OSD::AddTypedMessage(OSD::MessageType::TrainingModeGolfing,
                         fmt::format("Golf Training Mode:                    \n"
                                     "Distance to Hole:  {}\n"
                                     "Shot Aim Angle:  {}\n"
                                     "Vertical Adj:  {} / {}\n"
                                     "Horizontal Adj:  {} / {}\n"
                                     "Shot Accuracy:  {}\n"
                                     "Power Meter Accuracy:  {}\n"
                                     "Ball Sim Aim X:  {}\n"
                                     "Ball Sim Aim Y:  {}\n"
                                     "Ball Sim Aim Z:  {}\n",
                                     DistanceRemainingToHole, CurrentShotAimAngle,
                                     PreShotVerticalAdjustment, ActiveShotVerticalAdjustment,
                                     PreShotHorizontalAdjustment, ActiveShotHorizontalAdjustment,
                                     ShotAccuracy, PowerMeterDistance, SimLineEndpointX,
                                     SimLineEndpointY, SimLineEndpointZ),
                         8000);  // message time & color
  }
}

void DisplayPlayerNames(const Core::CPUThreadGuard& guard)
{
  if (!g_ActiveConfig.bShowPlayerNames)
    return;

  std::string P1 = LocalPlayers::m_local_player_1.GetUsername();
  std::string P2 = LocalPlayers::m_local_player_2.GetUsername();
  std::string P3 = LocalPlayers::m_local_player_3.GetUsername();
  std::string P4 = LocalPlayers::m_local_player_4.GetUsername();
  std::vector<std::string> LocalPlayerList{P1, P2, P3, P4};
  std::array<u32, 4> portColor = {
      {OSD::Color::RED, OSD::Color::BLUE, OSD::Color::YELLOW, OSD::Color::GREEN}};

  switch (mGameBeingPlayed)
  {
  case GameName::MarioBaseball:
  {
    u8 BatterPort = PowerPC::MMU::HostRead<u8>(guard, aBatterPort);
    u8 FielderPort = PowerPC::MMU::HostRead<u8>(guard, aFielderPort);
    if (BatterPort == 0 || FielderPort == 0)  // game hasn't started yet; do not continue func
      break;

    // subtract 1 from each port so they can be used as indeces in the arrays
    BatterPort--;
    FielderPort--;

    std::string batterName = "";
    std::string fielderName = "";

    // Run using NetPlay Nicknames
    if (NetPlay::IsNetPlayRunning())
    {
      batterName = ""; // TODO: ProjectRio NetPlay: NetPlay::NetPlayClient::GetNetplayNames(BatterPort);
      fielderName = ""; // TODO: ProjectRio NetPlay: NetPlay::NetPlayClient::GetNetplayNames(FielderPort);
    }
    // Run using Local Players
    else
    {
      if (BatterPort < 4)
        batterName = LocalPlayerList[BatterPort];
      if (FielderPort < 4)
        fielderName = LocalPlayerList[FielderPort];
    }

    // check for valid user
    if (batterName != "")
    {
      OSD::AddTypedMessage(OSD::MessageType::CurrentBatter, fmt::format("B: {}", batterName),
                           OSD::Duration::SHORT, portColor[BatterPort]);
    }

    // check for valid user
    if (fielderName != "")
    {
      OSD::AddTypedMessage(OSD::MessageType::CurrentFielder,
                           fmt::format("F: {}", fielderName), OSD::Duration::SHORT,
                           portColor[FielderPort]);
    }

    break;
  }
  case GameName::ToadstoolTour:
  {
    if (PowerPC::MMU::HostRead<u8>(guard, aIsGolfMatch) == 0)
      break;

    u8 GolferPort = PowerPC::MMU::HostRead<u8>(guard, aCurrentGolfer);
    switch (GolferPort)
    {
    case 0:
      GolferPort = PowerPC::MMU::HostRead<u8>(guard, aPlayer1Port);
      break;
    case 1:
      GolferPort = PowerPC::MMU::HostRead<u8>(guard, aPlayer2Port);
      break;
    case 2:
      GolferPort = PowerPC::MMU::HostRead<u8>(guard, aPlayer3Port);
      break;
    case 3:
      GolferPort = PowerPC::MMU::HostRead<u8>(guard, aPlayer4Port);
      break;
    default:
      break;
    }
    std::string GolferName = "";

    if (NetPlay::IsNetPlayRunning())
    {
      GolferName = ""; // TODO: ProjectRio NetPlay: NetPlay::NetPlayClient::GetNetplayNames(GolferPort);
    }
    else if (GolferPort < 4)
    {
      GolferName = LocalPlayerList[GolferPort];
    }

    // check for valid user
    if (GolferName != "")
    {
      OSD::AddTypedMessage(OSD::MessageType::CurrentBatter, fmt::format("Golfer: {}", GolferName),
                           OSD::Duration::SHORT, portColor[GolferPort]);
    }
    break;
  }
  }
}

void RunDraftTimer(const Core::CPUThreadGuard& guard)
{
  u8 scene = PowerPC::MMU::HostRead<u8>(guard, aSceneId);

  if (scene < 0x9)
    draftTimer = 0;

  else if (scene < 0xC) // pause clock after draft
  {
    draftTimer++;
    u32 draftMinutes = draftTimer / 60;
    u32 draftSeconds = draftTimer % 60;
    if (g_ActiveConfig.bDraftTimer)
    {
      if (draftSeconds >= 10)
      {
        OSD::AddTypedMessage(OSD::MessageType::DraftTimer,
                             fmt::format("Draft:  {}:{}", draftMinutes, draftSeconds), 2000);
      }
      else
      {
        OSD::AddTypedMessage(OSD::MessageType::DraftTimer,
                             fmt::format("Draft:  {}:0{}", draftMinutes, draftSeconds), 2000);
      }
    }
  }
}

void MSBQuickMatchBattingOrderMsg(const Core::CPUThreadGuard& guard, MSBQuickMatchGameState& state)
{
  // Validate state has been initialized
  if (!state.firstBatter.has_value())
  {
    INFO_LOG_FMT(COMMON, "State.firstBatter doesn't have value - no message");
    return;
  }

  // make batting order message if not in-game
  RelNumber rel = static_cast<RelNumber>(PowerPC::MMU::HostRead<u16>(guard, aRelNumber));
  if (rel == RelNumber::MainMenu)
  {
    // create message
    OSD::AddTypedMessage
    (
      OSD::MessageType::QuickMatchBattingOrder,
      fmt::format
      (
        "Quick Match Setup V1 \n"
        "The match will load to 1 pitch before the crash.\n"
        "Everything will be set automatically.\n"
        "Just press A and ignore the graphics.\n"
      ), 
      OSD::Duration::NORMAL,
      OSD::Color::BLUE
    );
  }
}

// rounds to 2 decimal places
float u32ToFloat(u32 value)
{
  union{
    u32 num;
    float fnum;
  } float_converter;
  
  float_converter.num = value;
  return float_converter.fnum;
}

float ms_to_mph(float MetersPerSecond)
{
  return roundf(MetersPerSecond * 223.7) / 100;
}

float vectorMagnitude(float x, float y, float z)
{
  float sum = pow(x, 2) + pow(y, 2) + pow(z, 2);
  return roundf(sqrt(sum) * 100) / 100;
}

float RoundZ(float num)
{
  if (num < 50 && num > -50)
    num = 0;
  return roundf(num);
}

void SetAvgPing(const Core::CPUThreadGuard& guard)
{
  if (!NetPlay::IsNetPlayRunning())
    return;

  // checks if GameID is set and that the end game flag hasn't been hit yet
  bool inGame = PowerPC::MMU::HostRead<u32>(guard, aGameId) != 0 /*&& PowerPC::MMU::HostRead<u8>(aEndOfGameFlag) == 0*/ ?
                    true :
                    false;
  if (!inGame) {
    avgPing = 0;
    nPing = 0;
    nLagSpikes = 0;
    previousPing = 50;
    return;
  }
  int currentPing = 0; // TODO: ProjectRio NetPlay: NetPlay::NetPlayClient::sGetPlayersMaxPing();
  nPing += 1;
  avgPing = ((avgPing * (nPing - 1)) + currentPing) / nPing;

  // "Lag Spike" definition; currently just checks if ping is more than 150
  // should probably make a better definition in the future
  if (currentPing >= avgPing * 2 && currentPing >= 40 && previousPing <= avgPing * 1.2) {
    nLagSpikes += 1;
  }
  previousPing = currentPing;

  // tell the stat tracker what the new avg ping is
  if (s_stat_tracker)
  {
    s_stat_tracker->setAvgPing(avgPing);
    s_stat_tracker->setLagSpikes(nLagSpikes);
  }
}

void SetNetplayerUserInfo()
{
  // tell the stat tracker who the players are
  if (s_stat_tracker)
  {
    // TODO: ProjectRio NetPlay: s_stat_tracker->setNetplayerUserInfo(NetPlay::NetPlayClient::getNetplayerUserInfo());
  }
  else {
    s_stat_tracker = std::make_unique<StatTracker>();
    s_stat_tracker->init();
    // TODO: ProjectRio NetPlay: s_stat_tracker->setNetplayerUserInfo(NetPlay::NetPlayClient::getNetplayerUserInfo());
  }
}


// Display messages and return values

// Formatted stop message
std::string StopMessage(bool main_thread, std::string_view message)
{
  return fmt::format("Stop [{} {}]\t{}", main_thread ? "Main Thread" : "Video Thread",
                     Common::CurrentThreadId(), message);
}

void DisplayMessage(std::string message, int time_in_ms)
{
  if (!IsRunningOrStarting(Core::System::GetInstance()))
    return;

  // Actually displaying non-ASCII could cause things to go pear-shaped
  if (!std::ranges::all_of(message, Common::IsPrintableCharacter))
    return;

  OSD::AddMessage(std::move(message), time_in_ms);
}

bool IsRunning(Core::System& system)
{
  return s_state.load() == State::Running;
}

bool IsRunningOrStarting(Core::System& system)
{
  const State state = s_state.load();
  return state == State::Running || state == State::Starting;
}

bool IsUninitialized(Core::System& system)
{
  return s_state.load() == State::Uninitialized;
}

bool IsCPUThread()
{
  return tls_is_cpu_thread;
}

bool IsGPUThread()
{
  return tls_is_gpu_thread;
}

bool WantsDeterminism()
{
  return s_wants_determinism;
}

// This is called from the GUI thread. See the booting call schedule in
// BootManager.cpp
bool Init(Core::System& system, std::unique_ptr<BootParameters> boot, const WindowSystemInfo& wsi)
{
  std::lock_guard lock(s_core_mutex);

  if (s_emu_thread.joinable())
  {
    if (!IsUninitialized(system))
    {
      PanicAlertFmtT("Emu Thread already running");
      return false;
    }

    // The Emu Thread was stopped, synchronize with it.
    s_emu_thread.join();
  }

  // Drain any left over jobs
  HostDispatchJobs(system);

  INFO_LOG_FMT(BOOT, "Starting core = {} mode", system.IsWii() ? "Wii" : "GameCube");
  INFO_LOG_FMT(BOOT, "CPU Thread separate = {}", system.IsDualCoreMode() ? "Yes" : "No");

  // Manually reactivate the video backend in case a GameINI overrides the video backend setting.
  VideoBackendBase::PopulateBackendInfo(wsi);

  // Issue any API calls which must occur on the main thread for the graphics backend.
  WindowSystemInfo prepared_wsi(wsi);
  g_video_backend->PrepareWindow(prepared_wsi);

  // Start the emu thread
  s_state.store(State::Starting);
  s_emu_thread = std::thread(EmuThread, std::ref(system), std::move(boot), prepared_wsi);

  // initialize current game variable
  std::string game_id = SConfig::GetInstance().GetGameID();
  if (mGameMap.find(game_id) == mGameMap.end())
    mGameBeingPlayed = GameName::UnknownGame;
  else
    mGameBeingPlayed = mGameMap.at(game_id);

  return true;
}

static void ResetRumble()
{
  GCAdapter::ResetRumble();
  if (!Pad::IsInitialized())
    return;
  for (int i = 0; i < 4; ++i)
    Pad::ResetRumble(i);
}

// Called from GUI thread
void Stop(Core::System& system)  // - Hammertime!
{
  {
    std::lock_guard lock(s_core_mutex);

    const State state = s_state.load();
    if (state == State::Stopping || state == State::Uninitialized)
      return;

    s_state.store(State::Stopping);
  }

  NotifyStateChanged(State::Stopping);

  AchievementManager::GetInstance().CloseGame();

  // Dump left over jobs
  HostDispatchJobs(system);

  system.GetFifo().EmulatorState(false);

  INFO_LOG_FMT(CONSOLE, "Stop [Main Thread]\t\t---- Shutting down ----");

  // Stop the CPU
  INFO_LOG_FMT(CONSOLE, "{}", StopMessage(true, "Stop CPU"));
  system.GetCPU().Stop();

  if (system.IsDualCoreMode())
  {
    // Video_EnterLoop() should now exit so that EmuThread()
    // will continue concurrently with the rest of the commands
    // in this function. We no longer rely on Postmessage.
    INFO_LOG_FMT(CONSOLE, "{}", StopMessage(true, "Wait for Video Loop to exit ..."));
  }

  // ASSERT(Core::IsCPUThread());
  if (mGameBeingPlayed == GameName::MarioBaseball)
  {
    Core::CPUThreadGuard guard(system);

    s_stat_tracker->dumpGame(guard);
    std::cout << "Emulation stopped. Dumping game." << std::endl;
    s_stat_tracker->init();
  }
}

void DeclareAsCPUThread()
{
  tls_is_cpu_thread = true;
}

void UndeclareAsCPUThread()
{
  tls_is_cpu_thread = false;
}

void DeclareAsGPUThread()
{
  tls_is_gpu_thread = true;
}

void UndeclareAsGPUThread()
{
  tls_is_gpu_thread = false;
}

// For the CPU Thread only.
static void CPUSetInitialExecutionState(Core::System& system, bool force_paused = false)
{
  // The CPU starts in stepping state, and will wait until a new state is set before executing.
  const bool paused = SConfig::GetInstance().bBootToPause || force_paused;
  SetState(system, paused ? State::Paused : State::Running, true, true);
  Host_UpdateDisasmDialog();
}

// Create the CPU thread, which is a CPU + Video thread in Single Core mode.
static void CpuThread(Core::System& system, const std::optional<std::string>& savestate_path,
                      bool delete_savestate)
{
  if (system.IsDualCoreMode())
    Common::SetCurrentThreadName("CPU thread");
  else
    Common::SetCurrentThreadName("CPU-GPU thread");

  // This needs to be delayed until after the video backend is ready.
  DolphinAnalytics::Instance().ReportGameStart();

  // Clear performance data collected from previous threads.
  system.GetPerfMetrics().Reset();

  // The JIT need to be able to intercept faults, both for fastmem and for the BLR optimization.
  const bool exception_handler = EMM::IsExceptionHandlerSupported();
  if (exception_handler)
    EMM::InstallExceptionHandler();

#ifdef USE_MEMORYWATCHER
  s_memory_watcher = std::make_unique<MemoryWatcher>();
#endif

  if (!s_stat_tracker) {
    s_stat_tracker = std::make_unique<StatTracker>();
    s_stat_tracker->init();
    std::cout << "Init stat tracker" << std::endl;
  }

  if (savestate_path)
  {
    ::State::LoadAs(system, *savestate_path);
    if (delete_savestate)
      File::Delete(*savestate_path);
  }

  {
    std::unique_lock core_lock(s_core_mutex);

    // If s_state is Starting, change it to Running. But if it's already been set to Stopping
    // because another thread called Stop, don't change it.
    State expected = State::Starting;
    s_state.compare_exchange_strong(expected, State::Running);
  }

  {
#ifndef _WIN32
    std::string gdb_socket = Config::Get(Config::MAIN_GDB_SOCKET);
    if (!gdb_socket.empty() && !AchievementManager::GetInstance().IsHardcoreModeActive())
    {
      GDBStub::InitLocal(gdb_socket.data());
      CPUSetInitialExecutionState(system, true);
    }
    else
#endif
    {
      int gdb_port = Config::Get(Config::MAIN_GDB_PORT);
      if (gdb_port > 0 && !AchievementManager::GetInstance().IsHardcoreModeActive())
      {
        GDBStub::Init(gdb_port);
        CPUSetInitialExecutionState(system, true);
      }
      else
      {
        CPUSetInitialExecutionState(system);
      }
    }
  }

  // Start the play time tracking thread.
  std::jthread time_played_thread;
  if (Config::Get(Config::MAIN_TIME_TRACKING))
  {
    time_played_thread = std::jthread(&TimePlayed::TimeTrackerThreadFunc);
  }

  // Enter CPU run loop. When we leave it - we are done.
  system.GetCPU().Run();

#ifdef USE_MEMORYWATCHER
  s_memory_watcher.reset();
#endif

  if (exception_handler)
    EMM::UninstallExceptionHandler();

  if (GDBStub::IsActive())
  {
    INFO_LOG_FMT(CONSOLE, "{}", StopMessage(true, "Stopping GDB ..."));
    GDBStub::Deinit();
    INFO_LOG_FMT(CONSOLE, "{}", StopMessage(true, "GDB stopped."));
    INFO_LOG_FMT(GDB_STUB, "Killed by CPU shutdown");
  }
}

static void FifoPlayerThread(Core::System& system, const std::optional<std::string>& savestate_path,
                             bool delete_savestate)
{
  if (system.IsDualCoreMode())
    Common::SetCurrentThreadName("FIFO player thread");
  else
    Common::SetCurrentThreadName("FIFO-GPU thread");

  // Enter CPU run loop. When we leave it - we are done.
  if (auto cpu_core = system.GetFifoPlayer().GetCPUCore())
  {
    system.GetPowerPC().InjectExternalCPUCore(cpu_core.get());

    {
      std::lock_guard core_lock(s_core_mutex);

      // If s_state is Starting, change it to Running. But if it's already been set to Stopping
      // because another thread called Stop, don't change it.
      State expected = State::Starting;
      s_state.compare_exchange_strong(expected, State::Running);
    }

    CPUSetInitialExecutionState(system);

    system.GetCPU().Run();

    system.GetPowerPC().InjectExternalCPUCore(nullptr);
    system.GetFifoPlayer().Close();
  }
  else
  {
    PanicAlertFmt("FIFO file doesn't contain any frame, cannot playback.");
    system.GetFifoPlayer().Close();
    return;
  }
}

// Returns a RAII object for video backend initialization and deinitialization.
// Returns nullptr on failure.
[[nodiscard]] static auto GetInitializedVideoGuard(Core::System& system,
                                                   const WindowSystemInfo& wsi)
{
  using GuardType = Common::ScopeGuard<Common::MoveOnlyFunction<void()>>;
  using ReturnType = std::unique_ptr<GuardType>;

  const auto init_video = [&] {
    DeclareAsGPUThread();

    AsyncRequests::GetInstance()->SetPassthrough(!system.IsDualCoreMode());

    // Must happen on the proper thread for some video backends, e.g. OpenGL.
    return g_video_backend->Initialize(wsi);
  };

  const auto deinit_video = [] {
    // Clear on screen messages that haven't expired
    OSD::ClearMessages();

    g_video_backend->Shutdown();
  };

  if (system.IsDualCoreMode())
  {
    std::promise<bool> init_from_thread;

    // Spawn the GPU thread.
    std::thread gpu_thread{[&] {
      Common::SetCurrentThreadName("Video thread");

      const bool is_init = init_video();
      init_from_thread.set_value(is_init);

      if (!is_init)
        return;

      system.GetFifo().RunGpuLoop();
      INFO_LOG_FMT(CONSOLE, "{}", StopMessage(false, "Video Loop Ended"));

      deinit_video();
    }};

    if (init_from_thread.get_future().get())
    {
      // Return a scope guard that signals the GPU thread to stop then joins it.
      return std::make_unique<GuardType>([&, gpu_thread = std::move(gpu_thread)]() mutable {
        INFO_LOG_FMT(CONSOLE, "{}", StopMessage(true, "Wait for Video Loop to exit ..."));
        system.GetFifo().ExitGpuLoop();
        gpu_thread.join();
        INFO_LOG_FMT(CONSOLE, "{}", StopMessage(true, "GPU thread stopped."));
      });
    }

    gpu_thread.join();
  }
  else  // SingleCore mode
  {
    if (init_video())
      return std::make_unique<GuardType>(deinit_video);
  }

  return ReturnType{};
}

// Initialize and create emulation thread
// Call browser: Init():s_emu_thread().
// See the BootManager.cpp file description for a complete call schedule.
static void EmuThread(Core::System& system, std::unique_ptr<BootParameters> boot,
                      WindowSystemInfo wsi)
{
  NotifyStateChanged(State::Starting);
  Common::ScopeGuard flag_guard{[] {
    {
      std::lock_guard lock(s_core_mutex);
      s_state.store(State::Uninitialized);
    }

    NotifyStateChanged(State::Uninitialized);

    INFO_LOG_FMT(CONSOLE, "Stop\t\t---- Shutdown complete ----");
  }};

  Common::SetCurrentThreadName("Emuthread - Starting");

  // This will become the CPU thread.
  DeclareAsCPUThread();

  s_frame_step = false;

  // If settings have changed since the previous run, notify callbacks.
  CPUThreadConfigCallback::CheckForConfigChanges();

  // Switch the window used for inputs to the render window. This way, the cursor position
  // is relative to the render window, instead of the main window.
  ASSERT(g_controller_interface.IsInit());
  g_controller_interface.ChangeWindow(wsi.render_window);

  Pad::LoadConfig();
  Pad::LoadGBAConfig();
  Keyboard::LoadConfig();

  BootSessionData boot_session_data = std::move(boot->boot_session_data);
  const std::optional<std::string>& savestate_path = boot_session_data.GetSavestatePath();
  const bool delete_savestate =
      boot_session_data.GetDeleteSavestate() == DeleteSavestateAfterBoot::Yes;

  bool sync_sd_folder = system.IsWii() && Config::Get(Config::MAIN_WII_SD_CARD) &&
                        Config::Get(Config::MAIN_WII_SD_CARD_ENABLE_FOLDER_SYNC);
  if (sync_sd_folder)
  {
    sync_sd_folder = Common::SyncSDFolderToSDImage([] { return false; }, Core::WantsDeterminism());
  }

  Common::ScopeGuard sd_folder_sync_guard{[sync_sd_folder] {
    if (sync_sd_folder && Config::Get(Config::MAIN_ALLOW_SD_WRITES))
    {
      const bool sync_ok = Common::SyncSDImageToSDFolder([] { return false; });
      if (!sync_ok)
      {
        PanicAlertFmtT(
            "Failed to sync SD card with folder. All changes made this session will be "
            "discarded on next boot if you do not manually re-issue a resync in Config > "
            "Wii > SD Card Settings > {0}!",
            Common::GetStringT(Common::SD_UNPACK_TEXT));
      }
    }
  }};

  // Wiimote input config is loaded in OnESTitleChanged

  FreeLook::LoadInputConfig();

  system.GetMovie().Init(*boot);
  Common::ScopeGuard movie_guard([&system] { system.GetMovie().Shutdown(); });

  AudioCommon::InitSoundStream(system);
  Common::ScopeGuard audio_guard([&system] { AudioCommon::ShutdownSoundStream(system); });

  HW::Init(system,
           NetPlay::IsNetPlayRunning() ? &(boot_session_data.GetNetplaySettings()->sram) : nullptr);

  Common::ScopeGuard hw_guard{[&system] {
    INFO_LOG_FMT(CONSOLE, "{}", StopMessage(false, "Shutting down HW"));
    HW::Shutdown(system);
    INFO_LOG_FMT(CONSOLE, "{}", StopMessage(false, "HW shutdown"));

    // The config must be restored only after the whole HW has shut down,
    // not when it is still running.
    BootManager::RestoreConfig();

    PatchEngine::Shutdown();
    HLE::Clear();

    CPUThreadGuard guard(system);
    system.GetPowerPC().GetDebugInterface().Clear(guard);
  }};

  // In single-core mode: This holds a video backend shutdown function.
  // In dual-core mode: This holds a GPU thread stopping function (which does the backend shutdown).
  const auto video_guard = GetInitializedVideoGuard(system, wsi);
  if (!video_guard)
  {
    PanicAlertFmt("Failed to initialize video backend!");
    return;
  }

  if (cpu_info.HTT)
    Config::SetBaseOrCurrent(Config::MAIN_DSP_THREAD, cpu_info.num_cores > 4);
  else
    Config::SetBaseOrCurrent(Config::MAIN_DSP_THREAD, cpu_info.num_cores > 2);

  if (!system.GetDSP().GetDSPEmulator()->Initialize(system.IsWii(),
                                                    Config::Get(Config::MAIN_DSP_THREAD)))
  {
    PanicAlertFmt("Failed to initialize DSP emulation!");
    return;
  }

  AudioCommon::PostInitSoundStream(system);

  // Set execution state to known values (CPU/FIFO/Audio Paused)
  system.GetCPU().Break();

  // Load GCM/DOL/ELF whatever ... we boot with the interpreter core
  system.GetPowerPC().SetMode(PowerPC::CoreMode::Interpreter);

  // Determine the CPU thread function
  const auto cpu_thread_func =
      std::holds_alternative<BootParameters::DFF>(boot->parameters) ? FifoPlayerThread : CpuThread;

  std::optional<DiscIO::Riivolution::SavegameRedirect> savegame_redirect = std::nullopt;
  if (system.IsWii())
    savegame_redirect = DiscIO::Riivolution::ExtractSavegameRedirect(boot->riivolution_patches);

  {
    ASSERT(IsCPUThread());
    CPUThreadGuard guard(system);
    if (!CBoot::BootUp(system, guard, std::move(boot)))
      return;
  }

  // Initialise Wii filesystem contents.
  // This is done here after Boot and not in BootManager to ensure that we operate
  // with the correct title context since save copying requires title directories to exist.
  Common::ScopeGuard wiifs_guard{[&boot_session_data] {
    Core::CleanUpWiiFileSystemContents(boot_session_data);
    boot_session_data.InvokeWiiSyncCleanup();

    const u64 running_title_id = SConfig::GetInstance().GetTitleID();
    if (running_title_id != 0 && running_title_id != Titles::SYSTEM_MENU)
    {
      const std::string local_nand_data_path =
          Common::GetTitleDataPath(running_title_id, Common::FromWhichRoot::Configured);
      Memcard::PushWiiSaveToCloud(running_title_id, local_nand_data_path);
    }
  }};
  if (system.IsWii())
    Core::InitializeWiiFileSystemContents(savegame_redirect, boot_session_data);
  else
    wiifs_guard.Dismiss();

  // This adds the SyncGPU handler to CoreTiming, so now CoreTiming::Advance might block.
  system.GetFifo().Prepare();

  const Common::EventHook frame_presented =
      GetVideoEvents().after_present_event.Register(&Core::Callback_FramePresented);

  // Setup our core
  if (Config::Get(Config::MAIN_CPU_CORE) != PowerPC::CPUCore::Interpreter)
  {
    system.GetPowerPC().SetMode(PowerPC::CoreMode::JIT);
  }
  else
  {
    system.GetPowerPC().SetMode(PowerPC::CoreMode::Interpreter);
  }

  UpdateTitle(system);

  // Become the CPU thread.
  cpu_thread_func(system, savestate_path, delete_savestate);
}

// Set or get the running state

void SetState(Core::System& system, State state, bool report_state_change,
              bool override_achievement_restrictions)
{
  {
    std::lock_guard lock(s_core_mutex);

    // State cannot be controlled until the CPU Thread is operational
    if (s_state.load() != State::Running)
      return;

    switch (state)
    {
    case State::Paused:
#ifdef USE_RETRO_ACHIEVEMENTS
      if (!override_achievement_restrictions && !AchievementManager::GetInstance().CanPause())
        return;
#endif  // USE_RETRO_ACHIEVEMENTS
      // NOTE: GetState() will return State::Paused immediately, even before anything has
      //   stopped (including the CPU).
      system.GetCPU().SetStepping(true);  // Break
      Wiimote::Pause();
      ResetRumble();
#ifdef USE_RETRO_ACHIEVEMENTS
      AchievementManager::GetInstance().DoIdle();
#endif  // USE_RETRO_ACHIEVEMENTS
      break;
    case State::Running:
    {
      system.GetCPU().SetStepping(false);
      Wiimote::Resume();
      break;
    }
    default:
      PanicAlertFmt("Invalid state");
      break;
    }
  }

  // Certain callers only change the state momentarily. Sending a callback for them causes
  // unwanted updates, such as the Pause/Play button flickering between states on frame advance.
  if (report_state_change)
    NotifyStateChanged(GetState(system));
}

State GetState(Core::System& system)
{
  const State state = s_state.load();
  if (state == State::Running && system.GetCPU().IsStepping())
    return State::Paused;
  else
    return state;
}

static std::string GenerateScreenshotFolderPath()
{
  const std::string& gameId = SConfig::GetInstance().GetGameID();
  std::string path = File::GetUserPath(D_SCREENSHOTS_IDX) + gameId + DIR_SEP_CHR;

  if (!File::CreateFullPath(path))
  {
    // fallback to old-style screenshots, without folder.
    path = File::GetUserPath(D_SCREENSHOTS_IDX);
  }

  return path;
}

static std::optional<std::string> GenerateScreenshotName()
{
  // append gameId, path only contains the folder here.
  const std::string path_prefix =
      GenerateScreenshotFolderPath() + SConfig::GetInstance().GetGameID();

  const std::time_t cur_time = std::time(nullptr);
  const auto local_time = Common::LocalTime(cur_time);
  if (!local_time)
    return std::nullopt;
  const std::string base_name = fmt::format("{}_{:%Y-%m-%d_%H-%M-%S}", path_prefix, *local_time);

  // First try a filename without any suffixes, if already exists then append increasing numbers
  std::string name = fmt::format("{}.png", base_name);
  if (File::Exists(name))
  {
    for (u32 i = 1; File::Exists(name = fmt::format("{}_{}.png", base_name, i)); ++i)
      ;
  }

  return name;
}

void SaveScreenShot()
{
  const Core::CPUThreadGuard guard(Core::System::GetInstance());
  std::optional<std::string> name = GenerateScreenshotName();
  if (name)
    g_frame_dumper->SaveScreenshot(*name);
}

void SaveScreenShot(std::string_view name)
{
  const Core::CPUThreadGuard guard(Core::System::GetInstance());
  g_frame_dumper->SaveScreenshot(fmt::format("{}{}.png", GenerateScreenshotFolderPath(), name));
}

static bool PauseAndLock(Core::System& system)
{
  s_core_mutex.lock();

  if (!IsRunning(system))
    return true;

  // First pause the CPU.  This acquires a wrapper mutex and converts the current thread into
  // a temporary replacement CPU Thread.
  const bool was_unpaused = system.GetCPU().PauseAndLock();

  // audio has to come after CPU, because CPU thread can wait for audio thread (m_throttle).
  system.GetDSP().GetDSPEmulator()->PauseAndLock();

  // video has to come after CPU, because CPU thread can wait for video thread
  // (s_efbAccessRequested).
  system.GetFifo().PauseAndLock();

  ResetRumble();

  return was_unpaused;
}

static void RestoreStateAndUnlock(Core::System& system, const bool unpause_on_unlock)
{
  Common::ScopeGuard scope_guard([] { s_core_mutex.unlock(); });

  if (!IsRunning(system))
    return;

  system.GetDSP().GetDSPEmulator()->UnpauseAndUnlock();
  system.GetFifo().RestoreState(false);
  ResetRumble();

  // CPU is unlocked last because CPU::RestoreStateAndUnlock contains the synchronization mechanism
  // that prevents CPU::Break from racing.
  //
  // The CPU is responsible for managing the Audio and FIFO state so we use its mechanism to unpause
  // them. If we unpaused the systems above when releasing the locks then they could call CPU::Break
  // which would require detecting it and re-pausing with CPU::SetStepping.
  system.GetCPU().RestoreStateAndUnlock(unpause_on_unlock);
}

void RunOnCPUThread(Core::System& system, Common::MoveOnlyFunction<void()> function)
{
  if (IsCPUThread())
  {
    function();
    return;
  }

  // Pause the CPU (set it to stepping mode).
  const bool was_running = PauseAndLock(system);

  if (!IsRunning(system))
  {
    // If the core hasn't been started, there is no active CPU thread we can race against.
    function();
  }
  else
  {
    // Queue the job function.
    system.GetCPU().AddCPUThreadJob(std::move(function));
  }

  // Release the CPU thread, and let it execute the callback.
  RestoreStateAndUnlock(system, was_running);
}

// --- Callbacks for backends / engine ---

// Called from Renderer::Swap (GPU thread) when a frame is presented to the host screen.
void Callback_FramePresented(const PresentInfo& present_info)
{
  auto& perf_metrics = Core::System::GetInstance().GetPerfMetrics();
  perf_metrics.CountFrame();

  const auto presentation_offset =
      present_info.actual_present_time - present_info.intended_present_time;
  perf_metrics.SetLatestFramePresentationOffset(presentation_offset);

  perf_metrics.SetLatestFrameBufferSize(present_info.frame_buffer_width,
                                        present_info.frame_buffer_height);

  if (present_info.reason == PresentInfo::PresentReason::VideoInterfaceDuplicate)
    return;

  s_stop_frame_step.store(true);
}

// Called from VideoInterface::Update (CPU thread) at emulated field boundaries
void Callback_NewField(Core::System& system)
{
  if (s_frame_step)
  {
    // To ensure that s_stop_frame_step is up to date, wait for the GPU thread queue to empty,
    // since it is may contain a swap event (which will call Callback_FramePresented). This hurts
    // the performance a little, but luckily, performance matters less when using frame stepping.
    AsyncRequests::GetInstance()->WaitForEmptyQueue();

    // Only stop the frame stepping if a new frame was displayed
    // (as opposed to the previous frame being displayed for another frame).
    if (s_stop_frame_step.load())
    {
      s_frame_step = false;
      system.GetCPU().Break();
    }
  }

  AchievementManager::GetInstance().DoFrame();
}

void UpdateTitle(Core::System& system)
{
  // Settings are shown the same for both extended and summary info
  const std::string SSettings = fmt::format(
      "{} {} | {} | {}", system.GetPowerPC().GetCPUName(), system.IsDualCoreMode() ? "DC" : "SC",
      g_video_backend->GetDisplayName(), Config::Get(Config::MAIN_DSP_HLE) ? "HLE" : "LLE");

  std::string message = fmt::format("{} | {}", Common::GetScmRevStr(), SSettings);
  if (Config::Get(Config::MAIN_SHOW_ACTIVE_TITLE))
  {
    const std::string& title = SConfig::GetInstance().GetTitleDescription();
    if (!title.empty())
      message += " | " + title;
  }

  Host_UpdateTitle(message);
}

void Shutdown(Core::System& system)
{
  // During shutdown DXGI expects us to handle some messages on the UI thread.
  // Therefore we can't immediately block and wait for the emu thread to shut
  // down, so we join the emu thread as late as possible when the UI has already
  // shut down.
  // For more info read "DirectX Graphics Infrastructure (DXGI): Best Practices"
  // on MSDN.
  if (s_emu_thread.joinable())
    s_emu_thread.join();

  // Make sure there's nothing left over in case we're about to exit.
  HostDispatchJobs(system);
}

Common::EventHook AddOnStateChangedCallback(StateChangedCallbackFunc callback)
{
  return s_state_changed_event.Register(std::move(callback));
}

void NotifyStateChanged(const Core::State state)
{
  s_state_changed_event.Trigger(state);
}

void UpdateWantDeterminism(Core::System& system, bool initial)
{
  const Core::CPUThreadGuard guard(system);

  // For now, this value is not itself configurable.  Instead, individual
  // settings that depend on it, such as GPU determinism mode. should have
  // override options for testing,
  bool new_want_determinism = system.GetMovie().IsMovieActive() || NetPlay::IsNetPlayRunning();
  if (new_want_determinism != s_wants_determinism || initial)
  {
    NOTICE_LOG_FMT(COMMON, "Want determinism <- {}", new_want_determinism ? "true" : "false");

    s_wants_determinism = new_want_determinism;
    const auto ios = system.GetIOS();
    if (ios)
      ios->UpdateWantDeterminism(new_want_determinism);

    system.GetFifo().UpdateWantDeterminism(new_want_determinism);

    // We need to clear the cache because some parts of the JIT depend on want_determinism,
    // e.g. use of FMA.
    system.GetJitInterface().ClearCache(guard);
  }
}

void QueueHostJob(std::function<void(Core::System&)> job, bool run_during_stop)
{
  if (!job)
    return;

  bool send_message = false;
  {
    std::lock_guard guard(s_host_jobs_lock);
    send_message = s_host_jobs_queue.empty();
    s_host_jobs_queue.emplace(HostJob{std::move(job), run_during_stop});
  }
  // If the the queue was empty then kick the Host to come and get this job.
  if (send_message)
    Host_Message(HostMessageID::WMUserJobDispatch);
}

void HostDispatchJobs(Core::System& system)
{
  // WARNING: This should only run on the Host Thread.
  // NOTE: This function is potentially re-entrant. If a job calls
  //   Core::Stop for instance then we'll enter this a second time.
  std::unique_lock guard(s_host_jobs_lock);
  while (!s_host_jobs_queue.empty())
  {
    HostJob job = std::move(s_host_jobs_queue.front());
    s_host_jobs_queue.pop();

    if (!job.run_after_stop)
    {
      const State state = s_state.load();
      if (state == State::Stopping || state == State::Uninitialized)
        continue;
    }

    guard.unlock();
    job.job(system);
    guard.lock();
  }
}

// NOTE: Host Thread
void DoFrameStep(Core::System& system)
{
  if (AchievementManager::GetInstance().IsHardcoreModeActive())
  {
    OSD::AddMessage("Frame stepping is disabled in RetroAchievements hardcore mode");
    return;
  }

  std::lock_guard lock(s_core_mutex);

  if (GetState(system) == State::Paused)
  {
    // if already paused, frame advance for 1 frame
    s_stop_frame_step = false;
    s_frame_step = true;
    SetState(system, State::Running, false);
  }
  else if (!s_frame_step)
  {
    // if not paused yet, pause immediately instead
    SetState(system, State::Paused);
  }
}

void UpdateInputGate(bool require_focus, bool require_full_focus)
{
  // Background input may bypass focus checks. Explicit modal capture remains unconditional.
  const bool focus_passes =
      !require_focus ||
      ((Host_RendererHasFocus() || Host_TASInputHasFocus()) && !Host_UIBlocksControllerState());
  // Ignore full focus if we don't require basic focus
  const bool full_focus_passes =
      !require_focus || !require_full_focus || (focus_passes && Host_RendererHasFullFocus());
  ControlReference::SetInputGate(focus_passes && full_focus_passes &&
                                 !BigPicture::GetPresentationState().IsModal());
}

CPUThreadGuard::CPUThreadGuard(Core::System& system)
    : m_system(system), m_was_cpu_thread(IsCPUThread())
{
  if (!m_was_cpu_thread)
    m_was_unpaused = PauseAndLock(system);
}

CPUThreadGuard::~CPUThreadGuard()
{
  if (!m_was_cpu_thread)
    RestoreStateAndUnlock(m_system, m_was_unpaused);
}

void SetGameID(u32 gameID)
{
  if (!s_stat_tracker)
  {
    s_stat_tracker = std::make_unique<StatTracker>();
    s_stat_tracker->init();
  }

  s_stat_tracker->setGameID(gameID);
}

std::optional<TagSet> GetActiveTagSet(bool netplay)
{
  return netplay ? tagset_netplay : tagset_local;
}

void SetTagSet(std::optional<TagSet> tagset, bool netplay)
{
  if (netplay)
    tagset_netplay = tagset;
  else
    tagset_local = tagset;

  if (!s_stat_tracker)
  {
    s_stat_tracker = std::make_unique<StatTracker>();
    s_stat_tracker->init();
  }

  if (tagset.has_value())
  {
    s_stat_tracker->setTagSetId(std::move(tagset.value()), netplay);
  }
  else
  {
    s_stat_tracker->clearTagSetId(netplay);
  }
}

bool isTagSetActive(std::optional<bool> netplay)
{
  if (!GameSupportsTagSets())
    return false;

  if (!netplay.has_value())
    netplay = NetPlay::IsNetPlayRunning();

  bool isActive = false;
  if (netplay.value())
    isActive = tagset_netplay.has_value();
  else
    isActive = tagset_local.has_value();
  return isActive;
}

bool isNetplay()
{
  return NetPlay::IsNetPlayRunning();
}

std::optional<std::vector<std::string>> GetTagSetGeckoString()
{
  if (!GameSupportsTagSets())
    return std::nullopt;

  std::optional<TagSet> tagset_active = GetActiveTagSet(NetPlay::IsNetPlayRunning());

  if (!tagset_active.has_value())
    return std::nullopt;

  return tagset_active.value().gecko_codes_string();
}

bool GameSupportsTagSets()
{
  if (mGameBeingPlayed == GameName::MarioBaseball)
    return true;
  else
    return false;
}

int GetNextGolferID()
{
  return nextGolferID;
}

}  // namespace Core
