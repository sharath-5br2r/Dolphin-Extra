// Copyright 2018 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Core/Config/UISettings.h"

namespace Config
{
// UI.General

const Info<bool> MAIN_USE_DISCORD_PRESENCE{{System::Main, "General", "UseDiscordPresence"}, true};
const Info<bool> MAIN_USE_GAME_COVERS{{System::Main, "General", "UseGameCovers"}, true};
const Info<bool> MAIN_COLLAPSE_MULTI_DISC_GAMES{
    {System::Main, "GameList", "CollapseMultiDiscGames"}, false};
const Info<bool> MAIN_START_BIG_PICTURE{{System::Main, "General", "StartBigPicture"}, false};
const Info<std::string> MAIN_BIG_PICTURE_THEME{{System::Main, "General", "BigPictureTheme"},
                                               "Dark"};
const Info<bool> MAIN_FOCUSED_HOTKEYS{{System::Main, "General", "HotkeysRequireFocus"}, true};
const Info<bool> MAIN_WII_MENU_AUTO_LAUNCH{{System::Main, "General", "WiiMenuAutoLaunch"}, false};
const Info<bool> MAIN_RECURSIVE_ISO_PATHS{{System::Main, "General", "RecursiveISOPaths"}, false};
const Info<std::string> MAIN_CURRENT_STATE_PATH{{System::Main, "General", "CurrentStatePath"}, ""};

}  // namespace Config
