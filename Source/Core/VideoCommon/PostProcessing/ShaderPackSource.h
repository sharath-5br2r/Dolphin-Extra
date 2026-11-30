// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Common/CommonTypes.h"

namespace VideoCommon
{
enum class ShaderPackVersionSource
{
  BranchHead,     // version = 12-char commit SHA, archive = github.com/<repo>/archive/<sha>.zip
  LatestRelease,  // version = tag_name of releases/latest, archive = matching .zip asset
};

struct ShaderPackSource
{
  std::string id;
  std::string display_name;
  std::string description;
  std::string license;
  std::string github_repo;  // "owner/name"
  ShaderPackVersionSource version_source = ShaderPackVersionSource::LatestRelease;
  std::string branch;  // BranchHead only
  std::string extract_subpath;
  std::string install_subdir;
  std::vector<std::string> depends_on;
  std::string install_marker;  // legacy path under shaders_root that exists iff installed; "" = skip
  // If set, LatestRelease matches the exact asset name obtained by substituting {tag} with tag_name.
  std::string release_asset_name_template;
  std::string asset_prefix;   // LatestRelease only; asset name must start with this when non-empty
  std::string asset_exclude;  // LatestRelease only; assets containing this substring are skipped
  u32 strip_components = 0;   // leading path components stripped from every archive entry
};

struct ResolvedShaderPackVersion
{
  std::string version;
  std::string download_url;
};

const std::vector<ShaderPackSource>& GetShaderPackSources();
const ShaderPackSource* FindShaderPackSource(std::string_view id);

// GitHub API URL used to resolve the pack's latest version.
std::string GetShaderPackVersionUrl(const ShaderPackSource& source);

// Parses a GitHub commits/<ref> JSON response into a full commit hash.
bool ParseShaderPackCommitJson(std::string_view json, std::string* sha_out,
                               std::string* error_out = nullptr);

// Parses a GitHub releases/latest JSON response and selects the matching .zip asset.
bool ParseShaderPackReleaseJson(const ShaderPackSource& source, std::string_view release_json,
                                ResolvedShaderPackVersion* out, std::string* error_out = nullptr);

// Convenience wrapper returning just the resolved release asset download URL.
std::optional<std::string> FindShaderPackReleaseAssetUrl(const ShaderPackSource& source,
                                                         std::string_view release_json);

std::vector<std::string> MissingDependencies(const ShaderPackSource& source,
                                             const std::string& shaders_root);
}  // namespace VideoCommon
