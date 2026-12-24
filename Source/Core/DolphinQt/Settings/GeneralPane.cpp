// Copyright 2017 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DolphinQt/Settings/GeneralPane.h"

#include <array>
#include <memory>
#include <span>

#include <QCheckBox>
#include <QComboBox>
#include <QGroupBox>
#include <QPushButton>
#include <QWidget>

#include "Core/AchievementManager.h"
#include "Core/Config/MainSettings.h"
#include "Core/Config/UISettings.h"
#include "Core/Core.h"
#include "Core/DolphinAnalytics.h"
#include "Core/System.h"

#include "DiscIO/Enums.h"

#include "DolphinQt/Config/Binder/ConfigWidgetBinder.h"
#include "DolphinQt/QtUtils/ModalMessageBox.h"
#include "DolphinQt/QtUtils/SignalBlocking.h"
#include "DolphinQt/Settings.h"

#include "UICommon/AutoUpdate.h"
#ifdef USE_DISCORD_PRESENCE
#include "UICommon/DiscordPresence.h"
#endif

#include "ui_GeneralPane.h"

constexpr int AUTO_UPDATE_DISABLE_INDEX = 0;
constexpr int AUTO_UPDATE_RELEASE_INDEX = 1;
constexpr int AUTO_UPDATE_RELEASE_V3_INDEX = 2;

constexpr const char* AUTO_UPDATE_DISABLE_STRING = "";
// This setting controls fork-release notifications only; the stock engine is not linked.
constexpr const char* AUTO_UPDATE_RELEASE_STRING = "fork";
constexpr const char* AUTO_UPDATE_RELEASE_V3_STRING = "releases-v3";

constexpr int FALLBACK_REGION_NTSCJ_INDEX = 0;
constexpr int FALLBACK_REGION_NTSCU_INDEX = 1;
constexpr int FALLBACK_REGION_PAL_INDEX = 2;
constexpr int FALLBACK_REGION_NTSCK_INDEX = 3;

GeneralPane::GeneralPane(QWidget* parent)
    : QWidget(parent), m_ui(std::make_unique<Ui::GeneralPane>())
{
  m_ui->setupUi(this);
  m_ui->autoUpdateGroup->setHidden(false);
#ifndef USE_DISCORD_PRESENCE
  m_ui->discordPresenceCheckBox->hide();
#endif
#if !defined(USE_ANALYTICS) || !USE_ANALYTICS
  m_ui->analyticsGroup->hide();
#endif

  PopulateSpeedLimit();
  BindSettings();
  LoadConfig();
  AddDescriptions();
  ConnectLayout();

  connect(&Settings::Instance(), &Settings::EmulationStateChanged, this,
          &GeneralPane::OnEmulationStateChanged);
  connect(&Settings::Instance(), &Settings::ConfigChanged, this, &GeneralPane::LoadConfig);

  OnEmulationStateChanged(Core::GetState(Core::System::GetInstance()));
}

GeneralPane::~GeneralPane() = default;

void GeneralPane::BindSettings()
{
  ConfigWidget::Bind(m_ui->dualCoreCheckBox, Config::MAIN_CPU_THREAD);
  ConfigWidget::Bind(m_ui->cheatsCheckBox, Config::MAIN_ENABLE_CHEATS);
  ConfigWidget::Bind(m_ui->loadGameIntoMemoryCheckBox, Config::MAIN_LOAD_GAME_INTO_MEMORY);
  ConfigWidget::Bind(m_ui->overrideRegionSettingsCheckBox, Config::MAIN_OVERRIDE_REGION_SETTINGS);
  ConfigWidget::Bind(m_ui->autoDiscChangeCheckBox, Config::MAIN_AUTO_DISC_CHANGE);
#ifdef USE_DISCORD_PRESENCE
  ConfigWidget::Bind(m_ui->discordPresenceCheckBox, Config::MAIN_USE_DISCORD_PRESENCE);
#endif
  constexpr std::array fallback_regions{DiscIO::Region::NTSC_J, DiscIO::Region::NTSC_U,
                                        DiscIO::Region::PAL, DiscIO::Region::NTSC_K};
  ConfigWidget::BindMapped(m_ui->fallbackRegionComboBox, Config::MAIN_FALLBACK_REGION,
                           std::span<const DiscIO::Region>{fallback_regions});
}

void GeneralPane::PopulateSpeedLimit()
{
  m_ui->speedLimitComboBox->addItem(tr("Unlimited"));
  for (int speed = 10; speed <= 200; speed += 10)
  {
    m_ui->speedLimitComboBox->addItem(speed == 100 ? tr("%1% (Normal Speed)").arg(speed) :
                                                     QStringLiteral("%1%").arg(speed));
  }
}

void GeneralPane::OnEmulationStateChanged(Core::State state)
{
  const bool running = state != Core::State::Uninitialized;

  m_ui->dualCoreCheckBox->setEnabled(!running);
  m_ui->cheatsCheckBox->setEnabled(!running);
  m_ui->loadGameIntoMemoryCheckBox->setEnabled(!running);
  m_ui->overrideRegionSettingsCheckBox->setEnabled(!running);
#ifdef USE_DISCORD_PRESENCE
  m_ui->discordPresenceCheckBox->setEnabled(!running);
#endif
  m_ui->fallbackRegionComboBox->setEnabled(!running);

  UpdateDescriptionsUsingHardcoreStatus();
}

void GeneralPane::ConnectLayout()
{
  connect(m_ui->cheatsCheckBox, &QCheckBox::toggled, &Settings::Instance(),
          &Settings::EnableCheatsChanged);
#ifdef USE_DISCORD_PRESENCE
  connect(m_ui->discordPresenceCheckBox, &QCheckBox::toggled, this, &GeneralPane::OnSaveConfig);
#endif

  if (true)
  {
    connect(m_ui->autoUpdateComboBox, &QComboBox::currentIndexChanged, this,
            &GeneralPane::OnSaveConfig);
    connect(&Settings::Instance(), &Settings::AutoUpdateTrackChanged, this,
            &GeneralPane::LoadConfig);
  }

  connect(m_ui->speedLimitComboBox, &QComboBox::currentIndexChanged, [this] {
    Config::SetBaseOrCurrent(Config::MAIN_EMULATION_SPEED,
                             m_ui->speedLimitComboBox->currentIndex() * 0.1f);
  });

  connect(m_ui->fallbackRegionComboBox, &QComboBox::currentIndexChanged, this,
          &GeneralPane::OnSaveConfig);

#if defined(USE_ANALYTICS) && USE_ANALYTICS
  connect(&Settings::Instance(), &Settings::AnalyticsToggled, this, &GeneralPane::LoadConfig);
  connect(m_ui->analyticsCheckBox, &QCheckBox::toggled, this, &GeneralPane::OnSaveConfig);
  connect(m_ui->generateIdentityButton, &QPushButton::clicked, this,
          &GeneralPane::GenerateNewIdentity);
#endif
}

void GeneralPane::LoadConfig()
{
  const QSignalBlocker blocker(this);

  if (true)
  {
    const auto track = AutoUpdateChecker::NormalizeUpdateTrack(
        Settings::Instance().GetAutoUpdateTrack().toStdString());

    if (track.empty())
      SignalBlocking(m_ui->autoUpdateComboBox)->setCurrentIndex(AUTO_UPDATE_DISABLE_INDEX);
    else if (track == "releases-v3" &&
             m_ui->autoUpdateComboBox->count() > AUTO_UPDATE_RELEASE_V3_INDEX)
      SignalBlocking(m_ui->autoUpdateComboBox)->setCurrentIndex(AUTO_UPDATE_RELEASE_V3_INDEX);
    else
      SignalBlocking(m_ui->autoUpdateComboBox)->setCurrentIndex(AUTO_UPDATE_RELEASE_INDEX);
  }

#if defined(USE_ANALYTICS) && USE_ANALYTICS
  SignalBlocking(m_ui->analyticsCheckBox)->setChecked(Settings::Instance().IsAnalyticsEnabled());
#endif

  int selection = qRound(Config::Get(Config::MAIN_EMULATION_SPEED) * 10);
  if (selection < m_ui->speedLimitComboBox->count())
    SignalBlocking(m_ui->speedLimitComboBox)->setCurrentIndex(selection);

  const auto fallback = Config::Get(Config::MAIN_FALLBACK_REGION);
  if (fallback == DiscIO::Region::NTSC_J)
    SignalBlocking(m_ui->fallbackRegionComboBox)->setCurrentIndex(FALLBACK_REGION_NTSCJ_INDEX);
  else if (fallback == DiscIO::Region::NTSC_U)
    SignalBlocking(m_ui->fallbackRegionComboBox)->setCurrentIndex(FALLBACK_REGION_NTSCU_INDEX);
  else if (fallback == DiscIO::Region::PAL)
    SignalBlocking(m_ui->fallbackRegionComboBox)->setCurrentIndex(FALLBACK_REGION_PAL_INDEX);
  else if (fallback == DiscIO::Region::NTSC_K)
    SignalBlocking(m_ui->fallbackRegionComboBox)->setCurrentIndex(FALLBACK_REGION_NTSCK_INDEX);
  else
    SignalBlocking(m_ui->fallbackRegionComboBox)->setCurrentIndex(FALLBACK_REGION_NTSCJ_INDEX);
}

static QString UpdateTrackFromIndex(int index)
{
  QString value;

  switch (index)
  {
  case AUTO_UPDATE_DISABLE_INDEX:
    value = QString::fromStdString(AUTO_UPDATE_DISABLE_STRING);
    break;
  case AUTO_UPDATE_RELEASE_INDEX:
    value = QString::fromStdString(AUTO_UPDATE_RELEASE_STRING);
    break;
  case AUTO_UPDATE_RELEASE_V3_INDEX:
    value = QString::fromStdString(AUTO_UPDATE_RELEASE_V3_STRING);
    break;
  }

  return value;
}

static DiscIO::Region UpdateFallbackRegionFromIndex(int index)
{
  DiscIO::Region value = DiscIO::Region::Unknown;

  switch (index)
  {
  case FALLBACK_REGION_NTSCJ_INDEX:
    value = DiscIO::Region::NTSC_J;
    break;
  case FALLBACK_REGION_NTSCU_INDEX:
    value = DiscIO::Region::NTSC_U;
    break;
  case FALLBACK_REGION_PAL_INDEX:
    value = DiscIO::Region::PAL;
    break;
  case FALLBACK_REGION_NTSCK_INDEX:
    value = DiscIO::Region::NTSC_K;
    break;
  default:
    value = DiscIO::Region::NTSC_J;
  }

  return value;
}

void GeneralPane::OnSaveConfig()
{
  Config::ConfigChangeCallbackGuard config_guard;

  if (true)
  {
    Settings::Instance().SetAutoUpdateTrack(
        UpdateTrackFromIndex(m_ui->autoUpdateComboBox->currentIndex()));
  }

#ifdef USE_DISCORD_PRESENCE
  Config::SetBaseOrCurrent(Config::MAIN_USE_DISCORD_PRESENCE,
                           m_ui->discordPresenceCheckBox->isChecked());
  Discord::SetDiscordPresence();
#endif

#if defined(USE_ANALYTICS) && USE_ANALYTICS
  Settings::Instance().SetAnalyticsEnabled(m_ui->analyticsCheckBox->isChecked());
  DolphinAnalytics::Instance().ReloadConfig();
#endif
  Config::SetBaseOrCurrent(
      Config::MAIN_FALLBACK_REGION,
      UpdateFallbackRegionFromIndex(m_ui->fallbackRegionComboBox->currentIndex()));
}

#if defined(USE_ANALYTICS) && USE_ANALYTICS
void GeneralPane::GenerateNewIdentity()
{
  DolphinAnalytics::Instance().GenerateNewIdentity();
  DolphinAnalytics::Instance().ReloadConfig();
  ModalMessageBox message_box(this);
  message_box.setIcon(QMessageBox::Information);
  message_box.setWindowTitle(tr("Identity Generation"));
  message_box.setText(tr("New identity generated."));
  message_box.exec();
}
#endif

void GeneralPane::AddDescriptions()
{
  static constexpr char TR_DUALCORE_DESCRIPTION[] =
      QT_TR_NOOP("Separates CPU and GPU emulation work to separate threads. Reduces single-thread "
                 "burden by spreading Dolphin's heaviest load across two cores, which usually "
                 "improves performance. However, it can result in glitches and crashes."
                 "<br><br>This setting cannot be changed while emulation is active."
                 "<br><br><dolphin_emphasis>If unsure, leave this unchecked.</dolphin_emphasis>");
  static constexpr char TR_CHEATS_DESCRIPTION[] = QT_TR_NOOP(
      "Enables the use of AR and Gecko cheat codes which can be used to modify games' behavior. "
      "These codes can be configured with the Cheats Manager in the Tools menu."
      "<br><br>This setting cannot be changed while emulation is active."
      "<br><br><dolphin_emphasis>If unsure, leave this unchecked.</dolphin_emphasis>");
  static constexpr char TR_LOAD_GAME_INTO_MEMORY_DESCRIPTION[] =
      QT_TR_NOOP("Loads the running game into memory in the background."
                 "<br><br>This may improve performance with slow or high-latency storage."
                 "<br>System memory requirements will be much higher with this setting enabled."
                 "<br><br><dolphin_emphasis>If unsure, leave this "
                 "unchecked.</dolphin_emphasis>");
  static constexpr char TR_OVERRIDE_REGION_SETTINGS_DESCRIPTION[] =
      QT_TR_NOOP("Lets you use languages and other region-related settings that the game may not "
                 "be designed for. May cause various crashes and bugs."
                 "<br><br>This setting cannot be changed while emulation is active."
                 "<br><br><dolphin_emphasis>If unsure, leave this unchecked.</dolphin_emphasis>");
  static constexpr char TR_AUTO_DISC_CHANGE_DESCRIPTION[] = QT_TR_NOOP(
      "Automatically changes the game disc when requested by games with two discs. This feature "
      "requires the game to be launched in one of the following ways:"
      "<br>- From the game list, with both discs being present in the game list."
      "<br>- With File > Open or the command line interface, with the paths to both discs being "
      "provided."
      "<br>- By launching an M3U file with File > Open or the command line interface."
      "<br><br><dolphin_emphasis>If unsure, leave this unchecked.</dolphin_emphasis>");
#ifdef USE_DISCORD_PRESENCE
  static constexpr char TR_DISCORD_PRESENCE_DESCRIPTION[] =
      QT_TR_NOOP("Shows which game is active and the duration of your current play session in your "
                 "Discord status."
                 "<br><br>This setting cannot be changed while emulation is active."
                 "<br><br><dolphin_emphasis>If unsure, leave this checked.</dolphin_emphasis>");
#endif
  static constexpr char TR_FALLBACK_REGION_DESCRIPTION[] =
      QT_TR_NOOP("Sets the region used for titles whose region cannot be determined automatically."
                 "<br><br>This setting cannot be changed while emulation is active.");
#if defined(USE_ANALYTICS) && USE_ANALYTICS
  static constexpr char TR_ENABLE_ANALYTICS_DESCRIPTION[] = QT_TR_NOOP(
      "If selected, Dolphin can collect data on its performance, feature usage, emulated games, "
      "and configuration, as well as data on your system's hardware and operating system."
      "<br><br>No private data is ever collected. This data helps us understand how people and "
      "emulated games use Dolphin and prioritize our efforts. It also helps us identify rare "
      "configurations that are causing bugs, performance and stability issues.");
  static constexpr char TR_GENERATE_NEW_IDENTITY_DESCRIPTION[] =
      QT_TR_NOOP("Generate a new anonymous ID for your usage statistics. This will cause any "
                 "future statistics to be unassociated with your previous statistics.");
#endif

  ConfigWidget::SetDescription(m_ui->dualCoreCheckBox, {}, tr(TR_DUALCORE_DESCRIPTION));
  ConfigWidget::SetDescription(m_ui->cheatsCheckBox, {}, tr(TR_CHEATS_DESCRIPTION));
  ConfigWidget::SetDescription(m_ui->loadGameIntoMemoryCheckBox, {},
                               tr(TR_LOAD_GAME_INTO_MEMORY_DESCRIPTION));
  ConfigWidget::SetDescription(m_ui->overrideRegionSettingsCheckBox, {},
                               tr(TR_OVERRIDE_REGION_SETTINGS_DESCRIPTION));
  ConfigWidget::SetDescription(m_ui->autoDiscChangeCheckBox, {},
                               tr(TR_AUTO_DISC_CHANGE_DESCRIPTION));

#ifdef USE_DISCORD_PRESENCE
  ConfigWidget::SetDescription(m_ui->discordPresenceCheckBox, {},
                               tr(TR_DISCORD_PRESENCE_DESCRIPTION));
#endif

  ConfigWidget::SetDescription(m_ui->speedLimitComboBox, tr("Speed Limit"), {});

  if (true)
  {
#if defined(_M_X86_64) || defined(__x86_64__)
    m_ui->autoUpdateComboBox->addItem(tr("Releases (x86-64-v3, GitHub)"));
#endif
    ConfigWidget::SetDescription(
        m_ui->autoUpdateComboBox, tr("Fork Releases"),
        tr("Check for stable fork releases. Downloads open in your browser and do not install the "
           "stock Dolphin updater."));
  }

  ConfigWidget::SetDescription(m_ui->fallbackRegionComboBox, tr("Fallback Region"),
                               tr(TR_FALLBACK_REGION_DESCRIPTION));

#if defined(USE_ANALYTICS) && USE_ANALYTICS
  ConfigWidget::SetDescription(m_ui->analyticsCheckBox, {}, tr(TR_ENABLE_ANALYTICS_DESCRIPTION));
  ConfigWidget::SetDescription(m_ui->generateIdentityButton,
                               tr("Generate a New Statistics Identity"),
                               tr(TR_GENERATE_NEW_IDENTITY_DESCRIPTION));
#endif
}

void GeneralPane::UpdateDescriptionsUsingHardcoreStatus()
{
  const bool hardcore_enabled = AchievementManager::GetInstance().IsHardcoreModeActive();

  static constexpr char TR_SPEEDLIMIT_DESCRIPTION[] =
      QT_TR_NOOP("Controls how fast emulation runs relative to the original hardware."
                 "<br><br>Values higher than 100% will emulate faster than the original hardware "
                 "can run, if your hardware is able to keep up. Values lower than 100% will slow "
                 "emulation instead. Unlimited will emulate as fast as your hardware is able to."
                 "<br><br><dolphin_emphasis>If unsure, select 100%.</dolphin_emphasis>");
  static constexpr char TR_SPEEDLIMIT_RESTRICTION_IN_HARDCORE_DESCRIPTION[] =
      QT_TR_NOOP("<dolphin_emphasis>When Hardcore Mode is enabled, Speed Limit values less than "
                 "100% will be treated as 100%.</dolphin_emphasis>");

  if (hardcore_enabled)
  {
    ConfigWidget::SetDescription(m_ui->speedLimitComboBox, tr("Speed Limit"),
                                 tr("%1<br><br>%2")
                                     .arg(tr(TR_SPEEDLIMIT_DESCRIPTION))
                                     .arg(tr(TR_SPEEDLIMIT_RESTRICTION_IN_HARDCORE_DESCRIPTION)));
  }
  else
  {
    ConfigWidget::SetDescription(m_ui->speedLimitComboBox, tr("Speed Limit"),
                                 tr(TR_SPEEDLIMIT_DESCRIPTION));
  }
}
