// Copyright 2026 Project Rio
// SPDX-License-Identifier: GPL-2.0-or-later

#include "UICommon/Announcements.h"

#include <chrono>
#include <cmath>
#include <limits>

#include <fmt/format.h>
#include <fmt/ranges.h>
#include <picojson.h>

#include "Common/Config/Config.h"
#include "Common/HttpRequest.h"
#include "Common/Logging/Log.h"
#include "Common/StringUtil.h"
#include "Common/Version.h"
#include "Core/Config/MainSettings.h"

namespace
{
constexpr char ANNOUNCEMENTS_URL[] = "https://api.projectrio.app/client_announcements/";
}  // namespace

bool AnnouncementChecker::ParseAnnouncements(std::string_view json, std::vector<Announcement>* out)
{
  picojson::value root;
  const std::string err = picojson::parse(root, std::string(json));
  if (!err.empty() || !root.is<picojson::object>())
    return false;

  const picojson::object& obj = root.get<picojson::object>();
  const auto list = obj.find("announcements");
  if (list == obj.end() || !list->second.is<picojson::array>())
    return false;

  for (const picojson::value& entry : list->second.get<picojson::array>())
  {
    if (!entry.is<picojson::object>())
      continue;
    const picojson::object& a = entry.get<picojson::object>();

    const auto id = a.find("id");
    const auto title = a.find("title");
    const auto body = a.find("body");
    if (id == a.end() || !id->second.is<double>() || title == a.end() ||
        !title->second.is<std::string>())
    {
      continue;
    }
    const double id_value = id->second.get<double>();
    if (id_value < 0 || id_value > std::numeric_limits<u32>::max() ||
        id_value != std::floor(id_value))
    {
      continue;
    }

    Announcement announcement;
    announcement.id = static_cast<u32>(id_value);
    announcement.title = title->second.get<std::string>();
    if (body != a.end() && body->second.is<std::string>())
      announcement.body = body->second.get<std::string>();
    out->push_back(std::move(announcement));
  }
  return true;
}

std::set<u32> AnnouncementChecker::ParseSeenIds(std::string_view seen)
{
  std::set<u32> ids;
  for (const std::string& part : SplitString(std::string(seen), ','))
  {
    const std::string trimmed(StripWhitespace(part));
    u32 id;
    // TryParse reads an empty string as 0, so skip those.
    if (!trimmed.empty() && TryParse(trimmed, &id, 10))
      ids.insert(id);
  }
  return ids;
}

std::string AnnouncementChecker::FormatSeenIds(const std::set<u32>& seen)
{
  return fmt::format("{}", fmt::join(seen, ","));
}

void AnnouncementChecker::CheckForAnnouncements()
{
  const std::string url = fmt::format("{}?version={}", ANNOUNCEMENTS_URL, Common::GetRioRevStr());

  Common::HttpRequest req{std::chrono::seconds{10}};
  const auto resp = req.Get(url);
  if (!resp)
  {
    WARN_LOG_FMT(COMMON, "Announcements: couldn't reach Rio Web");
    return;
  }

  std::vector<Announcement> announcements;
  const std::string_view contents(reinterpret_cast<const char*>(resp->data()), resp->size());
  if (!ParseAnnouncements(contents, &announcements))
  {
    ERROR_LOG_FMT(COMMON, "Announcements: unexpected response from Rio Web");
    return;
  }

  const std::set<u32> seen = ParseSeenIds(Config::Get(Config::MAIN_ANNOUNCEMENTS_SEEN));

  // Keep only ids the server still lists, so the stored list doesn't grow forever. An id that
  // drops off (expired or taken down) has no reason to be remembered.
  std::set<u32> still_seen;
  for (const Announcement& announcement : announcements)
  {
    if (seen.count(announcement.id))
    {
      still_seen.insert(announcement.id);
      continue;
    }

    INFO_LOG_FMT(COMMON, "Announcements: showing {}", announcement.id);
    if (OnAnnouncement(announcement) == Choice::Dismissed)
      still_seen.insert(announcement.id);
  }

  if (still_seen != seen)
  {
    Config::SetBase(Config::MAIN_ANNOUNCEMENTS_SEEN, FormatSeenIds(still_seen));
    // Save now so a dismissed announcement stays dismissed even if Rio doesn't shut down cleanly.
    Config::Save();
  }
}
