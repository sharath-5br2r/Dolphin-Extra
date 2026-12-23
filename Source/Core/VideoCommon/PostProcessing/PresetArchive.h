// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "Common/CommonTypes.h"

namespace VideoCommon
{
struct PresetImportResult
{
  bool ok = false;
  std::string preset_name;  // basename without ".slangp", ready for GFX_ENHANCE_POST_SHADER
  std::string error;        // set when ok == false
};

enum class ArchiveEntryDisposition
{
  Extract,
  Skip,
  Reject,
};

constexpr u64 SHADER_PACK_MAX_ENTRY_SIZE = 64ULL * 1024 * 1024;
constexpr u64 SHADER_PACK_MAX_TOTAL_SIZE = 1024ULL * 1024 * 1024;

// Return false to cancel extraction.
using ArchiveExtractProgress = std::function<bool(u32 done, u32 total)>;

// Validates and normalizes an archive entry path.
// Rejects absolute paths, backslashes, Windows drive prefixes, and ".." segments.
// Skips directory entries, entries stripped to empty, __MACOSX/, .DS_Store, and AppleDouble ._*
// entries, as well as entries not matching `strip_prefix` when non-empty.
ArchiveEntryDisposition TransformArchiveEntryName(std::string_view entry_name, u32 strip_components,
                                                  std::string_view strip_prefix,
                                                  std::string* relative_out,
                                                  std::string* error_out = nullptr);

// Extracts a zip archive into `dest_dir` with path hardening, size caps, cancellation, and
// progress reporting. Appends every extracted file's path (relative to `dest_dir`, '/' separated)
// to `written_files` (if non-null) — including partial writes if extraction aborts mid-way.
bool ExtractShaderPackZip(const std::string& zip_path, const std::string& dest_dir,
                          u32 strip_components, std::string_view strip_prefix,
                          ArchiveExtractProgress progress, std::vector<std::string>* written_files,
                          u32* preset_count_out, std::string* error_out);

bool ExtractShaderPackZipWithLimits(const std::string& zip_path, const std::string& dest_dir,
                                    u32 strip_components, std::string_view strip_prefix,
                                    ArchiveExtractProgress progress,
                                    std::vector<std::string>* written_files, u32* preset_count_out,
                                    std::string* error_out, u64 max_entry_size, u64 max_total_size);

// Extracts a .slangp bundle zip at zip_path into dest_root (typically the user Shaders dir),
// preserving the archive's internal directory structure. Requires exactly one .slangp entry
// in the archive; returns its extraction-relative name in preset_name.
PresetImportResult ImportPresetArchive(const std::string& zip_path, const std::string& dest_root);

// Shared, sanitized zip extractor used by ImportPresetArchive and legacy callers.
// Returns the extraction-relative names of all ".slangp" entries found (empty on failure; *error
// set).
std::vector<std::string> ExtractSanitizedArchive(const std::string& zip_path,
                                                 const std::string& dest_root, std::string* error,
                                                 const std::string& strip_prefix = "");
}  // namespace VideoCommon
