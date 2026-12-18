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
#include "VideoCommon/PostProcessing/RetroCrisisInstall.h"
#include "VideoCommon/PostProcessing/ShaderPackDownload.h"
#include "VideoCommon/PostProcessing/ShaderPackSource.h"
#include "VideoCommon/PostProcessing/SlangPreset.h"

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

TEST(ShaderPackDownload, InstallsAllPresetsFromPackZip)
{
  const std::string tmp = File::CreateTempDir();
  ASSERT_FALSE(tmp.empty());
  Common::ScopeGuard guard{[&] { File::DeleteDirRecursively(tmp); }};
  const std::string zip = tmp + "/shaders_slang.zip";
  const std::string dest = tmp + "/Shaders";

  WriteZip(zip, {
                    {"crt/crt-royale.slangp", "shaders = \"1\"\nshader0 = \"../include/a.slang\"\n"},
                    {"crt/crt-geom.slangp", "shaders = \"1\"\nshader0 = \"../include/a.slang\"\n"},
                    {"include/a.slang",
                     "#pragma stage vertex\nvoid main(){}\n#pragma stage fragment\nvoid main(){}\n"},
                    {"README.md", "libretro slang shaders"},
                });

  const auto result = InstallShaderPackFromZip(zip, dest);
  ASSERT_TRUE(result.ok) << result.error;
  EXPECT_EQ(result.preset_count, 2u);
  EXPECT_TRUE(File::Exists(dest + "/crt/crt-royale.slangp"));
  EXPECT_TRUE(File::Exists(dest + "/crt/crt-geom.slangp"));
  EXPECT_TRUE(File::Exists(dest + "/include/a.slang"));
}

TEST(ShaderPackDownload, RejectsCorruptZip)
{
  const std::string tmp = File::CreateTempDir();
  ASSERT_FALSE(tmp.empty());
  Common::ScopeGuard guard{[&] { File::DeleteDirRecursively(tmp); }};
  const std::string zip = tmp + "/bad.zip";
  File::IOFile(zip, "wb").WriteBytes("not a zip", 9);
  const auto result = InstallShaderPackFromZip(zip, tmp + "/Shaders");
  EXPECT_FALSE(result.ok);
  EXPECT_FALSE(result.error.empty());
}

TEST(ShaderPackDownload, InstallSourceAppliesSubpathAndSubdir)
{
  const std::string dir = File::CreateTempDir();
  ASSERT_FALSE(dir.empty());
  Common::ScopeGuard guard{[&] { File::DeleteDirRecursively(dir); }};

  const std::string zip = dir + "/satpixie.zip";
  WriteZip(zip, {
                    {"satpixie-crt-shader/RetroArch/shaders/shaders_slang/crt/satpixie-crt.slangp",
                     "shaders = 0\n"},
                    {"satpixie-crt-shader/Reshade/ignore.fx", "// no\n"},
                });

  const ShaderPackSource source{
      .id = "satpixie",
      .display_name = "CRT-SatPixie",
      .extract_subpath = "satpixie-crt-shader/RetroArch/shaders/shaders_slang/",
      .install_subdir = "shaders_slang",
  };

  const std::string shaders_root = dir + "/Shaders";
  const ShaderPackDownloadResult result = InstallShaderPackSource(source, zip, shaders_root);

  EXPECT_TRUE(result.ok) << result.error;
  EXPECT_EQ(result.preset_count, 1u);
  EXPECT_TRUE(File::Exists(shaders_root + "/shaders_slang/crt/satpixie-crt.slangp"));
  EXPECT_FALSE(File::Exists(shaders_root + "/shaders_slang/Reshade/ignore.fx"));
}

TEST(ShaderPackDownload, LolaRetroPreservesPackLayoutAndRelativeShaderPaths)
{
  const std::string dir = File::CreateTempDir();
  ASSERT_FALSE(dir.empty());
  Common::ScopeGuard guard{[&] { File::DeleteDirRecursively(dir); }};

  const ShaderPackSource* source = FindShaderPackSource("lola-retro");
  ASSERT_NE(source, nullptr);
  EXPECT_TRUE(source->depends_on.empty());

  const std::string zip = dir + "/lola-retro.zip";
  const std::string preset_text = "shaders = 1\nshader0 = ../../shaders/crt.slang\n";
  WriteZip(zip, {{"lola-retro/systems/curved/gamecube.slangp", preset_text},
                 {"lola-retro/lite/systems/flat/gamecube.slangp",
                  "shaders = 1\nshader0 = ../../../shaders/crt-lite.slang\n"},
                 {"lola-retro/hdr/systems/curved/gamecube.slangp", "shaders = 0\n"},
                 {"lola-retro/shaders/crt.slang", "#include \"include/params.inc\"\n"},
                 {"lola-retro/shaders/crt-lite.slang", "#include \"include/params.inc\"\n"},
                 {"lola-retro/shaders/include/params.inc", "// shared parameters\n"},
                 {"lola-retro/LICENSE", "MIT license\n"}});

  const std::string shaders_root = dir + "/Shaders";
  const std::string existing_shader = shaders_root + "/shaders_slang/crt/satpixie-crt.slangp";
  ASSERT_TRUE(File::CreateFullPath(existing_shader));
  ASSERT_TRUE(File::CreateEmptyFile(existing_shader));

  const auto result = InstallShaderPackSource(*source, zip, shaders_root);
  ASSERT_TRUE(result.ok) << result.error;
  EXPECT_EQ(result.preset_count, 3u);
  EXPECT_TRUE(File::Exists(shaders_root + "/" + source->install_marker));
  EXPECT_TRUE(File::Exists(existing_shader));

  const std::string pack_root = shaders_root + "/shaders_slang/lola-retro";
  std::string error;
  const auto preset = ParseSlangPreset(preset_text, pack_root + "/systems/curved", &error);
  ASSERT_TRUE(preset.has_value()) << error;
  ASSERT_EQ(preset->passes.size(), 1u);
  EXPECT_EQ(preset->passes[0].shader_path, NormalizePath(pack_root + "/shaders/crt.slang"));
  EXPECT_TRUE(File::Exists(preset->passes[0].shader_path));
  EXPECT_TRUE(File::Exists(pack_root + "/shaders/include/params.inc"));
  EXPECT_TRUE(File::Exists(pack_root + "/lite/systems/flat/gamecube.slangp"));
  EXPECT_TRUE(File::Exists(pack_root + "/hdr/systems/curved/gamecube.slangp"));
  EXPECT_TRUE(File::Exists(pack_root + "/LICENSE"));
}

TEST(ShaderPackDownload, UnknownIdReturnsError)
{
  const std::string tmp = File::CreateTempDir();
  ASSERT_FALSE(tmp.empty());
  Common::ScopeGuard guard{[&] { File::DeleteDirRecursively(tmp); }};

  const ShaderPackDownloadResult result = DownloadShaderPackById("nope", tmp + "/Shaders", nullptr);
  EXPECT_FALSE(result.ok);
  EXPECT_EQ(result.preset_count, 0u);
  EXPECT_EQ(result.error, "unknown shader pack id");
}

TEST(ShaderPackDownload, FailsWhenSubpathMatchesNothing)
{
  const std::string dir = File::CreateTempDir();
  ASSERT_FALSE(dir.empty());
  Common::ScopeGuard guard{[&] { File::DeleteDirRecursively(dir); }};

  const std::string zip = dir + "/pack.zip";
  WriteZip(zip, {
                    {"other-subtree/preset.slangp", "shaders = 0\n"},
                    {"other-subtree/shader.slang", "#pragma stage vertex\nvoid main(){}\n"},
                });

  const ShaderPackSource source{
      .id = "test-wrong-path",
      .display_name = "Test",
      .extract_subpath = "nonexistent-subtree/",
      .install_subdir = "shaders_slang",
  };

  const std::string shaders_root = dir + "/Shaders";
  const ShaderPackDownloadResult result = InstallShaderPackSource(source, zip, shaders_root);

  EXPECT_FALSE(result.ok);
  EXPECT_EQ(result.preset_count, 0u);
  EXPECT_FALSE(result.error.empty());
}

TEST(ShaderPackDownload, MarkerRoundTripAndValidation)
{
  const std::string dir = File::CreateTempDir();
  ASSERT_FALSE(dir.empty());
  Common::ScopeGuard guard{[&] { File::DeleteDirRecursively(dir); }};
  const std::string shaders = dir + "/Shaders";

  EXPECT_FALSE(ReadShaderPackMarker(shaders, "satpixie").has_value());

  const InstalledShaderPack written{
      .id = "satpixie",
      .version = "20260122",
      .source_url = "https://github.com/Conkwer/satpixie-crt-shader/releases/download/20260122/a.zip",
      .installed_at = "2026-11-30T03:00:00Z",
      .files = {"shaders_slang/crt/satpixie-crt.slangp", "../evil.slang", "/abs/path", "C:/drive",
                "back\\slash"},
  };
  std::string err;
  ASSERT_TRUE(WriteShaderPackMarker(shaders, written, &err)) << err;

  const auto read = ReadShaderPackMarker(shaders, "satpixie");
  ASSERT_TRUE(read.has_value());
  EXPECT_EQ(read->id, "satpixie");
  EXPECT_EQ(read->version, "20260122");
  EXPECT_EQ(read->source_url, written.source_url);
  EXPECT_EQ(read->installed_at, written.installed_at);
  EXPECT_EQ(read->files, (std::vector<std::string>{"shaders_slang/crt/satpixie-crt.slangp"}));

  // Empty version (incomplete marker) and empty file list round-trip cleanly.
  const InstalledShaderPack incomplete{
      .id = "libretro",
      .version = "",
      .source_url = "https://github.com/libretro/slang-shaders/archive/abc.zip",
      .installed_at = "2026-11-30T03:00:00Z",
      .files = {},
  };
  ASSERT_TRUE(WriteShaderPackMarker(shaders, incomplete, &err)) << err;
  const auto read_incomplete = ReadShaderPackMarker(shaders, "libretro");
  ASSERT_TRUE(read_incomplete.has_value());
  EXPECT_TRUE(read_incomplete->version.empty());
  EXPECT_TRUE(read_incomplete->files.empty());

  // Malformed or missing required fields yield nullopt.
  const std::string bad_path = GetShaderPackMarkerPath(shaders, "broken");
  File::IOFile(bad_path, "wb").WriteBytes("{bad json", 9);
  EXPECT_FALSE(ReadShaderPackMarker(shaders, "broken").has_value());

  File::IOFile(bad_path, "wb").WriteBytes(R"({"id":"broken","files":[]})", 26);
  EXPECT_FALSE(ReadShaderPackMarker(shaders, "broken").has_value());

  EXPECT_TRUE(RemoveShaderPackMarker(shaders, "satpixie"));
  EXPECT_FALSE(ReadShaderPackMarker(shaders, "satpixie").has_value());
}

TEST(ShaderPackDownload, ExpandDependenciesOrdersMissingOrIncompleteDeps)
{
  const std::string dir = File::CreateTempDir();
  ASSERT_FALSE(dir.empty());
  Common::ScopeGuard guard{[&] { File::DeleteDirRecursively(dir); }};
  const std::string shaders = dir + "/Shaders";

  // Without libretro marker, retrocrisis pulls in libretro first; duplicates & unknown dropped.
  const std::vector<std::string> req = {"retrocrisis", "unknown-id", "retrocrisis"};
  EXPECT_EQ(ExpandShaderPackDependencies(shaders, req),
            (std::vector<std::string>{"libretro", "retrocrisis"}));

  // An incomplete libretro marker (empty version) still requires libretro.
  ASSERT_TRUE(WriteShaderPackMarker(shaders, {.id = "libretro", .version = "", .files = {}}));
  EXPECT_EQ(ExpandShaderPackDependencies(shaders, req),
            (std::vector<std::string>{"libretro", "retrocrisis"}));

  // A complete libretro marker satisfies the dependency even if files are absent on disk.
  ASSERT_TRUE(WriteShaderPackMarker(shaders, {.id = "libretro", .version = "abcdef123456", .files = {}}));
  EXPECT_EQ(ExpandShaderPackDependencies(shaders, req), (std::vector<std::string>{"retrocrisis"}));
}

TEST(ShaderPackDownload, LocalInstallUpdateUninstallAndLegacyProfileCleanup)
{
  const std::string dir = File::CreateTempDir();
  ASSERT_FALSE(dir.empty());
  Common::ScopeGuard guard{[&] { File::DeleteDirRecursively(dir); }};
  const std::string shaders = dir + "/Shaders";

  // Unrelated user shader must survive install, update, and uninstall.
  const std::string unrelated = shaders + "/shaders_slang/crt/user-custom.slangp";
  ASSERT_TRUE(File::CreateFullPath(unrelated));
  ASSERT_TRUE(File::CreateEmptyFile(unrelated));

  const ShaderPackSource* satpixie = FindShaderPackSource("satpixie");
  ASSERT_NE(satpixie, nullptr);

  // Legacy install detection before any JSON marker exists.
  const std::string legacy_file = shaders + "/" + satpixie->install_marker;
  ASSERT_TRUE(File::CreateFullPath(legacy_file));
  ASSERT_TRUE(File::CreateEmptyFile(legacy_file));
  EXPECT_TRUE(HasLegacyShaderPackInstall(*satpixie, shaders));

  // v1 install.
  const std::string zip_v1 = dir + "/satpixie-v1.zip";
  WriteZip(zip_v1, {
                       {"satpixie-crt-shader/RetroArch/shaders/shaders_slang/crt/satpixie-crt.slangp",
                        "shaders = 0\n"},
                       {"satpixie-crt-shader/RetroArch/shaders/shaders_slang/crt/old-only.slang",
                        "// v1\n"},
                   });
  const auto res1 =
      InstallShaderPackFromLocalZip(*satpixie, zip_v1, shaders, "v1", "https://github.com/v1.zip");
  ASSERT_TRUE(res1.success) << res1.message;
  EXPECT_EQ(res1.preset_count, 1u);
  EXPECT_FALSE(HasLegacyShaderPackInstall(*satpixie, shaders));
  EXPECT_TRUE(File::Exists(shaders + "/shaders_slang/crt/old-only.slang"));

  // Corrupt update leaves v1 untouched.
  const std::string bad_zip = dir + "/corrupt.zip";
  File::IOFile(bad_zip, "wb").WriteBytes("nope", 4);
  const auto res_bad =
      InstallShaderPackFromLocalZip(*satpixie, bad_zip, shaders, "v2", "https://github.com/v2.zip");
  EXPECT_FALSE(res_bad.success);
  EXPECT_TRUE(File::Exists(shaders + "/shaders_slang/crt/old-only.slang"));

  // v2 update deletes v1-only files, writes v2 files, keeps unrelated file.
  const std::string zip_v2 = dir + "/satpixie-v2.zip";
  WriteZip(zip_v2, {
                       {"satpixie-crt-shader/RetroArch/shaders/shaders_slang/crt/satpixie-crt.slangp",
                        "shaders = 0\n"},
                       {"satpixie-crt-shader/RetroArch/shaders/shaders_slang/crt/new-only.slang",
                        "// v2\n"},
                   });
  const auto res2 =
      InstallShaderPackFromLocalZip(*satpixie, zip_v2, shaders, "v2", "https://github.com/v2.zip");
  ASSERT_TRUE(res2.success) << res2.message;
  EXPECT_FALSE(File::Exists(shaders + "/shaders_slang/crt/old-only.slang"));
  EXPECT_TRUE(File::Exists(shaders + "/shaders_slang/crt/new-only.slang"));
  EXPECT_TRUE(File::Exists(unrelated));

  // Uninstall removes tracked files & marker while keeping unrelated user file.
  std::string err;
  ASSERT_TRUE(UninstallShaderPack(shaders, "satpixie", &err)) << err;
  EXPECT_FALSE(File::Exists(shaders + "/shaders_slang/crt/satpixie-crt.slangp"));
  EXPECT_FALSE(File::Exists(shaders + "/shaders_slang/crt/new-only.slang"));
  EXPECT_FALSE(ReadShaderPackMarker(shaders, "satpixie").has_value());
  EXPECT_TRUE(File::Exists(unrelated));

  // Uninstalling again fails cleanly.
  EXPECT_FALSE(UninstallShaderPack(shaders, "satpixie", &err));

  // RetroCrisis full install installs all profiles and clears any legacy profile manifest.
  const ShaderPackSource* rc = FindShaderPackSource("retrocrisis");
  ASSERT_NE(rc, nullptr);
  const std::string rc_legacy_manifest = shaders + "/RetroCrisis/.dolphin-retrocrisis-profile";
  ASSERT_TRUE(File::CreateFullPath(rc_legacy_manifest));
  ASSERT_TRUE(File::IOFile(rc_legacy_manifest, "wb").WriteBytes("1080p Flat", 10));
  EXPECT_EQ(ReadRetroCrisisProfile(shaders + "/RetroCrisis"), "1080p Flat");

  const std::string zip_rc = dir + "/rc.zip";
  WriteZip(zip_rc, {
                       {"retro crisis/1080p Flat/a.slangp", "shaders = 0\n"},
                       {"retro crisis/4K Flat/b.slangp", "shaders = 0\n"},
                   });
  const auto res_rc =
      InstallShaderPackFromLocalZip(*rc, zip_rc, shaders, "20260820", "https://github.com/rc.zip");
  ASSERT_TRUE(res_rc.success) << res_rc.message;
  EXPECT_EQ(res_rc.preset_count, 2u);
  EXPECT_TRUE(File::Exists(shaders + "/RetroCrisis/retro crisis/1080p Flat/a.slangp"));
  EXPECT_TRUE(File::Exists(shaders + "/RetroCrisis/retro crisis/4K Flat/b.slangp"));
  EXPECT_TRUE(ReadRetroCrisisProfile(shaders + "/RetroCrisis").empty());

  // Uninstalling RetroCrisis prunes the now-empty RetroCrisis directory tree completely.
  ASSERT_TRUE(UninstallShaderPack(shaders, "retrocrisis", &err)) << err;
  EXPECT_FALSE(File::Exists(shaders + "/RetroCrisis"));
}

TEST(ShaderPackDownload, CancelledOrZeroFileUpdateInvalidatesPreviousMarker)
{
  const std::string dir = File::CreateTempDir();
  ASSERT_FALSE(dir.empty());
  Common::ScopeGuard cleanup([&] { File::DeleteDirRecursively(dir); });
  const std::string shaders = dir + "/Shaders";

  const ShaderPackSource* libretro = FindShaderPackSource("libretro");
  ASSERT_NE(libretro, nullptr);

  // Install libretro v1 cleanly so it satisfies RetroCrisis's dependency.
  const std::string zip_v1 = dir + "/libretro-v1.zip";
  WriteZip(zip_v1, {
                       {"slang-shaders-master/crt/crt-geom.slangp", "shaders = 0\n"},
                       {"slang-shaders-master/crt/shaders/crt-geom.slang", "// v1\n"},
                   });
  const auto res1 = InstallShaderPackFromLocalZip(*libretro, zip_v1, shaders, "sha-v1",
                                                  "https://github.com/libretro-v1.zip");
  ASSERT_TRUE(res1.success) << res1.message;
  ASSERT_TRUE(ReadShaderPackMarker(shaders, "libretro").has_value());
  const std::vector<std::string> rc_only{"retrocrisis"};
  EXPECT_EQ(ExpandShaderPackDependencies(shaders, rc_only),
            std::vector<std::string>({"retrocrisis"}));

  // Cancel on the very first extraction progress callback (after old files are deleted,
  // before any new file is written).
  const std::string zip_v2 = dir + "/libretro-v2.zip";
  WriteZip(zip_v2, {
                       {"slang-shaders-master/crt/crt-geom.slangp", "shaders = 0\n"},
                   });
  ShaderPackCallbacks cancel_cb;
  cancel_cb.on_progress = [](int, int) {};
  cancel_cb.is_cancelled = [] { return true; };

  const auto res_cancel = InstallShaderPackFromLocalZip(
      *libretro, zip_v2, shaders, "sha-v2", "https://github.com/libretro-v2.zip", &cancel_cb);
  EXPECT_FALSE(res_cancel.success);
  EXPECT_TRUE(res_cancel.cancelled);
  EXPECT_FALSE(File::Exists(shaders + "/crt/crt-geom.slangp"));
  EXPECT_FALSE(ReadShaderPackMarker(shaders, "libretro").has_value());
  EXPECT_EQ(ExpandShaderPackDependencies(shaders, rc_only),
            (std::vector<std::string>{"libretro", "retrocrisis"}));

  // Re-install v1, then fail an update with a valid zip whose entries don't match the subpath
  // (zero files written). The old marker must also be invalidated.
  const ShaderPackSource* satpixie = FindShaderPackSource("satpixie");
  ASSERT_NE(satpixie, nullptr);
  const std::string sp_v1 = dir + "/satpixie-v1.zip";
  WriteZip(sp_v1, {
                      {"satpixie-crt-shader/RetroArch/shaders/shaders_slang/crt/a.slangp",
                       "shaders = 0\n"},
                  });
  const auto sp_res1 =
      InstallShaderPackFromLocalZip(*satpixie, sp_v1, shaders, "v1", "https://github.com/sp-v1.zip");
  ASSERT_TRUE(sp_res1.success) << sp_res1.message;
  ASSERT_TRUE(ReadShaderPackMarker(shaders, "satpixie").has_value());

  const std::string sp_empty_match = dir + "/satpixie-nomatch.zip";
  WriteZip(sp_empty_match, {{"satpixie-crt-shader/README.md", "no shaders here\n"}});
  const auto res_nomatch = InstallShaderPackFromLocalZip(
      *satpixie, sp_empty_match, shaders, "v2", "https://github.com/sp-v2.zip");
  EXPECT_FALSE(res_nomatch.success);
  EXPECT_FALSE(File::Exists(shaders + "/shaders_slang/crt/a.slangp"));
  EXPECT_FALSE(ReadShaderPackMarker(shaders, "satpixie").has_value());
}
