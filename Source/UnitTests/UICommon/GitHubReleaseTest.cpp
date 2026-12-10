// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "UICommon/AutoUpdate.h"
#include "UICommon/GitHubRelease.h"

using namespace UICommon;

TEST(GitHubRelease, ParseForkVersionHandlesStandardAndDevForms)
{
  const auto release = ParseForkVersion("2606-fork-14");
  ASSERT_TRUE(release.has_value());
  EXPECT_EQ(release->major, 2606u);
  EXPECT_EQ(release->fork_revision, 14u);
  EXPECT_EQ(release->commits_ahead, 0u);
  EXPECT_FALSE(release->dirty);

  const auto ahead = ParseForkVersion("2606-fork-14-3");
  ASSERT_TRUE(ahead.has_value());
  EXPECT_EQ(ahead->major, 2606u);
  EXPECT_EQ(ahead->fork_revision, 14u);
  EXPECT_EQ(ahead->commits_ahead, 3u);
  EXPECT_FALSE(ahead->dirty);

  const auto dirty = ParseForkVersion("2606-fork-14-5-dirty");
  ASSERT_TRUE(dirty.has_value());
  EXPECT_EQ(dirty->commits_ahead, 5u);
  EXPECT_TRUE(dirty->dirty);

  const auto tag_b = ParseForkVersion("2609b-2187");
  ASSERT_TRUE(tag_b.has_value());
  EXPECT_EQ(tag_b->major, 2609u);
  EXPECT_EQ(tag_b->major_suffix, 'b');
  EXPECT_EQ(tag_b->fork_revision, 2187u);
  EXPECT_EQ(tag_b->commits_ahead, 0u);
  EXPECT_FALSE(tag_b->dirty);

  for (const char* bad : {"", "2606", "2609ab-1", "v1.0.0", "2606-fork-", "2606-fork-abc"})
  {
    SCOPED_TRACE(bad);
    EXPECT_FALSE(ParseForkVersion(bad).has_value());
  }
}

TEST(GitHubRelease, IsForkReleaseNewerComparesMajorAndRevision)
{
  EXPECT_TRUE(IsForkReleaseNewer("2606-fork-14", "2606-fork-15"));
  EXPECT_TRUE(IsForkReleaseNewer("2606-fork-14-3", "2606-fork-15"));
  EXPECT_TRUE(IsForkReleaseNewer("2606-fork-14", "2609-fork-1"));
  EXPECT_TRUE(IsForkReleaseNewer("0-fork-0", "2606-fork-14"));

  EXPECT_FALSE(IsForkReleaseNewer("2606-fork-14", "2606-fork-14"));
  EXPECT_FALSE(IsForkReleaseNewer("2606-fork-14-3", "2606-fork-14"));
  EXPECT_FALSE(IsForkReleaseNewer("2606-fork-15", "2606-fork-14"));
  EXPECT_FALSE(IsForkReleaseNewer("2609-fork-1", "2606-fork-99"));
  EXPECT_FALSE(IsForkReleaseNewer("2606-fork-14", "2606-fork-15-dirty"));
  EXPECT_FALSE(IsForkReleaseNewer("2606-fork-14", "2606-fork-15-1"));
  EXPECT_FALSE(IsForkReleaseNewer("upstream-5.0", "2606-fork-15"));
  EXPECT_TRUE(IsForkReleaseNewer("v2606-2580", "v2606-2585"));
  EXPECT_TRUE(IsForkReleaseNewer("v2606-2585-3", "v2609-1"));
  EXPECT_FALSE(IsForkReleaseNewer("v2606-2585", "v2606-2585"));
  EXPECT_TRUE(IsForkReleaseNewer("2609-2180", "2609b-1"));
  EXPECT_TRUE(IsForkReleaseNewer("2609a-100", "2609b-1"));
  EXPECT_TRUE(IsForkReleaseNewer("2609b-2180", "2609b-2187"));
  EXPECT_FALSE(IsForkReleaseNewer("2609b-2187", "2609b-2187"));
}

TEST(GitHubRelease, ParseAssetDigestAndBodySha256)
{
  const std::string hex = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
  EXPECT_EQ(ParseAssetDigestSha256("sha256:" + hex), hex);
  EXPECT_EQ(ParseAssetDigestSha256("sha256:0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF"),
            hex);
  EXPECT_FALSE(ParseAssetDigestSha256("md5:" + hex).has_value());
  EXPECT_FALSE(ParseAssetDigestSha256("sha256:short").has_value());

  const std::string body =
      "## Packages\n\n"
      "| File | SHA-256 |\n"
      "|---|---|\n"
      "| `dolphin-extra-2606-fork-15-windows-x86_64.zip` | `" +
      hex +
      "` |\n"
      "| `dolphin-extra-2606-fork-15-macos-universal.zip` | "
      "`aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa` |\n";

  EXPECT_EQ(ParseSha256FromReleaseBody(body, "dolphin-extra-2606-fork-15-windows-x86_64.zip"), hex);
  EXPECT_EQ(ParseSha256FromReleaseBody(body, "dolphin-extra-2606-fork-15-macos-universal.zip"),
            "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
  EXPECT_FALSE(ParseSha256FromReleaseBody(body, "missing.zip").has_value());
}

TEST(GitHubRelease, ParseLatestReleaseJsonSelectsPlatformAssetAndDigest)
{
  const std::string sha = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
  const std::string body_sha = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
  const std::string json = R"({
    "tag_name": "v2606-2585",
    "published_at": "2026-11-30T00:00:00Z",
    "html_url": "https://github.com/sharath-5br2r/Dolphin-Extra/releases/tag/v2606-2585",
    "draft": false,
    "prerelease": false,
    "body": "Notes\n| `dolphin-extra-macos-v2606-2585-universal.zip` | `)" +
                           body_sha + R"(` |",
    "assets": [
      {
        "name": "dolphin-extra-windows-v2606-2585-x86_64.zip",
        "size": 52428800,
        "digest": "sha256:)" +
                           sha + R"(",
        "browser_download_url": "https://github.com/sharath-5br2r/Dolphin-Extra/releases/download/v2606-2585/dolphin-extra-windows-v2606-2585-x86_64.zip"
      },
      {
        "name": "dolphin-extra-windows-v2606-2585-x86_64-installer.exe",
        "size": 45000000,
        "digest": "sha256:)" +
                           sha + R"(",
        "browser_download_url": "https://github.com/sharath-5br2r/Dolphin-Extra/releases/download/v2606-2585/dolphin-extra-windows-v2606-2585-x86_64-installer.exe"
      },
      {
        "name": "dolphin-extra-macos-v2606-2585-universal.zip",
        "size": 41943040,
        "browser_download_url": "https://github.com/sharath-5br2r/Dolphin-Extra/releases/download/v2606-2585/dolphin-extra-macos-v2606-2585-universal.zip"
      },
      {
        "name": "dolphin-extra-linux-v2606-2585-x86_64.AppImage",
        "size": 90000000,
        "digest": "sha256:)" +
                           sha + R"(",
        "browser_download_url": "https://github.com/sharath-5br2r/Dolphin-Extra/releases/download/v2606-2585/dolphin-extra-linux-v2606-2585-x86_64.AppImage"
      },
      {
        "name": "dolphin-extra-linux-v2606-2585-x86_64-v3.tar.gz",
        "size": 85000000,
        "digest": "sha256:)" +
                           sha + R"(",
        "browser_download_url": "https://github.com/sharath-5br2r/Dolphin-Extra/releases/download/v2606-2585/dolphin-extra-linux-v2606-2585-x86_64-v3.tar.gz"
      }
    ]
  })";

  GitHubReleaseInfo win;
  std::string err;
  ASSERT_TRUE(ParseGitHubReleaseJson(json, "windows-x86_64.zip", false, &win, &err)) << err;
  EXPECT_EQ(win.tag_name, "v2606-2585");
  EXPECT_EQ(win.download_size, 52428800u);
  EXPECT_EQ(win.expected_sha256, sha);

  GitHubReleaseInfo win_inst;
  ASSERT_TRUE(ParseGitHubReleaseJson(json, "windows-x86_64-installer.exe", false, &win_inst, &err))
      << err;
  EXPECT_EQ(win_inst.asset_name, "dolphin-extra-windows-v2606-2585-x86_64-installer.exe");
  EXPECT_EQ(win_inst.download_size, 45000000u);

  GitHubReleaseInfo mac;
  ASSERT_TRUE(ParseGitHubReleaseJson(json, "macos-universal.zip", false, &mac, &err)) << err;
  EXPECT_EQ(mac.download_size, 41943040u);
  EXPECT_EQ(mac.expected_sha256, body_sha);

  GitHubReleaseInfo linux_appimage;
  ASSERT_TRUE(ParseGitHubReleaseJson(json, "linux-x86_64.AppImage", false, &linux_appimage, &err))
      << err;
  EXPECT_EQ(linux_appimage.asset_name, "dolphin-extra-linux-v2606-2585-x86_64.AppImage");

  GitHubReleaseInfo linux_tarball;
  ASSERT_TRUE(ParseGitHubReleaseJson(json, "linux-x86_64-v3.tar.gz", false, &linux_tarball, &err))
      << err;
  EXPECT_EQ(linux_tarball.asset_name, "dolphin-extra-linux-v2606-2585-x86_64-v3.tar.gz");

  // Missing asset fails cleanly.
  EXPECT_FALSE(ParseGitHubReleaseJson(json, "linux-x64.zip", false, &mac, &err));
}

TEST(GitHubRelease, RejectsDraftsNonGitHubUrlsAndMalformedJson)
{
  std::string err;
  GitHubReleaseInfo out;
  EXPECT_FALSE(ParseGitHubReleaseJson("not json", "windows-x86_64.zip", false, &out, &err));
  EXPECT_FALSE(ParseGitHubReleaseJson(
      R"({"tag_name":"v2606-2585","draft":true,"assets":[{"name":"dolphin-extra-windows-v2606-2585-x86_64.zip","size":10,"browser_download_url":"https://github.com/a/b.zip"}]})",
      "windows-x86_64.zip", false, &out, &err));

  const char* non_gh =
      R"({"tag_name":"v2606-2585","draft":false,"prerelease":false,"assets":[{"name":"dolphin-extra-windows-v2606-2585-x86_64.zip","size":10,"browser_download_url":"http://127.0.0.1:8080/a.zip"}]})";
  EXPECT_FALSE(ParseGitHubReleaseJson(non_gh, "windows-x86_64.zip", /*allow_non_github_urls=*/false,
                                      &out, &err));
  EXPECT_TRUE(ParseGitHubReleaseJson(non_gh, "windows-x86_64.zip", /*allow_non_github_urls=*/true,
                                     &out, &err));
}

TEST(GitHubRelease, ComputeSha256HexMatchesKnownVector)
{
  const std::string input = "abc";
  const std::span<const u8> bytes(reinterpret_cast<const u8*>(input.data()), input.size());
  EXPECT_EQ(ComputeSha256Hex(bytes),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

TEST(GitHubRelease, NormalizeUpdateTrackMigratesLegacyTracks)
{
  EXPECT_EQ(AutoUpdateChecker::NormalizeUpdateTrack(""), "");
  EXPECT_EQ(AutoUpdateChecker::NormalizeUpdateTrack("beta"), "releases");
  EXPECT_EQ(AutoUpdateChecker::NormalizeUpdateTrack("dev"), "releases");
  EXPECT_EQ(AutoUpdateChecker::NormalizeUpdateTrack("releases"), "releases");
  EXPECT_EQ(AutoUpdateChecker::NormalizeUpdateTrack("releases-v3"), "releases-v3");
  EXPECT_EQ(AutoUpdateChecker::NormalizeUpdateTrack("v3"), "releases-v3");
}
