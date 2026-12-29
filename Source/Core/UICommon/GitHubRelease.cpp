// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "UICommon/GitHubRelease.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>

#include <fmt/format.h>
#include <mbedtls/sha256.h>
#include <picojson.h>

namespace UICommon
{
namespace
{
void SetError(std::string* error_out, std::string message)
{
  if (error_out != nullptr)
    *error_out = std::move(message);
}

bool ParseU32(std::string_view sv, u32* out)
{
  if (sv.empty())
    return false;
  u32 val = 0;
  const auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), val);
  if (ec != std::errc{} || ptr != sv.data() + sv.size())
    return false;
  *out = val;
  return true;
}

std::optional<std::string> NormalizeSha256Hex(std::string_view hex)
{
  if (hex.size() != 64)
    return std::nullopt;
  std::string lower;
  lower.reserve(64);
  for (unsigned char c : hex)
  {
    if (!std::isxdigit(c))
      return std::nullopt;
    lower.push_back(static_cast<char>(std::tolower(c)));
  }
  return lower;
}

bool IsAllowedDownloadUrl(std::string_view url, bool allow_non_github_urls)
{
  if (url.empty())
    return false;
  if (allow_non_github_urls)
    return url.starts_with("http://") || url.starts_with("https://");
  return url.starts_with("https://github.com/");
}
}  // namespace

std::optional<ForkVersion> ParseForkVersion(std::string_view desc)
{
  if (desc.empty())
    return std::nullopt;

  ForkVersion v;
  if (desc.ends_with("-dirty"))
  {
    v.dirty = true;
    desc.remove_suffix(6);
  }

  if ((desc.starts_with('v') || desc.starts_with('V')) && desc.size() > 1 &&
      desc[1] >= '0' && desc[1] <= '9')
  {
    desc.remove_prefix(1);
  }

  auto parse_major = [&v](std::string_view s) -> bool {
    if (!s.empty() && s.back() >= 'a' && s.back() <= 'z')
    {
      v.major_suffix = s.back();
      s.remove_suffix(1);
    }
    return ParseU32(s, &v.major);
  };

  constexpr std::string_view kForkToken = "-fork-";
  const size_t fork_pos = desc.find(kForkToken);
  size_t rev_start = 0;
  if (fork_pos != std::string_view::npos)
  {
    if (!parse_major(desc.substr(0, fork_pos)))
      return std::nullopt;
    rev_start = fork_pos + kForkToken.size();
  }
  else
  {
    const size_t major_dash = desc.find('-');
    if (major_dash == std::string_view::npos)
      return std::nullopt;
    if (!parse_major(desc.substr(0, major_dash)))
      return std::nullopt;
    rev_start = major_dash + 1;
  }

  const std::string_view tail = desc.substr(rev_start);
  const size_t dash = tail.find('-');
  if (dash == std::string_view::npos)
  {
    if (!ParseU32(tail, &v.fork_revision))
      return std::nullopt;
    return v;
  }

  if (!ParseU32(tail.substr(0, dash), &v.fork_revision))
    return std::nullopt;
  if (!ParseU32(tail.substr(dash + 1), &v.commits_ahead))
    return std::nullopt;
  return v;
}

bool IsForkReleaseNewer(std::string_view current_desc, std::string_view candidate_tag)
{
  const auto cur = ParseForkVersion(current_desc);
  const auto cand = ParseForkVersion(candidate_tag);
  if (!cur.has_value() || !cand.has_value())
    return false;
  if (cand->commits_ahead != 0 || cand->dirty)
    return false;
  if (cand->major != cur->major)
    return cand->major > cur->major;
  if (cand->major_suffix != cur->major_suffix)
    return cand->major_suffix > cur->major_suffix;
  return cand->fork_revision > cur->fork_revision;
}

std::string ExpectedReleaseAssetName(std::string_view tag, std::string_view platform_suffix)
{
  const size_t dash = platform_suffix.find('-');
  if (dash != std::string_view::npos)
  {
    const std::string_view platform = platform_suffix.substr(0, dash);
    const std::string_view rest = platform_suffix.substr(dash + 1);
    return fmt::format("dolphin-extra-{}-{}-{}", platform, tag, rest);
  }
  return fmt::format("dolphin-extra-{}-{}", tag, platform_suffix);
}

std::optional<std::string> ParseAssetDigestSha256(std::string_view digest)
{
  constexpr std::string_view kPrefix = "sha256:";
  if (!digest.starts_with(kPrefix))
    return std::nullopt;
  return NormalizeSha256Hex(digest.substr(kPrefix.size()));
}

std::optional<std::string> ParseSha256FromReleaseBody(std::string_view body,
                                                      std::string_view asset_name)
{
  if (body.empty() || asset_name.empty())
    return std::nullopt;

  const std::string needle = fmt::format("`{}`", asset_name);
  size_t pos = 0;
  while (pos < body.size())
  {
    const size_t eol = body.find('\n', pos);
    const std::string_view line =
        body.substr(pos, eol == std::string_view::npos ? std::string_view::npos : eol - pos);
    pos = (eol == std::string_view::npos) ? body.size() : eol + 1;

    const size_t name_pos = line.find(needle);
    if (name_pos == std::string_view::npos)
      continue;

    // Look for a backtick-wrapped 64-hex digest after the asset name on the same table row.
    size_t scan = name_pos + needle.size();
    while (scan < line.size())
    {
      const size_t open = line.find('`', scan);
      if (open == std::string_view::npos)
        break;
      const size_t close = line.find('`', open + 1);
      if (close == std::string_view::npos)
        break;
      if (auto hex = NormalizeSha256Hex(line.substr(open + 1, close - open - 1)); hex.has_value())
        return hex;
      scan = close + 1;
    }
  }
  return std::nullopt;
}

bool ParseGitHubReleaseJson(std::string_view json, std::string_view platform_suffix,
                            bool allow_non_github_urls, GitHubReleaseInfo* out,
                            std::string* error_out)
{
  picojson::value root;
  auto begin = json.begin();
  if (!picojson::parse(root, begin, json.end()).empty() || !root.is<picojson::object>())
  {
    SetError(error_out, "Release metadata is not valid JSON.");
    return false;
  }

  const auto& obj = root.get<picojson::object>();
  const auto get_bool = [&obj](const char* key) {
    const auto it = obj.find(key);
    return it != obj.end() && it->second.is<bool>() && it->second.get<bool>();
  };
  if (get_bool("draft") || get_bool("prerelease"))
  {
    SetError(error_out, "Release is a draft or prerelease.");
    return false;
  }

  const auto get_string = [&obj](const char* key) -> std::string {
    const auto it = obj.find(key);
    if (it == obj.end() || !it->second.is<std::string>())
      return {};
    return it->second.get<std::string>();
  };

  const std::string tag_name = get_string("tag_name");
  if (tag_name.empty())
  {
    SetError(error_out, "Release metadata is missing tag_name.");
    return false;
  }

  const std::string body = get_string("body");
  if (platform_suffix.empty())
  {
    out->tag_name = tag_name;
    out->published_at = get_string("published_at");
    out->body_markdown = body;
    out->html_url = get_string("html_url");
    return true;
  }

  const auto assets_it = obj.find("assets");
  if (assets_it == obj.end() || !assets_it->second.is<picojson::array>())
  {
    SetError(error_out, "Release metadata is missing assets.");
    return false;
  }

  const std::string expected_name = ExpectedReleaseAssetName(tag_name, platform_suffix);

  for (const picojson::value& asset_val : assets_it->second.get<picojson::array>())
  {
    if (!asset_val.is<picojson::object>())
      continue;
    const auto& asset = asset_val.get<picojson::object>();
    const auto name_it = asset.find("name");
    if (name_it == asset.end() || !name_it->second.is<std::string>() ||
        name_it->second.get<std::string>() != expected_name)
    {
      continue;
    }

    const auto url_it = asset.find("browser_download_url");
    if (url_it == asset.end() || !url_it->second.is<std::string>() ||
        !IsAllowedDownloadUrl(url_it->second.get<std::string>(), allow_non_github_urls))
    {
      SetError(error_out, fmt::format("Release {} has an invalid download URL for '{}'.", tag_name,
                                      expected_name));
      return false;
    }

    u64 size = 0;
    const auto size_it = asset.find("size");
    if (size_it != asset.end() && size_it->second.is<double>())
    {
      const double d = size_it->second.get<double>();
      if (d > 0.0)
        size = static_cast<u64>(d);
    }
    if (size == 0)
    {
      SetError(error_out, fmt::format("Release {} has an empty asset '{}'.", tag_name,
                                      expected_name));
      return false;
    }

    std::string sha256;
    const auto digest_it = asset.find("digest");
    if (digest_it != asset.end() && digest_it->second.is<std::string>())
    {
      if (auto parsed = ParseAssetDigestSha256(digest_it->second.get<std::string>()))
        sha256 = std::move(*parsed);
    }
    if (sha256.empty())
    {
      if (auto from_body = ParseSha256FromReleaseBody(body, expected_name))
        sha256 = std::move(*from_body);
    }

    if (out != nullptr)
    {
      out->tag_name = tag_name;
      out->published_at = get_string("published_at");
      out->body_markdown = body;
      out->html_url = get_string("html_url");
      out->asset_name = expected_name;
      out->download_url = url_it->second.get<std::string>();
      out->download_size = size;
      out->expected_sha256 = std::move(sha256);
    }
    return true;
  }

  SetError(error_out,
           fmt::format("Release {} does not contain asset '{}'.", tag_name, expected_name));
  return false;
}

std::string ComputeSha256Hex(std::span<const u8> data)
{
  std::array<u8, 32> digest{};
  mbedtls_sha256_ret(data.data(), data.size(), digest.data(), 0);
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out(64, '\0');
  for (size_t i = 0; i < digest.size(); ++i)
  {
    out[2 * i] = kHex[digest[i] >> 4];
    out[2 * i + 1] = kHex[digest[i] & 0xF];
  }
  return out;
}
}  // namespace UICommon
