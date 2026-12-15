// Copyright 2019 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "UpdaterCommon/UpdaterCommon.h"

#include <cstdarg>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <OptionParser.h>
#include <fmt/format.h>

#include "Common/CommonFuncs.h"
#include "Common/CommonPaths.h"
#include "Common/FileUtil.h"
#include "Common/IOFile.h"
#include "Common/ScopeGuard.h"
#include "Common/StringUtil.h"
#include "UpdaterCommon/Platform.h"
#include "UpdaterCommon/UI.h"
#include "UpdaterCommon/UpdaterZip.h"

#ifdef __APPLE__
#include <cerrno>
#include <cstdio>
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

namespace
{
File::IOFile log_file;

void FlushLog()
{
  log_file.Flush();
  log_file.Close();
}

void FatalError(const std::string& text)
{
  LogToFile("Fatal error: %s\n", text.c_str());
  UI::Error(text);
}

struct Options
{
  std::string update_zip;
  std::string install_base_path;
  std::optional<std::string> binary_to_restart;
  std::optional<u32> parent_pid;
  std::optional<std::string> log_file_path;
};

std::optional<Options> ParseCommandLine(std::vector<std::string>& args)
{
  using optparse::OptionParser;

  OptionParser parser =
      OptionParser().prog("Dolphin Updater").description("Dolphin GitHub Releases Updater");

  parser.add_option("--update-zip")
      .dest("update-zip")
      .help("Path to the downloaded release ZIP archive.")
      .metavar("PATH");
  parser.add_option("--install-base-path")
      .dest("install-base-path")
      .help("Base path of the Dolphin install (or .app bundle on macOS) to update.")
      .metavar("PATH");
  parser.add_option("--binary-to-restart")
      .dest("binary-to-restart")
      .help("Binary or .app bundle to relaunch after the update completes.")
      .metavar("PATH");
  parser.add_option("--log-file")
      .dest("log-file")
      .help("File where updater debug output is written.")
      .metavar("PATH");
  parser.add_option("--parent-pid")
      .dest("parent-pid")
      .type("int")
      .help("Optional PID of the Dolphin process to wait for before replacing files.")
      .metavar("PID");

  const optparse::Values options = parser.parse_args(args);

  if (!options.is_set("update-zip") || !options.is_set("install-base-path"))
  {
    parser.print_help();
    return std::nullopt;
  }

  Options opts;
  opts.update_zip = options["update-zip"];
  opts.install_base_path = options["install-base-path"];
  if (options.is_set("binary-to-restart"))
    opts.binary_to_restart = options["binary-to-restart"];
  if (options.is_set("parent-pid"))
    opts.parent_pid = static_cast<u32>(options.get("parent-pid"));
  if (options.is_set("log-file"))
    opts.log_file_path = options["log-file"];
  return opts;
}

#ifdef __APPLE__
bool RunDittoExtract(const std::string& zip_path, const std::string& staging_dir,
                     std::string* error_out)
{
  std::vector<std::string> args = {"/usr/bin/ditto", "-x", "-k", zip_path, staging_dir};
  std::vector<char*> argv;
  argv.reserve(args.size() + 1);
  for (std::string& a : args)
    argv.push_back(a.data());
  argv.push_back(nullptr);

  pid_t pid = 0;
  const int spawn_err = posix_spawn(&pid, "/usr/bin/ditto", nullptr, nullptr, argv.data(), environ);
  if (spawn_err != 0)
  {
    *error_out = fmt::format("Failed to run ditto: {}", Common::StrerrorString(spawn_err));
    return false;
  }

  int status = 0;
  while (waitpid(pid, &status, 0) < 0)
  {
    if (errno != EINTR)
    {
      *error_out = fmt::format("waitpid failed: {}", Common::LastStrerrorString());
      return false;
    }
  }
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
  {
    *error_out = fmt::format("ditto exited with status {}.",
                             WIFEXITED(status) ? WEXITSTATUS(status) : -1);
    return false;
  }
  return true;
}

bool ApplyMacUpdate(const Options& opts)
{
  // Place staging next to Dolphin.app when writable so the bundle swap is an atomic rename on
  // the same filesystem; fall back to a temp dir if the parent isn't directly writable.
  std::filesystem::path target_path = StringToPath(opts.install_base_path);
  while (target_path.filename().empty() && target_path.has_parent_path())
    target_path = target_path.parent_path();

  std::string staging_dir = PathToString(target_path.parent_path() / ".Dolphin-update-staging");
  File::DeleteDirRecursively(staging_dir);
  if (!File::CreateFullPath(staging_dir + "/"))
  {
    staging_dir = File::CreateTempDir();
    if (staging_dir.empty())
    {
      FatalError("Could not create temporary staging directory.");
      return false;
    }
  }
  Common::ScopeGuard staging_guard{[&] { File::DeleteDirRecursively(staging_dir); }};

  UI::SetTotalMarquee(true);
  UI::SetCurrentMarquee(true);
  UI::SetDescription("Extracting Dolphin.app...");

  std::string ditto_error;
  if (!RunDittoExtract(opts.update_zip, staging_dir, &ditto_error))
  {
    FatalError(fmt::format("Failed to extract update archive: {}", ditto_error));
    return false;
  }

  const std::string staged_app = staging_dir + "/Dolphin.app";
  if (!File::Exists(staged_app + "/Contents/Info.plist"))
  {
    FatalError("Update archive does not contain a valid Dolphin.app bundle.");
    return false;
  }

  if (!Platform::VersionCheck(staging_dir, opts.install_base_path))
    return false;

  UI::SetDescription("Installing update...");
  const std::string target_str = PathToString(target_path);
  const std::string backup_str = target_str + ".backup";
  File::DeleteDirRecursively(backup_str);

  if (std::rename(target_str.c_str(), backup_str.c_str()) != 0)
  {
    FatalError(fmt::format("Failed to back up existing Dolphin.app: {}",
                           Common::LastStrerrorString()));
    return false;
  }

  if (std::rename(staged_app.c_str(), target_str.c_str()) != 0)
  {
    const std::string move_err = Common::LastStrerrorString();
    // Attempt rollback before reporting failure.
    if (std::rename(backup_str.c_str(), target_str.c_str()) != 0)
    {
      LogToFile("CRITICAL: rollback rename '%s' -> '%s' also failed: %s\n", backup_str.c_str(),
                target_str.c_str(), Common::LastStrerrorString().c_str());
    }
    FatalError(fmt::format("Failed to replace Dolphin.app: {}", move_err));
    return false;
  }

  File::DeleteDirRecursively(backup_str);
  File::Delete(opts.update_zip, File::IfAbsentBehavior::NoConsoleWarning);
  return true;
}
#else
bool ApplyWindowsUpdate(const Options& opts)
{
  const std::string staging_dir = File::CreateTempDir();
  if (staging_dir.empty())
  {
    FatalError("Could not create temporary staging directory.");
    return false;
  }
  Common::ScopeGuard staging_guard{[&] { File::DeleteDirRecursively(staging_dir); }};

  UI::SetTotalMarquee(false);
  UI::SetCurrentMarquee(false);
  UI::SetTotalProgress(0, 2);
  UI::SetDescription("Extracting update archive...");

  std::vector<std::string> staged_files;
  std::string error;
  const bool staged = UpdaterZip::StageZipUpdate(
      opts.update_zip, staging_dir, &staged_files,
      [](int done, int total, const std::string& file) {
        UI::SetCurrentProgress(done, total);
        UI::SetDescription(fmt::format("Extracting {}...", file));
      },
      &error);
  if (!staged)
  {
    FatalError(fmt::format("Failed to extract update: {}", error));
    return false;
  }

  UI::SetTotalProgress(1, 2);
  UI::SetDescription("Checking system requirements...");
  if (!Platform::VersionCheck(staging_dir, opts.install_base_path))
    return false;

  UI::SetDescription("Installing files...");
  const bool committed = UpdaterZip::CommitStagedUpdate(
      staging_dir, opts.install_base_path, staged_files,
      [](int done, int total, const std::string& file) {
        UI::SetCurrentProgress(done, total);
        UI::SetDescription(fmt::format("Updating {}...", file));
      },
      &error);
  if (!committed)
  {
    FatalError(fmt::format("Failed to apply update: {}", error));
    return false;
  }

  File::Delete(opts.update_zip, File::IfAbsentBehavior::NoConsoleWarning);
  return true;
}
#endif
}  // namespace

void LogToFile(const char* fmt, ...)
{
  va_list args;
  va_start(args, fmt);

  log_file.WriteString(StringFromFormatV(fmt, args));
  log_file.Flush();

  va_end(args);
}

bool RunUpdater(std::vector<std::string> args)
{
  std::optional<Options> maybe_opts = ParseCommandLine(args);
  if (!maybe_opts)
    return false;

  UI::Init();
  UI::SetVisible(false);

  Common::ScopeGuard ui_guard{[] { UI::Stop(); }};
  Options opts = std::move(*maybe_opts);

  if (opts.log_file_path)
  {
    if (!log_file.Open(*opts.log_file_path, "w"))
      log_file.SetHandle(stderr);
    else
      atexit(FlushLog);
  }

  LogToFile("Update archive: %s\n", opts.update_zip.c_str());
  LogToFile("Install path:   %s\n", opts.install_base_path.c_str());

  if (!File::Exists(opts.update_zip))
  {
    FatalError("Update archive not found.");
    return false;
  }
  if (!File::IsDirectory(opts.install_base_path))
  {
    FatalError("Cannot find install base path, or not a directory.");
    return false;
  }

  if (opts.parent_pid)
  {
    LogToFile("Waiting for parent PID %u to exit...\n", *opts.parent_pid);
    UI::WaitForPID(*opts.parent_pid);
    LogToFile("Parent exited; proceeding with update.\n");
  }

  UI::SetVisible(true);

#ifdef __APPLE__
  if (!ApplyMacUpdate(opts))
    return false;
#else
  if (!ApplyWindowsUpdate(opts))
    return false;
#endif

  UI::ResetCurrentProgress();
  UI::ResetTotalProgress();
  UI::SetCurrentMarquee(false);
  UI::SetTotalMarquee(false);
  UI::SetCurrentProgress(1, 1);
  UI::SetTotalProgress(1, 1);
  UI::SetDescription("Done!");

  UI::Sleep(1);

  if (opts.binary_to_restart)
    UI::LaunchApplication(*opts.binary_to_restart);

  return true;
}
