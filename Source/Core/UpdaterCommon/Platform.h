// Copyright 2018 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>

namespace Platform
{
bool VersionCheck(const std::string& staged_root, const std::string& install_base_path);
}  // namespace Platform
