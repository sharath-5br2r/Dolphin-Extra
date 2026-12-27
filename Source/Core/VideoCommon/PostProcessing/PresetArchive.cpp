// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "VideoCommon/PostProcessing/PresetArchive.h"

#include <algorithm>
#include <filesystem>
#include <string_view>
#include <system_error>

#include <fmt/format.h>
#include <mz.h>
#include <mz_strm.h>
#include <mz_zip.h>
#include <mz_zip_rw.h>

#include "Common/FileUtil.h"
#include "Common/IOFile.h"
#include "Common/Logging/Log.h"
#include "Common/MinizipUtil.h"
#include "Common/ScopeGuard.h"
#include "Common/StringUtil.h"

namespace VideoCommon
{
namespace
{
namespace fs = std::filesystem;

void SetError(std::string* error_out, std::string message)
{
  if (error_out != nullptr)
    *error_out = std::move(message);
}

bool IsPathWithinRoot(const fs::path& root, const fs::path& candidate)
{
  auto [root_it, cand_it] =
      std::mismatch(root.begin(), root.end(), candidate.begin(), candidate.end());
  return root_it == root.end() && cand_it != candidate.end();
}

std::string BaseNameWithoutSlangp(const std::string& entry)
{
  const auto slash = entry.find_last_of('/');
  const std::string base = slash == std::string::npos ? entry : entry.substr(slash + 1);
  constexpr std::string_view kExt = ".slangp";
  if (base.size() >= kExt.size() && base.compare(base.size() - kExt.size(), kExt.size(), kExt) == 0)
    return base.substr(0, base.size() - kExt.size());
  return base;
}

size_t PathDepth(const std::string& name)
{
  return static_cast<size_t>(std::count(name.begin(), name.end(), '/'));
}

bool HasSlangpExtension(std::string_view path)
{
  return path.ends_with(".slangp");
}
}  // namespace

ArchiveEntryDisposition TransformArchiveEntryName(std::string_view entry_name, u32 strip_components,
                                                  std::string_view strip_prefix,
                                                  std::string* relative_out, std::string* error_out)
{
  if (entry_name.empty())
    return ArchiveEntryDisposition::Skip;

  // Reject anything that could escape the destination before inspecting components.
  if (entry_name.front() == '/' || entry_name.find('\\') != std::string_view::npos ||
      (entry_name.size() >= 2 && entry_name[1] == ':'))
  {
    SetError(error_out, fmt::format("Refusing unsafe archive entry '{}'.", entry_name));
    return ArchiveEntryDisposition::Reject;
  }

  const bool is_directory = entry_name.back() == '/';
  std::vector<std::string_view> parts;
  size_t start = 0;
  while (start <= entry_name.size())
  {
    const size_t end = entry_name.find('/', start);
    const std::string_view part =
        entry_name.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
    if (part == "..")
    {
      SetError(error_out, fmt::format("Refusing unsafe archive entry '{}'.", entry_name));
      return ArchiveEntryDisposition::Reject;
    }
    if (!part.empty() && part != ".")
      parts.push_back(part);
    if (end == std::string_view::npos)
      break;
    start = end + 1;
  }

  if (is_directory || parts.size() <= strip_components)
    return ArchiveEntryDisposition::Skip;

  for (const std::string_view part : parts)
  {
    if (part == "__MACOSX")
      return ArchiveEntryDisposition::Skip;
  }
  if (parts.back() == ".DS_Store" || parts.back().starts_with("._"))
    return ArchiveEntryDisposition::Skip;

  std::string joined;
  for (size_t i = strip_components; i < parts.size(); ++i)
  {
    if (i > strip_components)
      joined.push_back('/');
    joined.append(parts[i]);
  }

  if (!strip_prefix.empty())
  {
    if (!joined.starts_with(strip_prefix))
      return ArchiveEntryDisposition::Skip;
    joined.erase(0, strip_prefix.size());
    if (joined.empty())
      return ArchiveEntryDisposition::Skip;
  }

  if (relative_out != nullptr)
    *relative_out = std::move(joined);
  return ArchiveEntryDisposition::Extract;
}

bool ExtractShaderPackZip(const std::string& zip_path, const std::string& dest_dir,
                          u32 strip_components, std::string_view strip_prefix,
                          ArchiveExtractProgress progress, std::vector<std::string>* written_files,
                          u32* preset_count_out, std::string* error_out)
{
  return ExtractShaderPackZipWithLimits(zip_path, dest_dir, strip_components, strip_prefix,
                                        std::move(progress), written_files, preset_count_out,
                                        error_out, SHADER_PACK_MAX_ENTRY_SIZE,
                                        SHADER_PACK_MAX_TOTAL_SIZE);
}

bool ExtractShaderPackZipWithLimits(const std::string& zip_path, const std::string& dest_dir,
                                    u32 strip_components, std::string_view strip_prefix,
                                    ArchiveExtractProgress progress,
                                    std::vector<std::string>* written_files, u32* preset_count_out,
                                    std::string* error_out, u64 max_entry_size, u64 max_total_size)
{
  if (preset_count_out != nullptr)
    *preset_count_out = 0;

  void* reader = mz_zip_reader_create();
  if (reader == nullptr)
  {
    SetError(error_out, "Failed to create zip reader.");
    return false;
  }
  Common::ScopeGuard reader_guard{[&] { mz_zip_reader_delete(&reader); }};

  if (mz_zip_reader_open_file(reader, zip_path.c_str()) != MZ_OK)
  {
    SetError(error_out, "Could not open archive.");
    return false;
  }

  // Count entries upfront for deterministic progress reporting.
  u32 total_entries = 0;
  int32_t count_status = mz_zip_reader_goto_first_entry(reader);
  while (count_status == MZ_OK)
  {
    ++total_entries;
    count_status = mz_zip_reader_goto_next_entry(reader);
  }
  if (count_status != MZ_END_OF_LIST && count_status != MZ_OK)
  {
    SetError(error_out, "Failed while reading archive directory.");
    return false;
  }

  if (!File::CreateFullPath(dest_dir + "/"))
  {
    SetError(error_out, fmt::format("Failed to create destination directory '{}'.", dest_dir));
    return false;
  }

  std::error_code ec;
  const fs::path dest_canonical = fs::weakly_canonical(StringToPath(dest_dir), ec);
  if (ec || dest_canonical.empty())
  {
    SetError(error_out, fmt::format("Failed to resolve destination directory '{}'.", dest_dir));
    return false;
  }

  if (total_entries == 0)
    return true;

  u64 total_size = 0;
  u32 entry_index = 0;
  std::string relative;
  int32_t status = mz_zip_reader_goto_first_entry(reader);
  while (status == MZ_OK)
  {
    if (progress && !progress(entry_index, total_entries))
    {
      SetError(error_out, "Cancelled.");
      return false;
    }

    mz_zip_file* info = nullptr;
    if (mz_zip_reader_entry_get_info(reader, &info) != MZ_OK || info == nullptr)
    {
      SetError(error_out, fmt::format("Failed to read archive entry {}.", entry_index));
      return false;
    }

    const std::string_view raw_name = info->filename != nullptr ? info->filename : "";
    switch (TransformArchiveEntryName(raw_name, strip_components, strip_prefix, &relative,
                                      error_out))
    {
    case ArchiveEntryDisposition::Skip:
      ++entry_index;
      if (progress && !progress(entry_index, total_entries))
      {
        SetError(error_out, "Cancelled.");
        return false;
      }
      status = mz_zip_reader_goto_next_entry(reader);
      continue;
    case ArchiveEntryDisposition::Reject:
      return false;
    case ArchiveEntryDisposition::Extract:
      break;
    }

    // Check uncompressed size before allocating.
    if (info->uncompressed_size < 0)
    {
      SetError(error_out, fmt::format("Archive entry '{}' has invalid size.", raw_name));
      return false;
    }
    const u64 entry_size = static_cast<u64>(info->uncompressed_size);
    if (entry_size > max_entry_size || entry_size > max_total_size - total_size)
    {
      SetError(error_out,
               fmt::format("Archive entry '{}' is too large ({} bytes).", raw_name, entry_size));
      return false;
    }
    total_size += entry_size;

    const fs::path out_fs = fs::weakly_canonical(dest_canonical / StringToPath(relative), ec);
    if (ec || !IsPathWithinRoot(dest_canonical, out_fs))
    {
      SetError(error_out,
               fmt::format("Refusing to write '{}' outside the destination directory.", raw_name));
      return false;
    }

    const std::string out_path = PathToString(out_fs);
    if (!File::CreateFullPath(out_path))
    {
      SetError(error_out, fmt::format("Failed to create path for '{}'.", relative));
      return false;
    }

    std::vector<u8> buffer(static_cast<size_t>(entry_size));
    if (entry_size != 0 && !Common::ReadFileFromZip(reader, &buffer))
    {
      SetError(error_out, fmt::format("Failed to read archive entry '{}'.", relative));
      return false;
    }

    File::IOFile out(out_path, "wb");
    if (!out || (!buffer.empty() && !out.WriteBytes(buffer.data(), buffer.size())))
    {
      SetError(error_out, fmt::format("Failed to write '{}'.", out_path));
      return false;
    }

    if (written_files != nullptr)
      written_files->push_back(relative);
    if (preset_count_out != nullptr && HasSlangpExtension(relative))
      ++(*preset_count_out);

    ++entry_index;
    if (progress && !progress(entry_index, total_entries))
    {
      SetError(error_out, "Cancelled.");
      return false;
    }
    status = mz_zip_reader_goto_next_entry(reader);
  }

  if (status != MZ_END_OF_LIST && status != MZ_OK)
  {
    SetError(error_out, "Failed while iterating archive.");
    return false;
  }

  return true;
}

std::vector<std::string> ExtractSanitizedArchive(const std::string& zip_path,
                                                 const std::string& dest_root, std::string* error,
                                                 const std::string& strip_prefix)
{
  std::vector<std::string> written;
  u32 preset_count = 0;
  if (!ExtractShaderPackZip(zip_path, dest_root, /*strip_components=*/0, strip_prefix, nullptr,
                            &written, &preset_count, error))
  {
    return {};
  }

  std::vector<std::string> slangp_entries;
  slangp_entries.reserve(preset_count);
  for (std::string& rel : written)
  {
    if (HasSlangpExtension(rel))
      slangp_entries.push_back(std::move(rel));
  }
  return slangp_entries;
}

PresetImportResult ImportPresetArchive(const std::string& zip_path, const std::string& dest_root)
{
  std::string error;
  const std::vector<std::string> presets = ExtractSanitizedArchive(zip_path, dest_root, &error);
  if (presets.empty() && !error.empty())
    return {false, "", error};

  if (presets.empty())
    return {false, "", "archive contains no .slangp preset"};

  // Pick the shallowest preset; if a tie remains, it is ambiguous.
  std::string chosen = presets.front();
  size_t chosen_depth = PathDepth(chosen);
  size_t shallowest_count = 1;
  for (size_t i = 1; i < presets.size(); ++i)
  {
    const size_t depth = PathDepth(presets[i]);
    if (depth < chosen_depth)
    {
      chosen = presets[i];
      chosen_depth = depth;
      shallowest_count = 1;
    }
    else if (depth == chosen_depth)
    {
      ++shallowest_count;
    }
  }

  if (shallowest_count > 1)
    return {false, "", "archive contains multiple .slangp presets"};

  return {true, BaseNameWithoutSlangp(chosen), ""};
}
}  // namespace VideoCommon
