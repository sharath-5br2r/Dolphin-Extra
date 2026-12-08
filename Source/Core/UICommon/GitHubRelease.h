// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <compare>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "Common/CommonTypes.h"

namespace UICommon
{
struct ForkVersion
{
  u32 major = 0;
  char major_suffix = 0;
  u32 fork_revision = 0;
  u32 commits_ahead = 0;
  bool dirty = false;

  auto operator<=>(const ForkVersion&) const = default;
};

struct GitHubReleaseInfo
{
  std::string tag_name;
  std::string published_at;
  std::string body_markdown;
  std::string html_url;
  std::string asset_name;
  std::string download_url;
  u64 download_size = 0;
  std::string expected_sha256;  // 64 lowercase hex chars, or empty if not provided
};

// Parses a fork version string such as "2606-fork-14", "2606-fork-14-3", or "2606-fork-14-dirty".
std::optional<ForkVersion> ParseForkVersion(std::string_view desc);

// True if `candidate_tag` is a valid fork release tag whose (major, fork_revision) is strictly
// newer than `current_desc`. Returns false if either cannot be parsed as a fork version or if
// `candidate_tag` has commits_ahead / dirty suffixes.
bool IsForkReleaseNewer(std::string_view current_desc, std::string_view candidate_tag);

// Builds the expected release asset filename for a tag and platform suffix
// (e.g. "windows-x86_64.zip" -> "dolphin-extra-2606-fork-15-windows-x86_64.zip").
std::string ExpectedReleaseAssetName(std::string_view tag, std::string_view platform_suffix);

// Parses a GitHub API asset "digest" string ("sha256:<64-hex>") into lowercase 64-char hex.
std::optional<std::string> ParseAssetDigestSha256(std::string_view digest);

// Extracts the expected SHA-256 hex digest for `asset_name` from a release body's Packages table
// (lines matching "| `<asset_name>` | `<64-hex>` |").
std::optional<std::string> ParseSha256FromReleaseBody(std::string_view body,
                                                      std::string_view asset_name);

// Parses a GitHub GET /repos/<owner>/<repo>/releases/latest response and selects the asset
// matching `dolphin-<tag_name>-<platform_suffix>`.
// When `allow_non_github_urls` is false (production), download URLs must start with
// "https://github.com/".
bool ParseGitHubReleaseJson(std::string_view json, std::string_view platform_suffix,
                            bool allow_non_github_urls, GitHubReleaseInfo* out,
                            std::string* error_out = nullptr);

// Computes the lowercase hex SHA-256 digest of `data`.
std::string ComputeSha256Hex(std::span<const u8> data);
}  // namespace UICommon
