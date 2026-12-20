// Copyright 2026 Project Rio
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "Common/CommonTypes.h"

// Announcements are messages the Rio team posts on Rio Web for every client to see once, shown in
// a popup at launch just after the update check. The UI layer subclasses AnnouncementChecker to
// show them; see DolphinQt/Announcements.h.
class AnnouncementChecker
{
public:
  struct Announcement
  {
    u32 id = 0;
    std::string title;
    // Markdown, the same subset the update prompt renders for release notes.
    std::string body;
  };

  enum class Choice
  {
    // The user dismissed it: don't show it again.
    Dismissed,
    // The user asked to be reminded: show it again next launch.
    RemindLater,
  };

  virtual ~AnnouncementChecker() = default;

  // Fetches the announcements for this client version from Rio Web and calls OnAnnouncement for
  // each one not shown before, oldest first. Blocks, so call it off the UI thread. Failures are
  // only logged: announcements never get in the way of starting Rio.
  void CheckForAnnouncements();

  // Called once per unseen announcement. Returns what the user chose.
  virtual Choice OnAnnouncement(const Announcement& announcement) = 0;

  // Parses Rio Web's /client_announcements/ response. Entries without a numeric id or a title are
  // skipped. Returns false if the response isn't the expected JSON.
  static bool ParseAnnouncements(std::string_view json, std::vector<Announcement>* out);

  // The stored list of shown ids, "3,7,12", and back. Bad entries are dropped.
  static std::set<u32> ParseSeenIds(std::string_view seen);
  static std::string FormatSeenIds(const std::set<u32>& seen);
};
