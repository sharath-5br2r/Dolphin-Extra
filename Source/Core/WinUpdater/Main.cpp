// Copyright 2018 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <windows.h>
#include <ShlObj.h>
#include <shellapi.h>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "Common/CommonFuncs.h"
#include "Common/StringUtil.h"

#include "UpdaterCommon/UI.h"
#include "UpdaterCommon/UpdaterCommon.h"

namespace
{
std::filesystem::path ExtractInstallTargetDir(const std::vector<std::string>& args,
                                              const std::filesystem::path& fallback_dir)
{
  constexpr std::string_view kPrefix = "--install-base-path=";
  for (size_t i = 0; i < args.size(); ++i)
  {
    if (args[i].starts_with(kPrefix))
      return StringToPath(args[i].substr(kPrefix.size()));
    if (args[i] == "--install-base-path" && i + 1 < args.size())
      return StringToPath(args[i + 1]);
  }
  return fallback_dir;
}
}  // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PWSTR pCmdLine, int nCmdShow)
{
  if (lstrlenW(pCmdLine) == 0)
  {
    MessageBoxW(nullptr,
                L"This updater is not meant to be launched directly. Configure Auto-Update in "
                L"Dolphin's settings instead.",
                L"Error", MB_ICONERROR);
    return 1;
  }

  auto path = Common::GetModuleName(hInstance);
  if (!path)
  {
    UI::Error("Failed to get updater filename.");
    return 1;
  }

  std::vector<std::string> args = Common::CommandLineToUtf8Argv(pCmdLine);
  const std::filesystem::path check_dir =
      ExtractInstallTargetDir(args, std::filesystem::path(*path).parent_path());

  bool need_admin = false;
  const auto test_fh = ::CreateFileW(
      (check_dir / "directory_writable_check.tmp").c_str(), GENERIC_WRITE, 0, nullptr,
      CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);

  if (test_fh == INVALID_HANDLE_VALUE)
    need_admin = true;
  else
    CloseHandle(test_fh);

  if (need_admin)
  {
    if (IsUserAnAdmin())
    {
      MessageBoxW(nullptr, L"Failed to write to directory despite administrator privileges.",
                  L"Error", MB_ICONERROR);
      return 1;
    }

    // Relaunch the updater as administrator
    ShellExecuteW(nullptr, L"runas", path->c_str(), pCmdLine, nullptr, SW_SHOW);
    return 0;
  }

  return RunUpdater(args) ? 0 : 1;
}
