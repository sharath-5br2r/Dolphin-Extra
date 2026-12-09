// Copyright 2019 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>
#include <vector>

void LogToFile(const char* fmt, ...);
bool RunUpdater(std::vector<std::string> args);
