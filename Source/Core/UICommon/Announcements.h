// Copyright 2026 Project Rio
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "Common/CommonTypes.h"

// Announcements are messages the Rio team posts on Rio Web for every client to see once: news,
// events, maintenance, links. The client fetches them at launch and shows each one it hasn't shown
// before. This is the UI-independent part; DolphinQt/Announcements.h shows them.
class AnnouncementChecker
{
public:
  // Something an announcement offers beyond its text, as a button in the popup. Rio Web can only
  // pick from this list: it never supplies a URL or a command.
  enum class Action
  {
    None,
    // Runs the same update check as Help > Check for Updates, so whatever it installs still comes
    // only from the signed GitHub releases of the repos this build trusts.
    CheckForUpdate,
  };

  struct Announcement
  {
    u32 id = 0;
    std::string title;
    // Markdown: the release-notes subset plus [text](https://...) links and bare https:// URLs.
    std::string body;
    Action action = Action::None;
  };

  // Fetches the raw announcements JSON for this client version from Rio Web. Blocks for at most
  // FETCH_DEADLINE_SECONDS whatever the server does, so call it off the UI thread. Returns nothing
  // on any failure: no network, a slow or unresponsive server, an error status (a Rio Web that
  // doesn't have the route yet answers 404), or a reply too large to be announcements.
  static std::optional<std::string> Fetch();
  static constexpr int FETCH_DEADLINE_SECONDS = 8;

  // Parses Rio Web's /client_announcements/ response. Entries without a whole-number id or a title
  // are skipped. Returns false if the response isn't the expected JSON.
  static bool ParseAnnouncements(std::string_view json, std::vector<Announcement>* out);

  // The stored list of shown ids, "3,7,12", and back. Bad entries are dropped.
  static std::set<u32> ParseSeenIds(std::string_view seen);
  static std::string FormatSeenIds(const std::set<u32>& seen);

  // Returns the announcements not in *seen, in server order, and trims *seen to the ids the server
  // still lists, so the stored list can't grow forever.
  static std::vector<Announcement> TakeUnseen(const std::vector<Announcement>& announcements,
                                              std::set<u32>* seen);

  // Renders a body as Qt rich text. All HTML in the body is escaped first, so the only markup is
  // what the Markdown makes, and the only links are http:// and https:// ones. Trailing line breaks
  // are dropped, so the text ends where its last line does.
  static std::string BodyToRichText(std::string_view body);

  // True for the links an announcement may open: http:// or https:// with a host.
  static bool IsAllowedLink(std::string_view url);
};
