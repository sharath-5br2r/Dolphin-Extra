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
#include "Common/ScopeGuard.h"
#include "VideoCommon/PostProcessing/PresetArchive.h"

using namespace VideoCommon;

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

TEST(ShaderPackArchive, TransformEntryNameHonorsStripAndNormalization)
{
  std::string out;
  std::string err;

  EXPECT_EQ(TransformArchiveEntryName("top/./crt//a.slangp", 1, "", &out, &err),
            ArchiveEntryDisposition::Extract);
  EXPECT_EQ(out, "crt/a.slangp");

  EXPECT_EQ(TransformArchiveEntryName("a/b/c/d/crt/satpixie.slangp", 4, "", &out, &err),
            ArchiveEntryDisposition::Extract);
  EXPECT_EQ(out, "crt/satpixie.slangp");

  EXPECT_EQ(TransformArchiveEntryName("top/sub/crt/x.slangp", 0, "top/sub/", &out, &err),
            ArchiveEntryDisposition::Extract);
  EXPECT_EQ(out, "crt/x.slangp");
}

TEST(ShaderPackArchive, TransformEntryNameSkipsMetadataAndDirectories)
{
  std::string out;
  for (const char* skipped : {"", "top/", "top/file.slangp", "top/__MACOSX/a.slangp",
                              "__MACOSX/top/a.slangp", "top/crt/.DS_Store", "top/crt/._a.slangp"})
  {
    SCOPED_TRACE(skipped);
    const u32 strip = (std::string_view(skipped) == "top/file.slangp") ? 2u : 1u;
    EXPECT_EQ(TransformArchiveEntryName(skipped, strip, "", &out), ArchiveEntryDisposition::Skip);
  }
}

TEST(ShaderPackArchive, TransformEntryNameRejectsUnsafePaths)
{
  std::string out;
  std::string err;
  for (const char* unsafe : {"../evil.slang", "top/../../evil.slang", "/etc/passwd",
                             "top\\sub\\file.slang", "C:evil.slang", "C:/evil.slang"})
  {
    SCOPED_TRACE(unsafe);
    err.clear();
    EXPECT_EQ(TransformArchiveEntryName(unsafe, 0, "", &out, &err),
              ArchiveEntryDisposition::Reject);
    EXPECT_FALSE(err.empty());
  }
}

TEST(ShaderPackArchive, ExtractRecordsWrittenFilesAndStripsComponents)
{
  const std::string dir = File::CreateTempDir();
  ASSERT_FALSE(dir.empty());
  Common::ScopeGuard guard{[&] { File::DeleteDirRecursively(dir); }};

  const std::string zip = dir + "/pack.zip";
  WriteZip(zip, {
                    {"slang-shaders-abc/crt/royale.slangp", "shaders = 0\n"},
                    {"slang-shaders-abc/crt/shaders/s.slang", "// code\n"},
                    {"slang-shaders-abc/__MACOSX/crt/._royale.slangp", "junk"},
                    {"slang-shaders-abc/crt/.DS_Store", "junk"},
                });

  const std::string dest = dir + "/out";
  std::vector<std::string> written;
  u32 presets = 0;
  std::string err;
  ASSERT_TRUE(ExtractShaderPackZip(zip, dest, /*strip_components=*/1, "", nullptr, &written,
                                   &presets, &err))
      << err;

  EXPECT_EQ(presets, 1u);
  EXPECT_EQ(written, (std::vector<std::string>{"crt/royale.slangp", "crt/shaders/s.slang"}));
  EXPECT_TRUE(File::Exists(dest + "/crt/royale.slangp"));
  EXPECT_TRUE(File::Exists(dest + "/crt/shaders/s.slang"));
  EXPECT_FALSE(File::Exists(dest + "/crt/.DS_Store"));
}

TEST(ShaderPackArchive, ExtractAbortsOnSizeCapsAndKeepsAlreadyWrittenFiles)
{
  const std::string dir = File::CreateTempDir();
  ASSERT_FALSE(dir.empty());
  Common::ScopeGuard guard{[&] { File::DeleteDirRecursively(dir); }};

  const std::string zip = dir + "/pack.zip";
  WriteZip(zip, {
                    {"ok.slangp", "12345"},
                    {"too-big.slang", "12345678901234567890"},
                });

  // Entry cap exceeded.
  {
    const std::string dest = dir + "/out-entry";
    std::vector<std::string> written;
    u32 presets = 0;
    std::string err;
    EXPECT_FALSE(ExtractShaderPackZipWithLimits(zip, dest, 0, "", nullptr, &written, &presets,
                                                &err, /*max_entry_size=*/10,
                                                /*max_total_size=*/100));
    EXPECT_NE(err.find("too large"), std::string::npos);
    EXPECT_EQ(written, (std::vector<std::string>{"ok.slangp"}));
    EXPECT_TRUE(File::Exists(dest + "/ok.slangp"));
    EXPECT_FALSE(File::Exists(dest + "/too-big.slang"));
  }

  // Running total cap exceeded.
  {
    const std::string dest = dir + "/out-total";
    std::vector<std::string> written;
    u32 presets = 0;
    std::string err;
    EXPECT_FALSE(ExtractShaderPackZipWithLimits(zip, dest, 0, "", nullptr, &written, &presets,
                                                &err, /*max_entry_size=*/50,
                                                /*max_total_size=*/15));
    EXPECT_NE(err.find("too large"), std::string::npos);
    EXPECT_EQ(written, (std::vector<std::string>{"ok.slangp"}));
  }
}

TEST(ShaderPackArchive, ExtractAbortsOnCancellation)
{
  const std::string dir = File::CreateTempDir();
  ASSERT_FALSE(dir.empty());
  Common::ScopeGuard guard{[&] { File::DeleteDirRecursively(dir); }};

  const std::string zip = dir + "/pack.zip";
  WriteZip(zip, {
                    {"first.slangp", "shaders = 0\n"},
                    {"second.slangp", "shaders = 0\n"},
                });

  const std::string dest = dir + "/out";
  std::vector<std::string> written;
  u32 presets = 0;
  std::string err;
  const bool ok = ExtractShaderPackZip(
      zip, dest, 0, "", [](u32 done, u32) { return done < 1; }, &written, &presets, &err);
  EXPECT_FALSE(ok);
  EXPECT_EQ(err, "Cancelled.");
  EXPECT_EQ(written, (std::vector<std::string>{"first.slangp"}));
}
