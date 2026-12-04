// Copyright 2018 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "UICommon/AutoUpdate.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include <fmt/format.h>
#include <mz.h>
#include <mz_strm.h>
#include <mz_zip.h>
#include <mz_zip_rw.h>

#include "Common/CommonPaths.h"
#include "Common/FileUtil.h"
#include "Common/HttpRequest.h"
#include "Common/IOFile.h"
#include "Common/Logging/Log.h"
#include "Common/MinizipUtil.h"
#include "Common/ScopeGuard.h"
#include "Common/StringUtil.h"
#include "Common/Version.h"
#include "UICommon/GitHubRelease.h"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#else
#include <unistd.h>
#endif

#if defined(__APPLE__) || (defined(__linux__) && !defined(__ANDROID__))
#include <spawn.h>
#include <sys/stat.h>
extern char** environ;
#endif

#if defined(_WIN32) || defined(__APPLE__) || (defined(__linux__) && !defined(__ANDROID__))
#define OS_SUPPORTS_UPDATER
#include "Common/CommonFuncs.h"
#endif

namespace
{
std::atomic_bool s_check_in_progress = false;
std::atomic_bool s_update_triggered = false;

void SetError(std::string* error_out, std::string message)
{
  if (error_out != nullptr)
    *error_out = std::move(message);
}

bool IsWindowsInstallerInstall()
{
#ifdef _WIN32
  return File::Exists(File::GetExeDirectory() + DIR_SEP + "uninst.exe");
#else
  return false;
#endif
}

#if defined(__linux__) && !defined(__ANDROID__)
bool IsLinuxFlatpak()
{
  const char* flatpak_id = std::getenv("FLATPAK_ID");
  return (flatpak_id != nullptr && flatpak_id[0] != '\0') || File::Exists("/.flatpak-info");
}

std::string GetLinuxAppImagePath()
{
  if (IsLinuxFlatpak())
    return {};
  const char* appimage = std::getenv("APPIMAGE");
  if (appimage != nullptr && appimage[0] != '\0' && File::Exists(appimage))
    return appimage;
  return {};
}

bool IsLinuxAppImage()
{
  return !GetLinuxAppImagePath().empty();
}

std::string GetLinuxTarballRootDir()
{
  if (IsLinuxFlatpak() || IsLinuxAppImage())
    return {};

  if (const char* appdir = std::getenv("APPDIR");
      appdir != nullptr && appdir[0] != '\0' && File::Exists(std::string(appdir) + "/AppRun"))
  {
    std::error_code ec;
    const auto canon = std::filesystem::weakly_canonical(appdir, ec);
    return ec ? std::string(appdir) : canon.string();
  }

  const std::string exe_dir = File::GetExeDirectory();
  if (exe_dir.ends_with("/usr/bin") && File::Exists(exe_dir + "/../../AppRun"))
  {
    std::error_code ec;
    const auto canon = std::filesystem::weakly_canonical(std::filesystem::path(exe_dir) / ".." / "..", ec);
    return ec ? std::string{} : canon.string();
  }

  return {};
}
#endif

std::string GetPlatformAssetSuffix(bool use_v3)
{
#if defined(_WIN32)
  const bool installer = IsWindowsInstallerInstall();
#if defined(_M_ARM64) || defined(_M_ARM_64) || defined(__aarch64__)
  return installer ? "windows-arm64-installer.exe" : "windows-arm64.zip";
#else
  const char* arch = use_v3 ? "x86_64-v3" : "x86_64";
  return installer ? fmt::format("windows-{}-installer.exe", arch) :
                     fmt::format("windows-{}.zip", arch);
#endif
#elif defined(__APPLE__)
  return "macos-universal.zip";
#elif defined(__linux__) && !defined(__ANDROID__)
#if defined(__aarch64__)
  const char* arch = "aarch64";
#else
  const char* arch = use_v3 ? "x86_64-v3" : "x86_64";
#endif
  if (IsLinuxAppImage())
    return fmt::format("linux-{}.AppImage", arch);
  if (!GetLinuxTarballRootDir().empty())
    return fmt::format("linux-{}.tar.gz", arch);
  return "";
#else
  return "";
#endif
}

bool HasCustomUpdateApiUrl()
{
  const char* env = std::getenv("DOLPHIN_UPDATE_API_URL");
  return env != nullptr && env[0] != '\0';
}

std::string GetUpdateApiBaseUrl()
{
  if (const char* env = std::getenv("DOLPHIN_UPDATE_API_URL"); env != nullptr && env[0] != '\0')
  {
    std::string url(env);
    while (!url.empty() && url.back() == '/')
      url.pop_back();
    return url;
  }
  return fmt::format("https://api.github.com/repos/{}", Common::GetUpdateRepoStr());
}

u32 GetOwnProcessId()
{
#ifdef _WIN32
  return GetCurrentProcessId();
#else
  return static_cast<u32>(getpid());
#endif
}

#ifdef OS_SUPPORTS_UPDATER
constexpr char UPDATER_LOG_FILE[] = "Updater.log";
constexpr char UPDATE_ZIP_FILENAME[] = "update.zip";
constexpr char UPDATE_INSTALLER_FILENAME[] = "update-installer.exe";

#ifdef _WIN32
constexpr char STAGED_UPDATER_FILENAME[] = "Updater.staged.exe";

std::string StagedUpdaterPath()
{
  return File::GetUserPath(D_USER_IDX) + STAGED_UPDATER_FILENAME;
}

bool DoesInstallDirNeedElevation(const std::string& install_dir)
{
  const std::filesystem::path probe =
      StringToPath(install_dir) / L".dolphin_update_write_check.tmp";
  const HANDLE fh =
      CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                  FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
  if (fh == INVALID_HANDLE_VALUE)
    return true;
  CloseHandle(fh);
  return false;
}

bool ExtractUpdaterFromZip(const std::string& zip_path, const std::string& dest_path,
                           std::string* error_out)
{
  void* reader = mz_zip_reader_create();
  if (reader == nullptr)
  {
    SetError(error_out, "Failed to initialize zip reader.");
    return false;
  }
  Common::ScopeGuard reader_guard{[&] { mz_zip_reader_delete(&reader); }};

  if (mz_zip_reader_open_file(reader, zip_path.c_str()) != MZ_OK)
  {
    SetError(error_out, "Failed to open downloaded update archive.");
    return false;
  }

  int32_t status = mz_zip_reader_goto_first_entry(reader);
  while (status == MZ_OK)
  {
    mz_zip_file* info = nullptr;
    if (mz_zip_reader_entry_get_info(reader, &info) == MZ_OK && info != nullptr &&
        info->filename != nullptr)
    {
      std::string name(info->filename);
      std::replace(name.begin(), name.end(), '\\', '/');
      const size_t slash = name.find('/');
      const bool is_root_updater =
          Common::CaseInsensitiveEquals(name, "Updater.exe") ||
          (slash != std::string::npos &&
           Common::CaseInsensitiveEquals(name.substr(slash + 1), "Updater.exe"));

      if (is_root_updater && info->uncompressed_size > 0)
      {
        std::vector<u8> data(static_cast<size_t>(info->uncompressed_size));
        if (!Common::ReadFileFromZip(reader, &data))
        {
          SetError(error_out, "Failed to decompress Updater.exe from update archive.");
          return false;
        }
        File::CreateFullPath(dest_path);
        File::IOFile out(dest_path, "wb");
        if (!out || !out.WriteBytes(data.data(), data.size()))
        {
          SetError(error_out, fmt::format("Failed to write '{}'.", dest_path));
          return false;
        }
        return true;
      }
    }
    status = mz_zip_reader_goto_next_entry(reader);
  }

  SetError(error_out, "Update archive does not contain Updater.exe.");
  return false;
}

std::string QuoteWindowsArg(std::string_view arg)
{
  std::string out = "\"";
  for (char c : arg)
  {
    if (c == '"')
      out += "\\\"";
    else
      out += c;
  }
  out += '"';
  return out;
}
#endif

#ifdef __APPLE__
constexpr char UPDATER_CONTENT_PATH[] = "/Contents/MacOS/Dolphin Updater";

std::string BundledUpdaterPath()
{
  return File::GetBundleDirectory() + DIR_SEP + "Contents/Helpers/Dolphin Updater.app";
}

std::string StagedUpdaterAppPath()
{
  return File::GetUserPath(D_CACHE_IDX) + "Dolphin Updater.staged.app";
}
#endif
#endif  // OS_SUPPORTS_UPDATER
}  // namespace

bool AutoUpdateChecker::SystemSupportsAutoUpdates()
{
#if defined(AUTOUPDATE) && defined(OS_SUPPORTS_UPDATER)
  if (!(Common::IsReleaseBuild() || HasCustomUpdateApiUrl()))
    return false;
#if defined(__linux__) && !defined(__ANDROID__)
  return IsLinuxAppImage() || !GetLinuxTarballRootDir().empty();
#else
  return true;
#endif
#else
  return false;
#endif
}

std::string AutoUpdateChecker::NormalizeUpdateTrack(std::string_view track)
{
  if (track.empty())
    return {};
  if (track == "releases-v3" || track == "v3")
    return "releases-v3";
  // Migrate legacy upstream track names ("beta", "dev") cleanly to the fork's GitHub Releases.
  return "releases";
}

std::string AutoUpdateChecker::GetDefaultUpdateZipPath()
{
#ifdef __APPLE__
  return File::GetUserPath(D_CACHE_IDX) + UPDATE_ZIP_FILENAME;
#elif defined(_WIN32)
  return File::GetUserPath(D_USER_IDX) +
         (IsWindowsInstallerInstall() ? UPDATE_INSTALLER_FILENAME : UPDATE_ZIP_FILENAME);
#elif defined(__linux__) && !defined(__ANDROID__)
  return File::GetUserPath(D_CACHE_IDX) +
         (IsLinuxAppImage() ? "update.AppImage" : "update.tar.gz");
#else
  return {};
#endif
}

void AutoUpdateChecker::CleanupFromPreviousUpdate()
{
#ifdef _WIN32
  File::Delete(StagedUpdaterPath(), File::IfAbsentBehavior::NoConsoleWarning);
  File::Delete(File::GetUserPath(D_USER_IDX) + UPDATE_ZIP_FILENAME,
               File::IfAbsentBehavior::NoConsoleWarning);
  File::Delete(File::GetUserPath(D_USER_IDX) + UPDATE_INSTALLER_FILENAME,
               File::IfAbsentBehavior::NoConsoleWarning);
  // Legacy log location cleanup.
  File::Delete(File::GetExeDirectory() + DIR_SEP + "Updater.log",
               File::IfAbsentBehavior::NoConsoleWarning);
#elif defined(__APPLE__)
  File::DeleteDirRecursively(StagedUpdaterAppPath());
  File::Delete(GetDefaultUpdateZipPath(), File::IfAbsentBehavior::NoConsoleWarning);
  File::DeleteDirRecursively(File::GetExeDirectory() + DIR_SEP + ".Dolphin Updater.2.app");
  File::DeleteDirRecursively(File::GetExeDirectory() + DIR_SEP + "Dolphin Updater.app");
#elif defined(__linux__) && !defined(__ANDROID__)
  File::Delete(File::GetUserPath(D_CACHE_IDX) + "update.AppImage",
               File::IfAbsentBehavior::NoConsoleWarning);
  File::Delete(File::GetUserPath(D_CACHE_IDX) + "update.tar.gz",
               File::IfAbsentBehavior::NoConsoleWarning);
  File::Delete(File::GetUserPath(D_CACHE_IDX) + "updater-linux.sh",
               File::IfAbsentBehavior::NoConsoleWarning);
#endif
}

void AutoUpdateChecker::CheckForUpdate(std::string_view update_track,
                                       std::string_view version_override,
                                       std::string_view skipped_version, const CheckType check_type)
{
  bool expected = false;
  if (!s_check_in_progress.compare_exchange_strong(expected, true))
    return;

  Common::ScopeGuard guard([] { s_check_in_progress.store(false); });

  if (s_update_triggered.load())
  {
    if (check_type == CheckType::Manual)
      OnCheckFailed(check_type, "A Dolphin update is already scheduled for when Dolphin closes.");
    return;
  }

  CleanupFromPreviousUpdate();

  const std::string normalized_track = NormalizeUpdateTrack(update_track);
  if (check_type == CheckType::Automatic && normalized_track.empty())
    return;

  const bool use_v3 = normalized_track == "releases-v3";
  const std::string platform_suffix =
      SystemSupportsAutoUpdates() ? GetPlatformAssetSuffix(use_v3) : std::string{};

  const std::string url = fmt::format("{}/releases/latest", GetUpdateApiBaseUrl());
  Common::HttpRequest req{std::chrono::seconds{15}};
  if (!req.IsValid())
  {
    OnCheckFailed(check_type, "Failed to initialize HTTP client.");
    return;
  }
  req.FollowRedirects(5);

  const Common::HttpRequest::Headers headers{
      {"Accept", "application/vnd.github+json"},
      {"User-Agent", Common::GetUserAgentStr()},
  };
  const auto resp = req.Get(url, headers);
  if (!resp)
  {
    const s32 status = req.GetLastResponseCode();
    if (status == 403)
      OnCheckFailed(check_type, "GitHub API rate limit reached. Please try again later.");
    else if (status > 0)
      OnCheckFailed(check_type, fmt::format("Unable to check for updates (HTTP {}).", status));
    else
      OnCheckFailed(check_type, "Unable to contact GitHub to check for updates.");
    return;
  }

  const std::string_view body(reinterpret_cast<const char*>(resp->data()), resp->size());
  UICommon::GitHubReleaseInfo release;
  std::string parse_error;
  if (!UICommon::ParseGitHubReleaseJson(body, platform_suffix, HasCustomUpdateApiUrl(), &release,
                                        &parse_error))
  {
    WARN_LOG_FMT(COMMON, "Auto-update: {}", parse_error);
    OnCheckFailed(check_type, parse_error);
    return;
  }

  const std::string_view current_desc =
      version_override.empty() ? std::string_view(Common::GetScmDescStr()) : version_override;

  if (!UICommon::IsForkReleaseNewer(current_desc, release.tag_name))
  {
    INFO_LOG_FMT(COMMON, "Auto-update: running {} (latest is {}); up to date.", current_desc,
                 release.tag_name);
    OnUpToDate(check_type);
    return;
  }

  if (check_type == CheckType::Automatic && !skipped_version.empty() &&
      release.tag_name == skipped_version)
  {
    INFO_LOG_FMT(COMMON, "Auto-update: version {} was skipped by user.", release.tag_name);
    OnUpToDate(check_type);
    return;
  }

  NewVersionInformation nvi{
      .tag_name = std::move(release.tag_name),
      .published_at = std::move(release.published_at),
      .release_notes_markdown = std::move(release.body_markdown),
      .release_url = std::move(release.html_url),
      .asset_name = std::move(release.asset_name),
      .download_url = std::move(release.download_url),
      .download_size = release.download_size,
      .expected_sha256 = std::move(release.expected_sha256),
  };
  OnUpdateAvailable(nvi);
}

bool AutoUpdateChecker::DownloadUpdate(const NewVersionInformation& info,
                                       const std::string& dest_zip_path, DownloadProgress progress,
                                       std::function<void(Common::HttpRequest*)> on_active_request,
                                       std::string* error_out)
{
  bool cancelled = false;
  Common::HttpRequest::ProgressCallback curl_progress = nullptr;
  if (progress)
  {
    curl_progress = [&progress, &cancelled](s64 dltotal, s64 dlnow, s64, s64) -> bool {
      if (!progress(dlnow, dltotal))
      {
        cancelled = true;
        return false;
      }
      return true;
    };
  }

  Common::HttpRequest req{std::chrono::seconds{60}, std::move(curl_progress)};
  if (!req.IsValid())
  {
    SetError(error_out, "Failed to initialize HTTP client.");
    return false;
  }
  req.FollowRedirects(10);

  if (on_active_request)
    on_active_request(&req);
  Common::ScopeGuard req_guard{[&] {
    if (on_active_request)
      on_active_request(nullptr);
  }};

  const Common::HttpRequest::Headers headers{{"User-Agent", Common::GetUserAgentStr()}};
  const auto resp = req.Get(info.download_url, headers);
  if (!resp)
  {
    if (cancelled)
    {
      SetError(error_out, "Cancelled.");
      return false;
    }
    const s32 status = req.GetLastResponseCode();
    SetError(error_out, status > 0 ? fmt::format("Download failed (HTTP {}).", status) :
                                     "Download failed.");
    return false;
  }

  if (resp->empty())
  {
    SetError(error_out, "Downloaded update archive is empty.");
    return false;
  }

  if (info.download_size != 0 && resp->size() != info.download_size)
  {
    SetError(error_out, fmt::format("Downloaded size ({} bytes) does not match expected size ({} "
                                    "bytes).",
                                    resp->size(), info.download_size));
    return false;
  }

  if (!info.expected_sha256.empty())
  {
    const std::string actual = UICommon::ComputeSha256Hex(*resp);
    if (actual != info.expected_sha256)
    {
      SetError(error_out, "Downloaded update failed SHA-256 verification.");
      return false;
    }
  }

  File::CreateFullPath(dest_zip_path);
  File::Delete(dest_zip_path, File::IfAbsentBehavior::NoConsoleWarning);
  File::IOFile out(dest_zip_path, "wb");
  if (!out || !out.WriteBytes(resp->data(), resp->size()))
  {
    out.Close();
    File::Delete(dest_zip_path, File::IfAbsentBehavior::NoConsoleWarning);
    SetError(error_out, fmt::format("Failed to write update archive to '{}'.", dest_zip_path));
    return false;
  }
  return true;
}

bool AutoUpdateChecker::TriggerUpdate(const std::string& zip_path, const RestartMode restart_mode,
                                      std::string* error_out)
{
  if (s_update_triggered.load())
  {
    WARN_LOG_FMT(COMMON, "Auto-update: received a redundant trigger request, ignoring.");
    return true;
  }

#ifdef _WIN32
  const std::string install_dir = File::GetExeDirectory();
  const bool needs_elevation = DoesInstallDirNeedElevation(install_dir);

  if (zip_path.size() >= 4 &&
      Common::CaseInsensitiveEquals(std::string_view(zip_path).substr(zip_path.size() - 4),
                                    ".exe"))
  {
    const std::wstring w_installer = UTF8ToWString(zip_path);
    const std::wstring w_dir = UTF8ToWString(install_dir);
    INFO_LOG_FMT(COMMON, "Launching NSIS installer '{}' (elevated={})", zip_path, needs_elevation);

    SHELLEXECUTEINFOW sei = {};
    sei.cbSize = sizeof(sei);
    sei.lpVerb = needs_elevation ? L"runas" : nullptr;
    sei.lpFile = w_installer.c_str();
    sei.lpDirectory = w_dir.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei))
    {
      SetError(error_out, fmt::format("Could not start installer process: {}",
                                      Common::GetLastErrorString()));
      return false;
    }

    s_update_triggered.store(true);
    return true;
  }

  const std::string staged_updater = StagedUpdaterPath();
  File::Delete(staged_updater, File::IfAbsentBehavior::NoConsoleWarning);

  if (!ExtractUpdaterFromZip(zip_path, staged_updater, error_out))
    return false;

  std::string args = fmt::format(
      "{} {} {} {}", QuoteWindowsArg(fmt::format("--update-zip={}", zip_path)),
      QuoteWindowsArg(fmt::format("--install-base-path={}", install_dir)),
      QuoteWindowsArg(fmt::format("--parent-pid={}", GetOwnProcessId())),
      QuoteWindowsArg(fmt::format("--log-file={}{}", File::GetUserPath(D_LOGS_IDX), UPDATER_LOG_FILE)));
  if (restart_mode == RestartMode::RESTART_AFTER_UPDATE)
  {
    args += " ";
    args += QuoteWindowsArg(fmt::format("--binary-to-restart={}", File::GetExePath()));
  }

  const std::wstring w_updater = UTF8ToWString(staged_updater);
  const std::wstring w_args = UTF8ToWString(args);
  const std::wstring w_dir = UTF8ToWString(install_dir);

  INFO_LOG_FMT(COMMON, "Launching updater '{}' (elevated={}): {}", staged_updater, needs_elevation,
               args);

  SHELLEXECUTEINFOW sei = {};
  sei.cbSize = sizeof(sei);
  sei.lpVerb = needs_elevation ? L"runas" : nullptr;
  sei.lpFile = w_updater.c_str();
  sei.lpParameters = w_args.c_str();
  sei.lpDirectory = w_dir.c_str();
  sei.nShow = SW_SHOWNORMAL;
  if (!ShellExecuteExW(&sei))
  {
    SetError(error_out,
             fmt::format("Could not start updater process: {}", Common::GetLastErrorString()));
    return false;
  }

  s_update_triggered.store(true);
  return true;

#elif defined(__APPLE__)
  const std::string bundle_path = File::GetBundleDirectory();
  if (bundle_path.empty() || !bundle_path.ends_with(".app"))
  {
    SetError(error_out, "Dolphin is not running from a macOS .app bundle.");
    return false;
  }
  if (bundle_path.find("/AppTranslocation/") != std::string::npos)
  {
    SetError(error_out, "Dolphin is running from a translocated location. Move Dolphin.app into "
                        "/Applications and try again.");
    return false;
  }

  const std::string src_updater = BundledUpdaterPath();
  if (!File::IsDirectory(src_updater))
  {
    SetError(error_out, fmt::format("Bundled updater not found at '{}'.", src_updater));
    return false;
  }

  const std::string staged_app = StagedUpdaterAppPath();
  File::DeleteDirRecursively(staged_app);
  File::CreateFullPath(staged_app);
  if (!File::Copy(src_updater, staged_app))
  {
    SetError(error_out, "Unable to stage Dolphin Updater.app.");
    return false;
  }

  const std::string updater_exe = staged_app + UPDATER_CONTENT_PATH;
  if (chmod(updater_exe.c_str(), 0700) != 0)
  {
    SetError(error_out, "Unable to set executable permissions on staged updater.");
    return false;
  }

  std::vector<std::string> argv_storage = {
      updater_exe,
      fmt::format("--update-zip={}", zip_path),
      fmt::format("--install-base-path={}", bundle_path),
      fmt::format("--parent-pid={}", GetOwnProcessId()),
      fmt::format("--log-file={}{}", File::GetUserPath(D_LOGS_IDX), UPDATER_LOG_FILE),
  };
  if (restart_mode == RestartMode::RESTART_AFTER_UPDATE)
    argv_storage.push_back(fmt::format("--binary-to-restart={}", bundle_path));

  std::vector<char*> argv;
  argv.reserve(argv_storage.size() + 1);
  for (std::string& s : argv_storage)
    argv.push_back(s.data());
  argv.push_back(nullptr);

  pid_t child_pid = 0;
  const int spawn_err = posix_spawn(&child_pid, updater_exe.c_str(), nullptr, nullptr, argv.data(),
                                    environ);
  if (spawn_err != 0)
  {
    SetError(error_out,
             fmt::format("Could not start updater process: {}", Common::StrerrorString(spawn_err)));
    return false;
  }

  s_update_triggered.store(true);
  return true;
#elif defined(__linux__) && !defined(__ANDROID__)
  const std::string appimage_path = GetLinuxAppImagePath();
  const std::string tarball_root = GetLinuxTarballRootDir();
  if (appimage_path.empty() && tarball_root.empty())
  {
    SetError(error_out, "Automatic updates are only supported for Linux AppImage and tarball builds.");
    return false;
  }

  const std::string cache_dir = File::GetUserPath(D_CACHE_IDX);
  const std::string script_path = cache_dir + "updater-linux.sh";
  File::CreateFullPath(script_path);

  const std::string restart_flag = restart_mode == RestartMode::RESTART_AFTER_UPDATE ? "1" : "0";
  std::string script =
      "#!/bin/sh\n"
      "set -eu\n"
      "PARENT_PID=\"$1\"\n"
      "PACKAGE=\"$2\"\n"
      "TARGET=\"$3\"\n"
      "RESTART=\"$4\"\n"
      "MODE=\"$5\"\n"
      "while kill -0 \"$PARENT_PID\" 2>/dev/null; do\n"
      "  sleep 0.2\n"
      "done\n"
      "if [ \"$MODE\" = \"appimage\" ]; then\n"
      "  TMP=\"${TARGET}.update.tmp\"\n"
      "  cp -f \"$PACKAGE\" \"$TMP\"\n"
      "  chmod +x \"$TMP\"\n"
      "  mv -f \"$TMP\" \"$TARGET\"\n"
      "  rm -f \"$PACKAGE\"\n"
      "  if [ \"$RESTART\" = \"1\" ]; then\n"
      "    \"$TARGET\" >/dev/null 2>&1 &\n"
      "  fi\n"
      "else\n"
      "  STAGE=\"${PACKAGE}.stage\"\n"
      "  rm -rf \"$STAGE\"\n"
      "  mkdir -p \"$STAGE\"\n"
      "  tar -xzf \"$PACKAGE\" -C \"$STAGE\"\n"
      "  TOP_DIR=$(find \"$STAGE\" -mindepth 1 -maxdepth 1 -type d | head -n 1)\n"
      "  if [ -n \"$TOP_DIR\" ]; then\n"
      "    cp -a \"$TOP_DIR\"/. \"$TARGET\"/\n"
      "  fi\n"
      "  rm -rf \"$STAGE\" \"$PACKAGE\"\n"
      "  if [ \"$RESTART\" = \"1\" ]; then\n"
      "    \"$TARGET/AppRun\" >/dev/null 2>&1 &\n"
      "  fi\n"
      "fi\n";

  {
    File::IOFile out(script_path, "wb");
    if (!out || !out.WriteBytes(script.data(), script.size()))
    {
      SetError(error_out, fmt::format("Failed to write Linux updater script '{}'.", script_path));
      return false;
    }
  }
  if (chmod(script_path.c_str(), 0700) != 0)
  {
    SetError(error_out, "Unable to set executable permissions on Linux updater script.");
    return false;
  }

  const std::string mode = !appimage_path.empty() ? "appimage" : "tarball";
  const std::string target = !appimage_path.empty() ? appimage_path : tarball_root;
  std::vector<std::string> argv_storage = {
      "/bin/sh",
      script_path,
      std::to_string(GetOwnProcessId()),
      zip_path,
      target,
      restart_flag,
      mode,
  };
  std::vector<char*> argv;
  argv.reserve(argv_storage.size() + 1);
  for (std::string& s : argv_storage)
    argv.push_back(s.data());
  argv.push_back(nullptr);

  pid_t child_pid = 0;
  const int spawn_err = posix_spawn(&child_pid, "/bin/sh", nullptr, nullptr, argv.data(), environ);
  if (spawn_err != 0)
  {
    SetError(error_out,
             fmt::format("Could not start updater process: {}", Common::StrerrorString(spawn_err)));
    return false;
  }

  s_update_triggered.store(true);
  return true;
#else
  SetError(error_out, "Automatic updates are not supported on this platform.");
  return false;
#endif
}
