// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "VideoCommon/PostProcessing/ShaderPackSource.h"

#include <algorithm>
#include <cctype>

#include <fmt/format.h>
#include <picojson.h>

#include "Common/FileUtil.h"
#include "Common/StringUtil.h"

namespace VideoCommon
{
namespace
{
void SetError(std::string* error_out, std::string message)
{
  if (error_out != nullptr)
    *error_out = std::move(message);
}

bool IsValidGitHubDownloadUrl(std::string_view url)
{
  return url.starts_with("https://github.com/");
}

bool IsHexString(std::string_view value)
{
  return !value.empty() && std::ranges::all_of(value, [](unsigned char c) {
           return std::isxdigit(c) != 0;
         });
}
}  // namespace

const std::vector<ShaderPackSource>& GetShaderPackSources()
{
  static const std::vector<ShaderPackSource> sources = {
      ShaderPackSource{
          .id = "libretro",
          .display_name = "libretro slang shaders",
          .description = "The RetroArch slang shader collection (CRT, NTSC, scalers, and more). "
                         "Required by RetroCrisis presets.",
          .license = "Mixed per-shader licences, see each file",
          .github_repo = "libretro/slang-shaders",
          .version_source = ShaderPackVersionSource::BranchHead,
          .branch = "master",
          .extract_subpath = "",
          .install_subdir = "shaders_slang",
          .depends_on = {},
          .install_marker = "shaders_slang/crt/shaders/guest/advanced/stock.slang",
          .strip_components = 1,
      },
      ShaderPackSource{
          .id = "retrocrisis",
          .display_name = "RetroCrisis GDV-NTSC",
          .description = "CRT presets based on Guest Advanced NTSC, organised by display "
                         "resolution.",
          .license = "GPL-3.0",
          .github_repo = "RetroCrisis/Retro-Crisis-GDV-NTSC",
          .version_source = ShaderPackVersionSource::LatestRelease,
          .extract_subpath = "",
          .install_subdir = "RetroCrisis",
          .depends_on = {"libretro"},
          .install_marker = "RetroCrisis/retro crisis",
      },
      ShaderPackSource{
          .id = "satpixie",
          .display_name = "CRT-SatPixie",
          .description = "A lightweight CRT shader with ghosting and chroma options.",
          .license = "See repository licence",
          .github_repo = "Conkwer/satpixie-crt-shader",
          .version_source = ShaderPackVersionSource::LatestRelease,
          .extract_subpath = "satpixie-crt-shader/RetroArch/shaders/shaders_slang/",
          .install_subdir = "shaders_slang",
          .depends_on = {},
          .install_marker = "shaders_slang/crt/satpixie-crt.slangp",
          .asset_exclude = "variants",
      },
      ShaderPackSource{
          .id = "lola-retro",
          .display_name = "Lola Retro",
          .description = "An analog CRT simulation with curved, flat, lite, and HDR presets.",
          .license = "MIT",
          .github_repo = "zoran123456/lola-retro",
          .version_source = ShaderPackVersionSource::LatestRelease,
          .extract_subpath = "",
          .install_subdir = "shaders_slang",
          .depends_on = {},
          .install_marker = "shaders_slang/lola-retro/systems/curved/gamecube.slangp",
          .release_asset_name_template = "lola-retro-{tag}.zip",
      },
  };
  return sources;
}

const ShaderPackSource* FindShaderPackSource(std::string_view id)
{
  for (const ShaderPackSource& source : GetShaderPackSources())
  {
    if (source.id == id)
      return &source;
  }
  return nullptr;
}

std::string GetShaderPackVersionUrl(const ShaderPackSource& source)
{
  if (source.version_source == ShaderPackVersionSource::BranchHead)
  {
    return fmt::format("https://api.github.com/repos/{}/commits/{}", source.github_repo,
                       source.branch);
  }
  return fmt::format("https://api.github.com/repos/{}/releases/latest", source.github_repo);
}

bool ParseShaderPackCommitJson(std::string_view json, std::string* sha_out, std::string* error_out)
{
  picojson::value root;
  auto begin = json.begin();
  if (!picojson::parse(root, begin, json.end()).empty() || !root.is<picojson::object>())
  {
    SetError(error_out, "Commit response is not valid JSON.");
    return false;
  }

  const auto& sha = root.get("sha");
  if (!sha.is<std::string>() || !IsHexString(sha.get<std::string>()))
  {
    SetError(error_out, "Commit response has no valid sha field.");
    return false;
  }

  if (sha_out != nullptr)
    *sha_out = sha.get<std::string>();
  return true;
}

bool ParseShaderPackReleaseJson(const ShaderPackSource& source, std::string_view release_json,
                                ResolvedShaderPackVersion* out, std::string* error_out)
{
  picojson::value release;
  auto begin = release_json.begin();
  if (!picojson::parse(release, begin, release_json.end()).empty() ||
      !release.is<picojson::object>())
  {
    SetError(error_out, "Release response is not valid JSON.");
    return false;
  }

  const auto& tag = release.get("tag_name");
  const auto& assets = release.get("assets");
  if (!tag.is<std::string>() || tag.get<std::string>().empty() || !assets.is<picojson::array>())
  {
    SetError(error_out, "Release response is missing tag_name or assets.");
    return false;
  }

  const std::string& tag_str = tag.get<std::string>();

  if (!source.release_asset_name_template.empty())
  {
    const std::string expected_name =
        ReplaceAll(source.release_asset_name_template, "{tag}", tag_str);
    std::optional<std::string> url;
    for (const auto& asset : assets.get<picojson::array>())
    {
      if (!asset.is<picojson::object>())
        continue;
      const auto& name = asset.get("name");
      if (!name.is<std::string>() || name.get<std::string>() != expected_name)
        continue;
      const auto& download_url = asset.get("browser_download_url");
      if (url || !download_url.is<std::string>() ||
          !IsValidGitHubDownloadUrl(download_url.get<std::string>()))
      {
        SetError(error_out,
                 fmt::format("Release {} has an ambiguous or invalid asset URL.", tag_str));
        return false;
      }
      url = download_url.get<std::string>();
    }
    if (!url)
    {
      SetError(error_out,
               fmt::format("Release {} has no matching asset '{}'.", tag_str, expected_name));
      return false;
    }
    if (out != nullptr)
    {
      out->version = tag_str;
      out->download_url = std::move(*url);
    }
    return true;
  }

  for (const auto& asset : assets.get<picojson::array>())
  {
    if (!asset.is<picojson::object>())
      continue;
    const auto& name = asset.get("name");
    const auto& download_url = asset.get("browser_download_url");
    if (!name.is<std::string>() || !download_url.is<std::string>())
      continue;

    const std::string_view name_sv = name.get<std::string>();
    if (!name_sv.ends_with(".zip"))
      continue;
    if (!source.asset_prefix.empty() && !name_sv.starts_with(source.asset_prefix))
      continue;
    if (!source.asset_exclude.empty() && name_sv.find(source.asset_exclude) != std::string_view::npos)
      continue;
    if (!IsValidGitHubDownloadUrl(download_url.get<std::string>()))
      continue;

    if (out != nullptr)
    {
      out->version = tag_str;
      out->download_url = download_url.get<std::string>();
    }
    return true;
  }

  SetError(error_out, fmt::format("Release {} has no matching .zip asset.", tag_str));
  return false;
}

std::optional<std::string> FindShaderPackReleaseAssetUrl(const ShaderPackSource& source,
                                                         std::string_view release_json)
{
  ResolvedShaderPackVersion resolved;
  if (!ParseShaderPackReleaseJson(source, release_json, &resolved))
    return std::nullopt;
  return resolved.download_url;
}

std::vector<std::string> MissingDependencies(const ShaderPackSource& source,
                                             const std::string& shaders_root)
{
  std::vector<std::string> missing;
  for (const std::string& dep_id : source.depends_on)
  {
    const ShaderPackSource* dep = FindShaderPackSource(dep_id);
    if (dep == nullptr)
      continue;
    if (dep->install_marker.empty() || !File::Exists(shaders_root + "/" + dep->install_marker))
      missing.push_back(dep_id);
  }
  return missing;
}
}  // namespace VideoCommon
