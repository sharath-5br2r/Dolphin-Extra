// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "VideoCommon/PostProcessing/ShaderPackDownload.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <fmt/format.h>
#include <mz.h>
#include <mz_strm.h>
#include <mz_zip.h>
#include <mz_zip_rw.h>
#include <picojson.h>

#include "Common/CommonPaths.h"
#include "Common/FileUtil.h"
#include "Common/HttpRequest.h"
#include "Common/IOFile.h"
#include "Common/Logging/Log.h"
#include "Common/ScopeGuard.h"
#include "Common/StringUtil.h"
#include "Common/Version.h"
#include "VideoCommon/PostProcessing/PresetArchive.h"
#include "VideoCommon/PostProcessing/RetroCrisisInstall.h"
#include "VideoCommon/PostProcessing/ShaderPackSource.h"

namespace VideoCommon
{
namespace
{
namespace fs = std::filesystem;

constexpr char MARKER_DIR[] = ".shaderpacks";
constexpr char RETROCRISIS_PROFILE_MANIFEST[] = ".dolphin-retrocrisis-profile";
constexpr auto RESOLVE_TIMEOUT = std::chrono::seconds(30);
constexpr auto DOWNLOAD_TIMEOUT = std::chrono::seconds(60);

void SetError(std::string* error_out, std::string message)
{
  if (error_out != nullptr)
    *error_out = std::move(message);
}

std::string NormalizeRoot(const std::string& shaders_root)
{
  std::string root = shaders_root;
  while (!root.empty() && (root.back() == '/' || root.back() == '\\'))
    root.pop_back();
  return root;
}

bool IsSafeRelativePath(std::string_view rel)
{
  if (rel.empty() || rel.front() == '/' || rel.front() == '\\')
    return false;
  if (rel.size() >= 2 && rel[1] == ':')
    return false;
  if (rel.find('\\') != std::string_view::npos)
    return false;

  size_t pos = 0;
  while (pos < rel.size())
  {
    const size_t next = rel.find('/', pos);
    const size_t len = (next == std::string_view::npos) ? (rel.size() - pos) : (next - pos);
    if (rel.substr(pos, len) == "..")
      return false;
    pos = (next == std::string_view::npos) ? rel.size() : next + 1;
  }
  return true;
}

void NotifyStatus(const ShaderPackCallbacks* callbacks, const std::string& text)
{
  if (callbacks != nullptr && callbacks->on_status)
    callbacks->on_status(text);
}

void NotifyProgress(const ShaderPackCallbacks* callbacks, int value, int max)
{
  if (callbacks != nullptr && callbacks->on_progress)
    callbacks->on_progress(value, max);
}

bool IsCancelled(const ShaderPackCallbacks* callbacks)
{
  return callbacks != nullptr && callbacks->is_cancelled && callbacks->is_cancelled();
}

void SetActiveRequest(const ShaderPackCallbacks* callbacks, Common::HttpRequest* req)
{
  if (callbacks != nullptr && callbacks->on_active_request)
    callbacks->on_active_request(req);
}

bool IsValidZipArchive(const std::string& zip_path)
{
  void* reader = mz_zip_reader_create();
  if (reader == nullptr)
    return false;
  Common::ScopeGuard guard{[&] { mz_zip_reader_delete(&reader); }};
  return mz_zip_reader_open_file(reader, zip_path.c_str()) == MZ_OK;
}

Common::HttpRequest::Headers GitHubApiHeaders()
{
  return {
      {"Accept", "application/vnd.github+json"},
      {"User-Agent", Common::GetUserAgentStr()},
  };
}

Common::HttpRequest::Headers DownloadHeaders()
{
  return {
      {"User-Agent", Common::GetUserAgentStr()},
  };
}
}  // namespace

std::string GetShaderPackMarkerPath(const std::string& shaders_root, std::string_view id)
{
  const std::string root = NormalizeRoot(shaders_root);
  return fmt::format("{}/{}/{}.json", root, MARKER_DIR, id);
}

std::optional<InstalledShaderPack> ReadShaderPackMarker(const std::string& shaders_root,
                                                        std::string_view id)
{
  const std::string path = GetShaderPackMarkerPath(shaders_root, id);
  std::string text;
  if (!File::ReadFileToString(path, text))
    return std::nullopt;

  picojson::value root;
  if (!picojson::parse(root, text).empty() || !root.is<picojson::object>())
  {
    WARN_LOG_FMT(VIDEO, "ShaderPacks: marker {} is not valid JSON, ignoring.", path);
    return std::nullopt;
  }

  const auto& obj = root.get<picojson::object>();
  const auto get_string = [&obj](const char* key, std::string* out) {
    const auto it = obj.find(key);
    if (it == obj.end() || !it->second.is<std::string>())
      return false;
    *out = it->second.get<std::string>();
    return true;
  };

  InstalledShaderPack pack;
  const auto files_it = obj.find("files");
  if (!get_string("id", &pack.id) || !get_string("version", &pack.version) ||
      files_it == obj.end() || !files_it->second.is<picojson::array>())
  {
    WARN_LOG_FMT(VIDEO, "ShaderPacks: marker {} is missing required fields, ignoring.", path);
    return std::nullopt;
  }

  get_string("source_url", &pack.source_url);
  get_string("installed_at", &pack.installed_at);
  for (const picojson::value& v : files_it->second.get<picojson::array>())
  {
    if (!v.is<std::string>())
      continue;
    const std::string& entry = v.get<std::string>();
    if (IsSafeRelativePath(entry))
      pack.files.push_back(entry);
    else
      WARN_LOG_FMT(VIDEO, "ShaderPacks: marker {} lists unsafe path '{}', ignoring.", path, entry);
  }
  return pack;
}

bool WriteShaderPackMarker(const std::string& shaders_root, const InstalledShaderPack& pack,
                           std::string* error_out)
{
  const std::string path = GetShaderPackMarkerPath(shaders_root, pack.id);
  if (!File::CreateFullPath(path))
  {
    SetError(error_out, fmt::format("Failed to create marker directory for '{}'.", pack.id));
    return false;
  }

  picojson::array files;
  files.reserve(pack.files.size());
  for (const std::string& file : pack.files)
    files.emplace_back(file);

  picojson::object obj;
  obj["id"] = picojson::value(pack.id);
  obj["version"] = picojson::value(pack.version);
  obj["source_url"] = picojson::value(pack.source_url);
  obj["installed_at"] = picojson::value(pack.installed_at);
  obj["files"] = picojson::value(std::move(files));

  const std::string serialized = picojson::value(std::move(obj)).serialize();
  File::IOFile file(path, "wb");
  if (!file || !file.WriteBytes(serialized.data(), serialized.size()))
  {
    SetError(error_out, fmt::format("Failed to write marker '{}'.", path));
    return false;
  }
  return true;
}

bool RemoveShaderPackMarker(const std::string& shaders_root, std::string_view id)
{
  const std::string path = GetShaderPackMarkerPath(shaders_root, id);
  return !File::Exists(path) || File::Delete(path);
}

bool HasLegacyShaderPackInstall(const ShaderPackSource& source, const std::string& shaders_root)
{
  if (source.install_marker.empty())
    return false;
  if (ReadShaderPackMarker(shaders_root, source.id).has_value())
    return false;
  const std::string root = NormalizeRoot(shaders_root);
  return File::Exists(root + "/" + source.install_marker);
}

std::string CurrentShaderPackTimestamp()
{
  const std::time_t now = std::time(nullptr);
  std::tm utc{};
#ifdef _WIN32
  gmtime_s(&utc, &now);
#else
  gmtime_r(&now, &utc);
#endif
  char buffer[32];
  if (std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &utc) == 0)
    return {};
  return std::string(buffer);
}

std::optional<ResolvedShaderPackVersion>
ResolveLatestShaderPack(const ShaderPackSource& source, std::string* error_out,
                        const ShaderPackCallbacks* callbacks)
{
  if (IsCancelled(callbacks))
  {
    SetError(error_out, "Cancelled.");
    return std::nullopt;
  }

  Common::HttpRequest::ProgressCallback curl_progress = nullptr;
  if (callbacks != nullptr && callbacks->is_cancelled)
  {
    curl_progress = [callbacks](s64, s64, s64, s64) -> bool { return !IsCancelled(callbacks); };
  }

  Common::HttpRequest http(RESOLVE_TIMEOUT, std::move(curl_progress));
  if (!http.IsValid())
  {
    SetError(error_out, "Failed to initialize HTTP client.");
    return std::nullopt;
  }
  http.FollowRedirects(5);

  SetActiveRequest(callbacks, &http);
  Common::ScopeGuard req_guard{[&] { SetActiveRequest(callbacks, nullptr); }};
  if (IsCancelled(callbacks))
  {
    SetError(error_out, "Cancelled.");
    return std::nullopt;
  }

  const std::string url = GetShaderPackVersionUrl(source);
  const Common::HttpRequest::Response response = http.Get(url, GitHubApiHeaders());
  if (!response)
  {
    if (IsCancelled(callbacks))
    {
      SetError(error_out, "Cancelled.");
      return std::nullopt;
    }
    const s32 status = http.GetLastResponseCode();
    if (status == 403)
      SetError(error_out, "GitHub API rate limit reached; try again later.");
    else if (status > 0)
      SetError(error_out, fmt::format("Version check for {} failed (HTTP {}).", source.display_name,
                                      status));
    else
      SetError(error_out, fmt::format("Could not reach GitHub for {}.", source.display_name));
    return std::nullopt;
  }

  const std::string_view body(reinterpret_cast<const char*>(response->data()), response->size());
  ResolvedShaderPackVersion resolved;
  if (source.version_source == ShaderPackVersionSource::BranchHead)
  {
    std::string sha;
    if (!ParseShaderPackCommitJson(body, &sha, error_out))
      return std::nullopt;
    resolved.version = sha.substr(0, 12);
    resolved.download_url =
        fmt::format("https://github.com/{}/archive/{}.zip", source.github_repo, sha);
    return resolved;
  }

  if (!ParseShaderPackReleaseJson(source, body, &resolved, error_out))
    return std::nullopt;
  return resolved;
}

std::vector<std::string> ExpandShaderPackDependencies(const std::string& shaders_root,
                                                      std::span<const std::string> ids)
{
  std::vector<std::string> result;
  const auto add = [&result](std::string_view id) {
    if (std::ranges::find(result, id) == result.end())
      result.emplace_back(id);
  };

  for (const std::string& id : ids)
  {
    const ShaderPackSource* pack = FindShaderPackSource(id);
    if (pack == nullptr)
    {
      WARN_LOG_FMT(VIDEO, "ShaderPacks: ignoring unknown pack id '{}'.", id);
      continue;
    }
    for (const std::string& dep_id : pack->depends_on)
    {
      if (FindShaderPackSource(dep_id) == nullptr)
        continue;
      const std::optional<InstalledShaderPack> dep_marker =
          ReadShaderPackMarker(shaders_root, dep_id);
      if (!dep_marker.has_value() || dep_marker->version.empty())
        add(dep_id);
    }
    add(id);
  }
  return result;
}

void PruneEmptyDirectories(const std::string& dir)
{
  std::error_code ec;
  const fs::path root = StringToPath(dir);
  if (!fs::exists(root, ec) || !fs::is_directory(root, ec))
    return;

  std::vector<fs::path> dirs;
  for (auto it = fs::recursive_directory_iterator(root, ec);
       !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
  {
    if (it->is_directory(ec))
      dirs.push_back(it->path());
  }

  // Deepest first so parent directories become empty once empty children are removed.
  std::ranges::sort(dirs, [](const fs::path& a, const fs::path& b) {
    return a.native().size() > b.native().size();
  });

  for (const fs::path& d : dirs)
  {
    std::error_code dir_ec;
    if (fs::is_empty(d, dir_ec) && !dir_ec)
      fs::remove(d, dir_ec);
  }

  std::error_code root_ec;
  if (fs::is_empty(root, root_ec) && !root_ec)
    fs::remove(root, root_ec);
}

ShaderPackInstallResult InstallShaderPackFromLocalZip(const ShaderPackSource& source,
                                                      const std::string& local_zip_path,
                                                      const std::string& shaders_root,
                                                      const std::string& version,
                                                      const std::string& source_url,
                                                      const ShaderPackCallbacks* callbacks)
{
  ShaderPackInstallResult result;
  result.id = source.id;

  // Validate before modifying anything on disk.
  if (!IsValidZipArchive(local_zip_path))
  {
    result.message = fmt::format("Downloaded file for {} is not a valid zip archive.",
                                 source.display_name);
    return result;
  }

  const std::string root = NormalizeRoot(shaders_root);
  const std::string install_dir =
      source.install_subdir.empty() ? root : root + "/" + source.install_subdir;

  // Remove previously installed files recorded in the marker.
  if (const std::optional<InstalledShaderPack> previous =
          ReadShaderPackMarker(root, source.id);
      previous.has_value())
  {
    NotifyStatus(callbacks, fmt::format("Removing previous {}...", source.display_name));
    std::vector<std::string> remaining_files;
    for (const std::string& rel : previous->files)
    {
      const std::string path = root + "/" + rel;
      if (File::Exists(path) && !File::Delete(path))
      {
        WARN_LOG_FMT(VIDEO, "ShaderPacks: failed to delete '{}'.", path);
        remaining_files.push_back(rel);
      }
    }
    PruneEmptyDirectories(install_dir);

    // Invalidate the previous marker immediately once its tracked files have been removed so
    // an aborted or failed extraction that writes zero files never leaves a stale installed
    // marker behind.
    if (remaining_files.empty())
    {
      if (!RemoveShaderPackMarker(root, source.id))
        WARN_LOG_FMT(VIDEO, "ShaderPacks: failed to remove previous marker for '{}'.", source.id);
    }
    else
    {
      InstalledShaderPack incomplete = *previous;
      incomplete.version.clear();
      incomplete.files = std::move(remaining_files);
      std::string marker_error;
      if (!WriteShaderPackMarker(root, incomplete, &marker_error))
        WARN_LOG_FMT(VIDEO, "ShaderPacks: {}", marker_error);
    }
  }

  // Desktop full-pack installs include all RetroCrisis profiles; remove any legacy profile
  // filter manifest so MultipassPostProcessing::GetPresetList() exposes every profile.
  if (source.id == "retrocrisis")
  {
    const std::string legacy_manifest = install_dir + "/" + RETROCRISIS_PROFILE_MANIFEST;
    if (File::Exists(legacy_manifest))
      File::Delete(legacy_manifest);
  }

  NotifyStatus(callbacks, fmt::format("Extracting {}...", source.display_name));
  ArchiveExtractProgress extract_progress = nullptr;
  if (callbacks != nullptr && (callbacks->on_progress || callbacks->is_cancelled))
  {
    extract_progress = [callbacks](u32 done, u32 total) -> bool {
      NotifyProgress(callbacks, static_cast<int>(done), static_cast<int>(total));
      return !IsCancelled(callbacks);
    };
  }

  std::vector<std::string> written;
  u32 preset_count = 0;
  std::string extract_error;
  bool extracted = ExtractShaderPackZip(local_zip_path, install_dir, source.strip_components,
                                        source.extract_subpath, std::move(extract_progress),
                                        &written, &preset_count, &extract_error);

  if (extracted && written.empty())
  {
    extracted = false;
    extract_error = source.extract_subpath.empty() ? "No shader files found in archive." :
                                                     "No shader files found matching subpath.";
  }

  // Record whatever files landed so a retry or Uninstall can clean them up. An aborted
  // extraction records an empty version so the UI flags it as incomplete.
  if (extracted || !written.empty())
  {
    InstalledShaderPack marker;
    marker.id = source.id;
    marker.version = extracted ? version : std::string();
    marker.source_url = source_url;
    marker.installed_at = CurrentShaderPackTimestamp();
    marker.files.reserve(written.size());
    for (const std::string& rel : written)
    {
      marker.files.push_back(source.install_subdir.empty() ?
                                 rel :
                                 fmt::format("{}/{}", source.install_subdir, rel));
    }
    std::string marker_error;
    if (!WriteShaderPackMarker(root, marker, &marker_error))
      WARN_LOG_FMT(VIDEO, "ShaderPacks: {}", marker_error);
  }

  if (!extracted)
  {
    result.cancelled = (extract_error == "Cancelled.");
    result.message = std::move(extract_error);
    return result;
  }

  result.success = true;
  result.preset_count = preset_count;
  INFO_LOG_FMT(VIDEO, "ShaderPacks: installed {} {} ({} files, {} presets).", source.display_name,
               version, written.size(), preset_count);
  return result;
}

std::vector<ShaderPackInstallResult>
InstallShaderPacks(const std::string& shaders_root, std::span<const std::string> ids,
                   const ShaderPackCallbacks* callbacks)
{
  std::vector<ShaderPackInstallResult> results;
  const std::string root = NormalizeRoot(shaders_root);
  const std::vector<std::string> order = ExpandShaderPackDependencies(root, ids);
  if (order.empty())
    return results;

  std::vector<std::string> failed_ids;
  for (const std::string& id : order)
  {
    const ShaderPackSource* pack = FindShaderPackSource(id);
    if (pack == nullptr)
    {
      results.push_back({id, false, false, 0, fmt::format("Unknown shader pack '{}'.", id)});
      continue;
    }

    if (IsCancelled(callbacks))
    {
      results.push_back({id, false, true, 0, "Cancelled."});
      break;
    }

    // Skip if a required dependency failed earlier in this batch.
    bool missing_failed_dep = false;
    for (const std::string& dep_id : pack->depends_on)
    {
      if (std::ranges::find(failed_ids, dep_id) != failed_ids.end())
      {
        const ShaderPackSource* dep = FindShaderPackSource(dep_id);
        results.push_back({id, false, false, 0,
                           fmt::format("Requires {}, which failed to install.",
                                       dep != nullptr ? dep->display_name : dep_id)});
        failed_ids.push_back(id);
        missing_failed_dep = true;
        break;
      }
    }
    if (missing_failed_dep)
      continue;

    // 1. Resolve latest version.
    NotifyStatus(callbacks, fmt::format("Checking {}...", pack->display_name));
    NotifyProgress(callbacks, 0, 0);
    std::string error;
    const std::optional<ResolvedShaderPackVersion> resolved =
        ResolveLatestShaderPack(*pack, &error, callbacks);
    if (!resolved.has_value())
    {
      const bool cancelled = (error == "Cancelled.");
      results.push_back({id, false, cancelled, 0, std::move(error)});
      if (cancelled)
        break;
      failed_ids.push_back(id);
      continue;
    }

    // 2. Download archive.
    NotifyStatus(callbacks, fmt::format("Downloading {}...", pack->display_name));
    NotifyProgress(callbacks, 0, 0);
    Common::HttpRequest::ProgressCallback curl_progress = nullptr;
    if (callbacks != nullptr && (callbacks->on_progress || callbacks->is_cancelled))
    {
      curl_progress = [callbacks](s64 dltotal, s64 dlnow, s64, s64) -> bool {
        if (dltotal > 0)
        {
          // Scale into 0..10000 to avoid 32-bit overflow on large archives.
          const int scaled = static_cast<int>((dlnow * 10000) / dltotal);
          NotifyProgress(callbacks, std::clamp(scaled, 0, 10000), 10000);
        }
        else
        {
          NotifyProgress(callbacks, 0, 0);
        }
        return !IsCancelled(callbacks);
      };
    }

    Common::HttpRequest http(DOWNLOAD_TIMEOUT, std::move(curl_progress));
    if (!http.IsValid())
    {
      results.push_back({id, false, false, 0, "Failed to initialize HTTP client."});
      failed_ids.push_back(id);
      continue;
    }
    http.FollowRedirects(10);

    SetActiveRequest(callbacks, &http);
    Common::ScopeGuard req_guard{[&] { SetActiveRequest(callbacks, nullptr); }};
    if (IsCancelled(callbacks))
    {
      results.push_back({id, false, true, 0, "Cancelled."});
      break;
    }

    INFO_LOG_FMT(VIDEO, "Downloading shader pack '{}' ({}) from {}", pack->id, resolved->version,
                 resolved->download_url);
    const Common::HttpRequest::Response response =
        http.Get(resolved->download_url, DownloadHeaders());
    SetActiveRequest(callbacks, nullptr);

    if (!response)
    {
      if (IsCancelled(callbacks))
      {
        results.push_back({id, false, true, 0, "Cancelled."});
        break;
      }
      const s32 status = http.GetLastResponseCode();
      const std::string msg = status > 0 ?
                                  fmt::format("Download failed (HTTP {}).", status) :
                                  "Download failed.";
      results.push_back({id, false, false, 0, msg});
      failed_ids.push_back(id);
      continue;
    }

    if (response->empty())
    {
      results.push_back({id, false, false, 0, "Download was empty."});
      failed_ids.push_back(id);
      continue;
    }

    NotifyStatus(callbacks, fmt::format("Downloaded {} ({:.1f} MB).", pack->display_name,
                                        static_cast<double>(response->size()) / 1048576.0));

    const std::string tmp_dir = File::CreateTempDir();
    if (tmp_dir.empty())
    {
      results.push_back({id, false, false, 0, "Could not create temp directory."});
      failed_ids.push_back(id);
      continue;
    }
    Common::ScopeGuard tmp_guard{[&] { File::DeleteDirRecursively(tmp_dir); }};

    const std::string zip_path = tmp_dir + DIR_SEP "pack.zip";
    {
      File::IOFile zip(zip_path, "wb");
      if (!zip || !zip.WriteBytes(response->data(), response->size()))
      {
        results.push_back({id, false, false, 0, "Failed to write downloaded archive."});
        failed_ids.push_back(id);
        continue;
      }
    }

    // 3-6. Validate, remove previous, extract, record marker.
    ShaderPackInstallResult install_result = InstallShaderPackFromLocalZip(
        *pack, zip_path, root, resolved->version, resolved->download_url, callbacks);
    const bool cancelled = install_result.cancelled;
    const bool ok = install_result.success;
    results.push_back(std::move(install_result));
    if (cancelled)
      break;
    if (!ok)
      failed_ids.push_back(id);
  }

  return results;
}

bool UninstallShaderPack(const std::string& shaders_root, std::string_view id,
                         std::string* error_out)
{
  const ShaderPackSource* pack = FindShaderPackSource(id);
  if (pack == nullptr)
  {
    SetError(error_out, fmt::format("Unknown shader pack '{}'.", id));
    return false;
  }

  const std::string root = NormalizeRoot(shaders_root);
  const std::optional<InstalledShaderPack> installed = ReadShaderPackMarker(root, id);
  if (!installed.has_value())
  {
    SetError(error_out, fmt::format("{} is not installed.", pack->display_name));
    return false;
  }

  for (const std::string& rel : installed->files)
  {
    const std::string path = root + "/" + rel;
    if (File::Exists(path) && !File::Delete(path))
      WARN_LOG_FMT(VIDEO, "ShaderPacks: failed to delete '{}'.", path);
  }

  const std::string install_dir =
      pack->install_subdir.empty() ? root : root + "/" + pack->install_subdir;
  if (pack->id == "retrocrisis")
  {
    const std::string legacy_manifest = install_dir + "/" + RETROCRISIS_PROFILE_MANIFEST;
    if (File::Exists(legacy_manifest))
      File::Delete(legacy_manifest);
  }

  if (!pack->install_subdir.empty())
    PruneEmptyDirectories(install_dir);

  if (!RemoveShaderPackMarker(root, id))
  {
    SetError(error_out, fmt::format("Failed to remove the marker for {}.", pack->display_name));
    return false;
  }

  INFO_LOG_FMT(VIDEO, "ShaderPacks: uninstalled {} ({} files).", pack->display_name,
               installed->files.size());
  return true;
}

ShaderPackDownloadResult InstallShaderPackFromZip(const std::string& local_zip_path,
                                                  const std::string& dest_root)
{
  std::string error;
  const std::vector<std::string> presets =
      ExtractSanitizedArchive(local_zip_path, dest_root, &error);
  if (presets.empty() && !error.empty())
    return {false, 0, error};

  return {true, static_cast<u32>(presets.size()), ""};
}

ShaderPackDownloadResult DownloadAndInstallShaderPack(const std::string& url,
                                                      const std::string& dest_root,
                                                      DownloadProgress progress)
{
  INFO_LOG_FMT(VIDEO, "Downloading slang shader pack from {}", url);

  Common::HttpRequest::ProgressCallback curl_progress = nullptr;
  if (progress)
  {
    curl_progress = [progress](s64 dltotal, s64 dlnow, s64, s64) -> bool {
      return progress(dlnow, dltotal);
    };
  }

  Common::HttpRequest http(DOWNLOAD_TIMEOUT, std::move(curl_progress));
  http.FollowRedirects(10);

  const Common::HttpRequest::Response response = http.Get(url, DownloadHeaders());
  if (!response)
  {
    const std::string error =
        "download failed (HTTP " + std::to_string(http.GetLastResponseCode()) + ")";
    ERROR_LOG_FMT(VIDEO, "Slang shader pack {}", error);
    return {false, 0, error};
  }

  const std::string tmp_dir = File::CreateTempDir();
  if (tmp_dir.empty())
    return {false, 0, "could not create temp directory"};
  Common::ScopeGuard tmp_guard{[&] { File::DeleteDirRecursively(tmp_dir); }};

  const std::string zip_path = tmp_dir + DIR_SEP "shaders_slang.zip";
  {
    File::IOFile zip(zip_path, "wb");
    if (!zip || !zip.WriteBytes(response->data(), response->size()))
      return {false, 0, "failed to write downloaded archive"};
  }

  INFO_LOG_FMT(VIDEO, "Downloaded {} bytes; extracting shader pack into {}", response->size(),
               dest_root);
  return InstallShaderPackFromZip(zip_path, dest_root);
}

ShaderPackDownloadResult InstallShaderPackSource(const ShaderPackSource& source,
                                                 const std::string& local_zip_path,
                                                 const std::string& shaders_root)
{
  const std::string root = NormalizeRoot(shaders_root);
  const std::string dest =
      source.install_subdir.empty() ? root : root + DIR_SEP + source.install_subdir;

  std::vector<std::string> written;
  u32 preset_count = 0;
  std::string error;
  if (!ExtractShaderPackZip(local_zip_path, dest, source.strip_components, source.extract_subpath,
                            nullptr, &written, &preset_count, &error))
  {
    return {false, 0, error};
  }
  if (preset_count == 0)
  {
    const std::string message = source.extract_subpath.empty() ?
                                    "no shader presets found in archive" :
                                    "no shader presets found matching subpath";
    return {false, 0, message};
  }
  return {true, preset_count, ""};
}

ShaderPackDownloadResult DownloadShaderPackById(std::string_view id,
                                                const std::string& shaders_root,
                                                DownloadProgress progress,
                                                const std::string& profile)
{
  const ShaderPackSource* source = FindShaderPackSource(id);
  if (source == nullptr)
    return {false, 0, "unknown shader pack id"};

  // Retain Android's profile-scoped RetroCrisis installation when a profile is explicitly chosen.
  if (source->id == "retrocrisis" && !profile.empty())
  {
    for (const std::string& dep_id : MissingDependencies(*source, shaders_root))
    {
      const ShaderPackDownloadResult dep_result =
          DownloadShaderPackById(dep_id, shaders_root, progress);
      if (!dep_result.ok)
        return {false, 0, "failed to install dependency '" + dep_id + "': " + dep_result.error};
    }

    std::string resolve_error;
    const std::optional<ResolvedShaderPackVersion> resolved =
        ResolveLatestShaderPack(*source, &resolve_error);
    if (!resolved.has_value())
      return {false, 0, resolve_error};

    Common::HttpRequest::ProgressCallback curl_progress = nullptr;
    if (progress)
    {
      curl_progress = [progress](s64 dltotal, s64 dlnow, s64, s64) -> bool {
        return progress(dlnow, dltotal);
      };
    }

    Common::HttpRequest http(DOWNLOAD_TIMEOUT, std::move(curl_progress));
    http.FollowRedirects(10);
    const Common::HttpRequest::Response response =
        http.Get(resolved->download_url, DownloadHeaders());
    if (!response)
    {
      return {false, 0, fmt::format("download failed (HTTP {})", http.GetLastResponseCode())};
    }

    const std::string tmp_dir = File::CreateTempDir();
    if (tmp_dir.empty())
      return {false, 0, "could not create temp directory"};
    Common::ScopeGuard tmp_guard{[&] { File::DeleteDirRecursively(tmp_dir); }};

    const std::string zip_path = tmp_dir + DIR_SEP "pack.zip";
    {
      File::IOFile zip(zip_path, "wb");
      if (!zip || !zip.WriteBytes(response->data(), response->size()))
        return {false, 0, "failed to write downloaded archive"};
    }

    const std::string root = NormalizeRoot(shaders_root);
    const std::string install_root =
        source->install_subdir.empty() ? root : root + DIR_SEP + source->install_subdir;

    const std::string temp_extract = File::CreateTempDir();
    if (temp_extract.empty())
      return {false, 0, "could not create temp extraction directory"};
    Common::ScopeGuard extract_guard{[&] { File::DeleteDirRecursively(temp_extract); }};

    std::string extract_error;
    const std::vector<std::string> extracted =
        ExtractSanitizedArchive(zip_path, temp_extract, &extract_error);
    if (extracted.empty() && !extract_error.empty())
      return {false, 0, extract_error};

    const u32 preset_count = InstallRetroCrisisProfile(temp_extract, install_root, profile);
    if (preset_count == 0)
      return {false, 0, "no presets installed for profile"};
    return {true, preset_count, ""};
  }

  bool cancelled = false;
  ShaderPackCallbacks callbacks;
  if (progress)
  {
    callbacks.on_progress = [&progress, &cancelled](int done, int total) {
      if (!progress(done, total))
        cancelled = true;
    };
    callbacks.is_cancelled = [&cancelled]() { return cancelled; };
  }

  const std::vector<std::string> ids = {std::string(id)};
  const std::vector<ShaderPackInstallResult> results =
      InstallShaderPacks(shaders_root, ids, progress ? &callbacks : nullptr);
  for (const ShaderPackInstallResult& r : results)
  {
    if (r.id == id)
      return {r.success, r.preset_count, r.message};
  }
  if (!results.empty())
    return {results.back().success, results.back().preset_count, results.back().message};
  return {false, 0, "shader pack install produced no result"};
}
}  // namespace VideoCommon
