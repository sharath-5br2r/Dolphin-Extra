// Copyright 2018 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <functional>
#include <string>
#include <string_view>

#include "Common/CommonTypes.h"

namespace Common
{
class HttpRequest;
}

// Defines the GitHub Releases auto-update check, download, verification, and updater hand-off.
// UI-specific presentation lives in a frontend subclass (e.g. DolphinQt/Updater).
class AutoUpdateChecker
{
public:
  enum class CheckType
  {
    Automatic,
    Manual,
  };

  struct NewVersionInformation
  {
    std::string tag_name;
    std::string published_at;
    std::string release_notes_markdown;
    std::string release_url;
    std::string asset_name;
    std::string download_url;
    u64 download_size = 0;
    std::string expected_sha256;
  };

  enum class RestartMode
  {
    NO_RESTART_AFTER_UPDATE = 0,
    RESTART_AFTER_UPDATE,
  };

  // Return false to cancel the download.
  using DownloadProgress = std::function<bool(s64 downloaded, s64 total)>;

  virtual ~AutoUpdateChecker() = default;

  static bool SystemSupportsAutoUpdates();
  static std::string NormalizeUpdateTrack(std::string_view track);
  static std::string GetDefaultUpdateZipPath();
  static void CleanupFromPreviousUpdate();

  // Checks GitHub Releases for a newer fork build.
  // `version_override` overrides Common::GetScmDescStr() when non-empty (for testing).
  void CheckForUpdate(std::string_view update_track, std::string_view version_override,
                      std::string_view skipped_version, CheckType check_type);

  // Downloads and verifies (size + optional SHA-256) the release archive to `dest_zip_path`.
  static bool DownloadUpdate(const NewVersionInformation& info, const std::string& dest_zip_path,
                             DownloadProgress progress = nullptr,
                             std::function<void(Common::HttpRequest*)> on_active_request = nullptr,
                             std::string* error_out = nullptr);

  // Launches the platform updater binary to apply `zip_path` once the current process exits.
  bool TriggerUpdate(const std::string& zip_path, RestartMode restart_mode,
                     std::string* error_out = nullptr);

protected:
  virtual void OnUpdateAvailable(const NewVersionInformation& info) = 0;
  virtual void OnUpToDate(CheckType check_type) {}
  virtual void OnCheckFailed(CheckType check_type, const std::string& error) {}
};
