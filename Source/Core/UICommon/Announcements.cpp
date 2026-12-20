// Copyright 2026 Project Rio
// SPDX-License-Identifier: GPL-2.0-or-later

#include "UICommon/Announcements.h"

#include <chrono>
#include <cmath>
#include <limits>
#include <regex>
#include <utility>

#include <fmt/format.h>
#include <fmt/ranges.h>
#include <picojson.h>

#include "Common/HttpRequest.h"
#include "Common/Logging/Log.h"
#include "Common/StringUtil.h"
#include "Common/Version.h"
#include "UICommon/AutoUpdate.h"

namespace
{
constexpr char ANNOUNCEMENTS_URL[] = "https://api.projectrio.app/client_announcements/";

// Announcements are a few KiB of text; anything much bigger isn't a real reply.
constexpr s64 MAX_RESPONSE_BYTES = 256 * 1024;

// Marks where a link sits while the rest of the body goes through the Markdown renderer, so the
// renderer's * and ` handling can't touch a URL. Neither character can survive in the escaped body.
constexpr char LINK_START = '\x01';
constexpr char LINK_END = '\x02';

std::string EscapeHtml(std::string_view text)
{
  std::string out;
  out.reserve(text.size());
  for (const char c : text)
  {
    switch (c)
    {
    case '&':
      out += "&amp;";
      break;
    case '<':
      out += "&lt;";
      break;
    case '>':
      out += "&gt;";
      break;
    case '"':
      out += "&quot;";
      break;
    case '\'':
      out += "&#39;";
      break;
    case LINK_START:
    case LINK_END:
      break;
    default:
      out += c;
    }
  }
  return out;
}
}  // namespace

std::optional<std::string> AnnouncementChecker::Fetch()
{
  // The connect and low-speed timeouts alone would let a server that trickles bytes hold the
  // request open indefinitely, so the progress callback also enforces a hard deadline and a size
  // cap.
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds{FETCH_DEADLINE_SECONDS};
  Common::HttpRequest req{std::chrono::seconds{5}, [deadline](s64, s64 dlnow, s64, s64) {
                            return std::chrono::steady_clock::now() < deadline &&
                                   dlnow <= MAX_RESPONSE_BYTES;
                          }};

  const std::string url = fmt::format("{}?version={}", ANNOUNCEMENTS_URL,
                                      req.EscapeComponent(Common::GetRioRevStr()));
  const auto resp = req.Get(url);
  if (!resp)
  {
    WARN_LOG_FMT(COMMON, "Announcements: no reply from Rio Web (status {})",
                 req.GetLastResponseCode());
    return std::nullopt;
  }
  if (resp->size() > static_cast<size_t>(MAX_RESPONSE_BYTES))
    return std::nullopt;
  return std::string(reinterpret_cast<const char*>(resp->data()), resp->size());
}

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
    const auto action = a.find("action");
    if (id == a.end() || !id->second.is<double>() || title == a.end() ||
        !title->second.is<std::string>())
    {
      continue;
    }
    const double id_value = id->second.get<double>();
    if (!(id_value >= 0 && id_value <= std::numeric_limits<u32>::max()) ||
        id_value != std::floor(id_value))
    {
      continue;
    }

    Announcement announcement;
    announcement.id = static_cast<u32>(id_value);
    announcement.title = title->second.get<std::string>();
    if (body != a.end() && body->second.is<std::string>())
      announcement.body = body->second.get<std::string>();
    // Only actions this client knows do anything; an unknown one leaves just the plain popup.
    if (action != a.end() && action->second.is<std::string>() &&
        action->second.get<std::string>() == "check_update")
    {
      announcement.action = Action::CheckForUpdate;
    }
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
    u32 id = 0;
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

std::vector<AnnouncementChecker::Announcement>
AnnouncementChecker::TakeUnseen(const std::vector<Announcement>& announcements, std::set<u32>* seen)
{
  std::vector<Announcement> unseen;
  std::set<u32> still_listed;
  for (const Announcement& announcement : announcements)
  {
    if (seen->count(announcement.id))
      still_listed.insert(announcement.id);
    else
      unseen.push_back(announcement);
  }
  *seen = std::move(still_listed);
  return unseen;
}

bool AnnouncementChecker::IsAllowedLink(std::string_view url)
{
  static const std::regex allowed(R"(^https?://[A-Za-z0-9.-]+(:[0-9]+)?([/?#]\S*)?$)",
                                  std::regex::icase);
  return std::regex_match(url.begin(), url.end(), allowed);
}

std::string AnnouncementChecker::BodyToRichText(std::string_view body)
{
  std::string text = EscapeHtml(body);

  // Pull out [label](url) links and bare URLs before the Markdown renderer runs. The text is
  // already escaped, so the URLs here are escaped too, which is what an href attribute needs.
  std::vector<std::string> anchors;
  auto hold = [&anchors](const std::string& href, const std::string& label) {
    anchors.push_back(fmt::format("<a href=\"{}\">{}</a>", href, label));
    return fmt::format("{}{}{}", LINK_START, anchors.size() - 1, LINK_END);
  };
  auto unescape_for_check = [](std::string url) {
    ReplaceAll(url, "&amp;", "&");
    return url;
  };

  // The URL may hold one level of parentheses, as in https://en.wikipedia.org/wiki/Foo_(bar).
  static const std::regex markdown_link(R"(\[([^\]\n]+)\]\(((?:[^()\s]|\([^()\s]*\))+)\))");
  static const std::regex bare_url(R"(https?://[^\s<>\x01\x02]+)", std::regex::icase);

  std::string out;
  {
    auto it = std::sregex_iterator(text.begin(), text.end(), markdown_link);
    size_t last = 0;
    for (; it != std::sregex_iterator(); ++it)
    {
      const std::smatch& m = *it;
      out.append(text, last, m.position() - last);
      const std::string url = m[2].str();
      // A link to anywhere but http(s) keeps its label and loses the link.
      out += IsAllowedLink(unescape_for_check(url)) ? hold(url, m[1].str()) : m[1].str();
      last = m.position() + m.length();
    }
    out.append(text, last, std::string::npos);
    text = std::move(out);
  }
  {
    out.clear();
    auto it = std::sregex_iterator(text.begin(), text.end(), bare_url);
    size_t last = 0;
    for (; it != std::sregex_iterator(); ++it)
    {
      const std::smatch& m = *it;
      std::string url = m.str();
      // Stop at an escaped quote or bracket: in "https://example.com" the closing quote isn't
      // part of the URL.
      for (const char* entity : {"&quot;", "&#39;", "&lt;", "&gt;"})
      {
        if (const size_t pos = url.find(entity); pos != std::string::npos)
          url.resize(pos);
      }
      // Sentence punctuation after a URL isn't part of it.
      while (!url.empty() && std::string_view(".,;:!?)").find(url.back()) != std::string::npos)
        url.pop_back();
      out.append(text, last, m.position() - last);
      out += IsAllowedLink(unescape_for_check(url)) ? hold(url, url) : url;
      last = m.position() + url.size();
    }
    out.append(text, last, std::string::npos);
    text = std::move(out);
  }

  text = AutoUpdateChecker::MarkDownToRichText(std::move(text));

  // A heading is already its own block, so the blank line people usually leave after one would
  // only add an empty line under it.
  // One pass over the text, so it costs the same however many blank lines follow.
  {
    static constexpr std::string_view BR = "<br/>";
    std::string trimmed;
    trimmed.reserve(text.size());
    size_t pos = 0;
    while (pos < text.size())
    {
      const size_t close = text.find("</h", pos);
      if (close == std::string::npos || close + 5 > text.size() || text[close + 3] < '1' ||
          text[close + 3] > '3' || text[close + 4] != '>')
      {
        const size_t stop = close == std::string::npos ? text.size() : close + 1;
        trimmed.append(text, pos, stop - pos);
        pos = stop;
        continue;
      }
      trimmed.append(text, pos, close + 5 - pos);
      pos = close + 5;
      while (text.compare(pos, BR.size(), BR) == 0)
        pos += BR.size();
    }
    text = std::move(trimmed);
  }

  // The renderer ends every line with <br/>; one at the very end is just empty space under the text.
  while (text.size() >= 5 && text.compare(text.size() - 5, 5, "<br/>") == 0)
    text.resize(text.size() - 5);

  // Put the links back.
  out.clear();
  for (size_t i = 0; i < text.size(); ++i)
  {
    if (text[i] != LINK_START)
    {
      out += text[i];
      continue;
    }
    const size_t end = text.find(LINK_END, i);
    size_t index = 0;
    if (end != std::string::npos && TryParse(text.substr(i + 1, end - i - 1), &index, 10) &&
        index < anchors.size())
    {
      out += anchors[index];
      i = end;
    }
  }
  return out;
}
