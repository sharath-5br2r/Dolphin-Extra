// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace UpdaterZip
{
using ProgressCallback = std::function<void(int done, int total, const std::string& current_file)>;

enum class EntryAction
{
  Extract,
  Skip,
  Reject,
};

// If every file entry in `raw_entries` shares a single top-level directory prefix (e.g.
// "dolphin-2606-fork-15-windows-x64/"), returns that prefix including the trailing '/'.
// Otherwise returns an empty string.
std::string DetectCommonTopDirectory(std::span<const std::string> raw_entries);

// Validates and normalizes a zip entry name against Zip-Slip traversal and strips `strip_prefix`.
EntryAction NormalizeEntryName(std::string_view raw_name, std::string_view strip_prefix,
                               std::string* relative_out, std::string* error_out = nullptr);

// Extracts all files from `zip_path` into `staging_dir` (auto-stripping a single common root
// folder when present) and populates `staged_files_out` with '/' separated relative paths.
bool StageZipUpdate(const std::string& zip_path, const std::string& staging_dir,
                    std::vector<std::string>* staged_files_out,
                    ProgressCallback progress = nullptr, std::string* error_out = nullptr);

// Moves every file listed in `staged_files` from `staging_dir` into `install_dir`, overwriting
// existing files while leaving all untracked files (e.g. portable.txt, User/) untouched.
bool CommitStagedUpdate(const std::string& staging_dir, const std::string& install_dir,
                        std::span<const std::string> staged_files,
                        ProgressCallback progress = nullptr, std::string* error_out = nullptr);
}  // namespace UpdaterZip
