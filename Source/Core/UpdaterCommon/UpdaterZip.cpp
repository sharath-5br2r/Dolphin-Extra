// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "UpdaterCommon/UpdaterZip.h"

#include <algorithm>
#include <filesystem>
#include <system_error>

#include <fmt/format.h>
#include <mz.h>
#include <mz_strm.h>
#include <mz_zip.h>
#include <mz_zip_rw.h>

#include "Common/CommonFuncs.h"
#include "Common/FileUtil.h"
#include "Common/IOFile.h"
#include "Common/MinizipUtil.h"
#include "Common/ScopeGuard.h"
#include "Common/StringUtil.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <cstdio>
#endif

namespace UpdaterZip
{
namespace
{
namespace fs = std::filesystem;

void SetError(std::string* error_out, std::string message)
{
  if (error_out != nullptr)
    *error_out = std::move(message);
}

std::string NormalizeSlashes(std::string_view raw)
{
  std::string out(raw);
  std::replace(out.begin(), out.end(), '\\', '/');
  return out;
}

bool IsPathWithinRoot(const fs::path& root, const fs::path& candidate)
{
  auto [root_it, cand_it] =
      std::mismatch(root.begin(), root.end(), candidate.begin(), candidate.end());
  return root_it == root.end() && cand_it != candidate.end();
}
}  // namespace

std::string DetectCommonTopDirectory(std::span<const std::string> raw_entries)
{
  std::string candidate;
  for (const std::string& raw : raw_entries)
  {
    const std::string norm = NormalizeSlashes(raw);
    if (norm.empty() || norm.back() == '/')
      continue;
    const size_t slash = norm.find('/');
    if (slash == std::string::npos)
      return {};
    const std::string prefix = norm.substr(0, slash + 1);
    if (prefix == "__MACOSX/")
      continue;
    if (candidate.empty())
      candidate = prefix;
    else if (candidate != prefix)
      return {};
  }
  return candidate;
}

EntryAction NormalizeEntryName(std::string_view raw_name, std::string_view strip_prefix,
                               std::string* relative_out, std::string* error_out)
{
  if (raw_name.empty())
    return EntryAction::Skip;

  const std::string norm = NormalizeSlashes(raw_name);
  if (norm.front() == '/' || (norm.size() >= 2 && norm[1] == ':'))
  {
    SetError(error_out, fmt::format("Refusing unsafe archive entry '{}'.", raw_name));
    return EntryAction::Reject;
  }

  const bool is_dir = norm.back() == '/';
  std::vector<std::string_view> parts;
  size_t pos = 0;
  while (pos <= norm.size())
  {
    const size_t slash = norm.find('/', pos);
    const std::string_view part =
        std::string_view(norm).substr(pos, slash == std::string::npos ? std::string_view::npos :
                                                                        slash - pos);
    if (part == "..")
    {
      SetError(error_out, fmt::format("Refusing unsafe archive entry '{}'.", raw_name));
      return EntryAction::Reject;
    }
    if (!part.empty() && part != ".")
      parts.push_back(part);
    if (slash == std::string::npos)
      break;
    pos = slash + 1;
  }

  if (is_dir || parts.empty())
    return EntryAction::Skip;

  for (const std::string_view p : parts)
  {
    if (p == "__MACOSX")
      return EntryAction::Skip;
  }
  if (parts.back() == ".DS_Store")
    return EntryAction::Skip;

  std::string joined;
  for (size_t i = 0; i < parts.size(); ++i)
  {
    if (i > 0)
      joined.push_back('/');
    joined.append(parts[i]);
  }

  if (!strip_prefix.empty())
  {
    if (!joined.starts_with(strip_prefix))
      return EntryAction::Skip;
    joined.erase(0, strip_prefix.size());
    if (joined.empty())
      return EntryAction::Skip;
  }

  if (relative_out != nullptr)
    *relative_out = std::move(joined);
  return EntryAction::Extract;
}

bool StageZipUpdate(const std::string& zip_path, const std::string& staging_dir,
                    std::vector<std::string>* staged_files_out, ProgressCallback progress,
                    std::string* error_out)
{
  void* reader = mz_zip_reader_create();
  if (reader == nullptr)
  {
    SetError(error_out, "Failed to create zip reader.");
    return false;
  }
  Common::ScopeGuard reader_guard{[&] { mz_zip_reader_delete(&reader); }};

  if (mz_zip_reader_open_file(reader, zip_path.c_str()) != MZ_OK)
  {
    SetError(error_out, fmt::format("Failed to open update archive '{}'.", zip_path));
    return false;
  }

  // Pass 1: collect raw entry names to detect a single top-level wrapper directory.
  std::vector<std::string> raw_entries;
  int32_t status = mz_zip_reader_goto_first_entry(reader);
  while (status == MZ_OK)
  {
    mz_zip_file* info = nullptr;
    if (mz_zip_reader_entry_get_info(reader, &info) != MZ_OK || info == nullptr)
    {
      SetError(error_out, "Failed to read archive entry metadata.");
      return false;
    }
    raw_entries.emplace_back(info->filename != nullptr ? info->filename : "");
    status = mz_zip_reader_goto_next_entry(reader);
  }
  if (status != MZ_END_OF_LIST && status != MZ_OK)
  {
    SetError(error_out, "Failed while scanning update archive.");
    return false;
  }

  const std::string strip_prefix = DetectCommonTopDirectory(raw_entries);

  // Validate all entries before touching the filesystem.
  int total_files = 0;
  for (const std::string& raw : raw_entries)
  {
    std::string rel;
    const EntryAction action = NormalizeEntryName(raw, strip_prefix, &rel, error_out);
    if (action == EntryAction::Reject)
      return false;
    if (action == EntryAction::Extract)
      ++total_files;
  }
  if (total_files == 0)
  {
    SetError(error_out, "Update archive contains no files.");
    return false;
  }

  if (!File::CreateFullPath(staging_dir + "/"))
  {
    SetError(error_out, fmt::format("Failed to create staging directory '{}'.", staging_dir));
    return false;
  }
  std::error_code ec;
  const fs::path staging_canonical = fs::weakly_canonical(StringToPath(staging_dir), ec);
  if (ec || staging_canonical.empty())
  {
    SetError(error_out, fmt::format("Failed to resolve staging directory '{}'.", staging_dir));
    return false;
  }

  // Pass 2: extract every validated file into staging_dir.
  std::vector<std::string> staged;
  staged.reserve(static_cast<size_t>(total_files));
  int done = 0;

  status = mz_zip_reader_goto_first_entry(reader);
  while (status == MZ_OK)
  {
    mz_zip_file* info = nullptr;
    if (mz_zip_reader_entry_get_info(reader, &info) != MZ_OK || info == nullptr)
    {
      SetError(error_out, "Failed to read archive entry.");
      return false;
    }
    const std::string_view raw = info->filename != nullptr ? info->filename : "";
    std::string rel;
    const EntryAction action = NormalizeEntryName(raw, strip_prefix, &rel, error_out);
    if (action == EntryAction::Reject)
      return false;
    if (action == EntryAction::Skip)
    {
      status = mz_zip_reader_goto_next_entry(reader);
      continue;
    }

    if (progress)
      progress(done, total_files, rel);

    const fs::path out_fs = fs::weakly_canonical(staging_canonical / StringToPath(rel), ec);
    if (ec || !IsPathWithinRoot(staging_canonical, out_fs))
    {
      SetError(error_out, fmt::format("Refusing to write '{}' outside staging directory.", raw));
      return false;
    }

    const std::string out_path = PathToString(out_fs);
    if (!File::CreateFullPath(out_path))
    {
      SetError(error_out, fmt::format("Failed to create staging path for '{}'.", rel));
      return false;
    }

    if (info->uncompressed_size < 0)
    {
      SetError(error_out, fmt::format("Archive entry '{}' has invalid size.", raw));
      return false;
    }
    std::vector<u8> buffer(static_cast<size_t>(info->uncompressed_size));
    if (!buffer.empty() && !Common::ReadFileFromZip(reader, &buffer))
    {
      SetError(error_out, fmt::format("Failed to decompress '{}'.", rel));
      return false;
    }

    File::IOFile out(out_path, "wb");
    if (!out || (!buffer.empty() && !out.WriteBytes(buffer.data(), buffer.size())))
    {
      SetError(error_out, fmt::format("Failed to write '{}'.", out_path));
      return false;
    }

    staged.push_back(std::move(rel));
    ++done;
    if (progress)
      progress(done, total_files, staged.back());

    status = mz_zip_reader_goto_next_entry(reader);
  }

  if (staged_files_out != nullptr)
    *staged_files_out = std::move(staged);
  return true;
}

bool CommitStagedUpdate(const std::string& staging_dir, const std::string& install_dir,
                        std::span<const std::string> staged_files, ProgressCallback progress,
                        std::string* error_out)
{
  const int total = static_cast<int>(staged_files.size());
  int done = 0;
  for (const std::string& rel : staged_files)
  {
    if (progress)
      progress(done, total, rel);

    const std::string src = staging_dir + "/" + rel;
    const std::string dst = install_dir + "/" + rel;
    if (!File::CreateFullPath(dst))
    {
      SetError(error_out, fmt::format("Failed to create target directory for '{}'.", rel));
      return false;
    }

#ifdef _WIN32
    const std::wstring w_src = UTF8ToWString(src);
    const std::wstring w_dst = UTF8ToWString(dst);
    if (!MoveFileExW(w_src.c_str(), w_dst.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED))
    {
      SetError(error_out, fmt::format("Failed to move '{}' to '{}': {}", src, dst,
                                      Common::GetLastErrorString()));
      return false;
    }
#else
    if (std::rename(src.c_str(), dst.c_str()) != 0)
    {
      if (errno == EXDEV)
      {
        if (!File::Copy(src, dst, true))
        {
          SetError(error_out, fmt::format("Failed to copy '{}' to '{}'.", src, dst));
          return false;
        }
        File::Delete(src, File::IfAbsentBehavior::NoConsoleWarning);
      }
      else
      {
        SetError(error_out, fmt::format("Failed to move '{}' to '{}': {}", src, dst,
                                        Common::LastStrerrorString()));
        return false;
      }
    }
#endif

    ++done;
    if (progress)
      progress(done, total, rel);
  }
  return true;
}
}  // namespace UpdaterZip
