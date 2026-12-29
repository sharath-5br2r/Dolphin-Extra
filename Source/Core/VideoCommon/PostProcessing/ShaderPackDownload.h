// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Common/CommonTypes.h"
#include "VideoCommon/PostProcessing/ShaderPackSource.h"

namespace Common
{
class HttpRequest;
}

namespace VideoCommon
{
// The canonical libretro slang shader pack on the buildbot (retained for legacy callers).
constexpr char SLANG_SHADER_PACK_URL[] =
    "https://buildbot.libretro.com/assets/frontend/shaders_slang.zip";

struct ShaderPackDownloadResult
{
  bool ok = false;
  u32 preset_count = 0;  // number of .slangp files extracted from the pack
  std::string error;     // set when ok == false
};

struct InstalledShaderPack
{
  std::string id;
  std::string version;  // empty when extraction aborted/cancelled part-way
  std::string source_url;
  std::string installed_at;
  std::vector<std::string> files;  // relative to shaders_root, '/' separators
};

struct ShaderPackInstallResult
{
  std::string id;
  bool success = false;
  bool cancelled = false;
  u32 preset_count = 0;
  std::string message;  // error text, or empty on success
};

struct ShaderPackCallbacks
{
  // Status text updates for the UI (e.g. "Downloading libretro slang shaders...").
  std::function<void(const std::string&)> on_status;
  // Progress updates (value, max). max == 0 represents an indeterminate progress bar.
  std::function<void(int, int)> on_progress;
  // Returns true once the caller has requested cancellation.
  std::function<bool()> is_cancelled;
  // Notified with the active HttpRequest pointer while a network transfer runs, then nullptr
  // before the HttpRequest is destroyed, so callers can invoke HttpRequest::Cancel() safely.
  std::function<void(Common::HttpRequest*)> on_active_request;
};

// Progress callback: (bytes_downloaded, bytes_total). bytes_total may be 0 if the server
// does not report Content-Length. Return false to cancel the download. May be null.
using DownloadProgress = std::function<bool(s64 downloaded, s64 total)>;

// Marker files stored at <shaders_root>/.shaderpacks/<id>.json.
std::string GetShaderPackMarkerPath(const std::string& shaders_root, std::string_view id);
std::optional<InstalledShaderPack> ReadShaderPackMarker(const std::string& shaders_root,
                                                        std::string_view id);
bool WriteShaderPackMarker(const std::string& shaders_root, const InstalledShaderPack& pack,
                           std::string* error_out = nullptr);
bool RemoveShaderPackMarker(const std::string& shaders_root, std::string_view id);

// True if `source` appears to have been installed prior to marker tracking (install_marker exists
// on disk, with no JSON marker file).
bool HasLegacyShaderPackInstall(const ShaderPackSource& source, const std::string& shaders_root);

// UTC timestamp formatted as YYYY-MM-DDTHH:MM:SSZ.
std::string CurrentShaderPackTimestamp();

// Resolves the latest version and download URL for `source` from the GitHub API.
std::optional<ResolvedShaderPackVersion>
ResolveLatestShaderPack(const ShaderPackSource& source, std::string* error_out = nullptr,
                        const ShaderPackCallbacks* callbacks = nullptr);

// Install order for `ids`: missing dependencies are inserted before their dependents;
// duplicates and unknown ids are dropped.
std::vector<std::string> ExpandShaderPackDependencies(const std::string& shaders_root,
                                                      std::span<const std::string> ids);

// Removes empty directories below and including `dir`, deepest first.
void PruneEmptyDirectories(const std::string& dir);

// Network-free core of InstallShaderPacks: validates `local_zip_path`, removes any previously
// tracked files for `source`, extracts into `shaders_root`, and records the marker.
ShaderPackInstallResult InstallShaderPackFromLocalZip(const ShaderPackSource& source,
                                                      const std::string& local_zip_path,
                                                      const std::string& shaders_root,
                                                      const std::string& version,
                                                      const std::string& source_url,
                                                      const ShaderPackCallbacks* callbacks = nullptr);

// Installs or updates `ids` (with dependencies expanded) under `shaders_root`.
// Deletes a previously installed version only after the replacement archive is downloaded and
// validated.
std::vector<ShaderPackInstallResult>
InstallShaderPacks(const std::string& shaders_root, std::span<const std::string> ids,
                   const ShaderPackCallbacks* callbacks = nullptr);

// Deletes files recorded in the pack's marker, prunes empty directories under its install subdir,
// and removes the marker. Fails if the pack has no marker.
bool UninstallShaderPack(const std::string& shaders_root, std::string_view id,
                         std::string* error_out = nullptr);

// Downloads a shader pack from `url` and extracts it (sanitized) into `dest_root`. Blocking.
ShaderPackDownloadResult DownloadAndInstallShaderPack(const std::string& url,
                                                      const std::string& dest_root,
                                                      DownloadProgress progress = nullptr);

// Extracts an already-downloaded pack zip at local_zip_path into dest_root.
ShaderPackDownloadResult InstallShaderPackFromZip(const std::string& local_zip_path,
                                                  const std::string& dest_root);

// Installs an already-downloaded zip for a known source, applying its strip_components,
// extract_subpath, and install_subdir under shaders_root.
ShaderPackDownloadResult InstallShaderPackSource(const ShaderPackSource& source,
                                                 const std::string& local_zip_path,
                                                 const std::string& shaders_root);

// Downloads + installs the source with the given id into shaders_root (used by Android JNI and
// legacy callers). When `id == "retrocrisis"` and `profile` is non-empty, performs profile-scoped
// installation; otherwise installs all files through InstallShaderPacks.
ShaderPackDownloadResult DownloadShaderPackById(std::string_view id,
                                                const std::string& shaders_root,
                                                DownloadProgress progress = nullptr,
                                                const std::string& profile = "");
}  // namespace VideoCommon
