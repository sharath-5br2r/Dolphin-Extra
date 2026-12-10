// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <mz.h>
#include <mz_strm.h>
#include <mz_zip.h>
#include <mz_zip_rw.h>

#include "Common/FileUtil.h"
#include "Common/IOFile.h"
#include "Common/ScopeGuard.h"
#include "UpdaterCommon/UpdaterZip.h"

namespace
{
void WriteZip(const std::string& zip_path,
              const std::vector<std::pair<std::string, std::string>>& entries)
{
  void* writer = mz_zip_writer_create();
  ASSERT_EQ(mz_zip_writer_open_file(writer, zip_path.c_str(), 0, 0), MZ_OK);
  for (const auto& [name, data] : entries)
  {
    mz_zip_file file_info = {};
    file_info.filename = name.c_str();
    file_info.flag = MZ_ZIP_FLAG_UTF8;
    ASSERT_EQ(mz_zip_writer_add_buffer(writer, const_cast<char*>(data.data()),
                                       static_cast<int32_t>(data.size()), &file_info),
              MZ_OK);
  }
  mz_zip_writer_close(writer);
  mz_zip_writer_delete(&writer);
}
}  // namespace

TEST(UpdaterZip, DetectsSingleCommonTopDirectory)
{
  const std::vector<std::string> wrapped = {
      "dolphin-2606-fork-15-windows-x64/",
      "dolphin-2606-fork-15-windows-x64/Dolphin.exe",
      "dolphin-2606-fork-15-windows-x64/Sys/GC/font.bin",
  };
  EXPECT_EQ(UpdaterZip::DetectCommonTopDirectory(wrapped), "dolphin-2606-fork-15-windows-x64/");

  const std::vector<std::string> flat = {
      "Dolphin.exe",
      "Sys/GC/font.bin",
  };
  EXPECT_EQ(UpdaterZip::DetectCommonTopDirectory(flat), "");
}

TEST(UpdaterZip, RejectsTraversalAndAbsolutePaths)
{
  std::string out;
  std::string err;
  for (const char* bad : {"../evil.exe", "pkg/../../evil.exe", "/abs/path.dll", "C:/evil.dll"})
  {
    SCOPED_TRACE(bad);
    EXPECT_EQ(UpdaterZip::NormalizeEntryName(bad, "", &out, &err), UpdaterZip::EntryAction::Reject);
  }
}

TEST(UpdaterZip, StageAndCommitReplacesAppFilesWhilePreservingUserData)
{
  const std::string dir = File::CreateTempDir();
  ASSERT_FALSE(dir.empty());
  Common::ScopeGuard guard{[&] { File::DeleteDirRecursively(dir); }};

  const std::string install_dir = dir + "/install";
  ASSERT_TRUE(File::CreateFullPath(install_dir + "/User/Config/Dolphin.ini"));
  ASSERT_TRUE(File::IOFile(install_dir + "/portable.txt", "wb").WriteBytes("portable", 8));
  ASSERT_TRUE(File::IOFile(install_dir + "/User/Config/Dolphin.ini", "wb").WriteBytes("keep", 4));
  ASSERT_TRUE(File::IOFile(install_dir + "/Dolphin.exe", "wb").WriteBytes("old-exe", 7));

  const std::string zip = dir + "/update.zip";
  WriteZip(zip, {
                    {"dolphin-2606-fork-15-windows-x64/Dolphin.exe", "new-exe"},
                    {"dolphin-2606-fork-15-windows-x64/Sys/Resources/new.txt", "resource"},
                });

  const std::string staging = dir + "/staging";
  std::vector<std::string> staged_files;
  std::string err;
  ASSERT_TRUE(UpdaterZip::StageZipUpdate(zip, staging, &staged_files, nullptr, &err)) << err;
  EXPECT_EQ(staged_files, (std::vector<std::string>{"Dolphin.exe", "Sys/Resources/new.txt"}));

  ASSERT_TRUE(UpdaterZip::CommitStagedUpdate(staging, install_dir, staged_files, nullptr, &err))
      << err;

  std::string exe_contents;
  ASSERT_TRUE(File::ReadFileToString(install_dir + "/Dolphin.exe", exe_contents));
  EXPECT_EQ(exe_contents, "new-exe");
  EXPECT_TRUE(File::Exists(install_dir + "/Sys/Resources/new.txt"));
  // Portable files untouched.
  EXPECT_TRUE(File::Exists(install_dir + "/portable.txt"));
  std::string ini_contents;
  ASSERT_TRUE(File::ReadFileToString(install_dir + "/User/Config/Dolphin.ini", ini_contents));
  EXPECT_EQ(ini_contents, "keep");
}

TEST(UpdaterZip, RejectsZipWithTraversalBeforeWritingAnything)
{
  const std::string dir = File::CreateTempDir();
  ASSERT_FALSE(dir.empty());
  Common::ScopeGuard guard{[&] { File::DeleteDirRecursively(dir); }};

  const std::string zip = dir + "/evil.zip";
  WriteZip(zip, {
                    {"Dolphin.exe", "ok"},
                    {"../escape.exe", "bad"},
                });

  const std::string staging = dir + "/staging";
  std::vector<std::string> staged_files;
  std::string err;
  EXPECT_FALSE(UpdaterZip::StageZipUpdate(zip, staging, &staged_files, nullptr, &err));
  EXPECT_FALSE(File::Exists(staging + "/Dolphin.exe"));
  EXPECT_FALSE(File::Exists(dir + "/escape.exe"));
}
