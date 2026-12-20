// Copyright 2026 Project Rio
// SPDX-License-Identifier: GPL-2.0-or-later

#include <gtest/gtest.h>

#include "UICommon/Announcements.h"

using Checker = AnnouncementChecker;

TEST(Announcements, ParseAnnouncements)
{
  std::vector<Checker::Announcement> list;
  ASSERT_TRUE(Checker::ParseAnnouncements(
      R"({"announcements": [
            {"id": 3, "title": "Season 14", "body": "Starts **Friday**", "date_created": 1},
            {"id": 4, "title": "Update out", "body": "b", "action": "check_update"},
            {"id": 5, "title": "From the future", "action": "open_store"},
            {"id": "6", "title": "string id"},
            {"id": 7.5, "title": "fractional id"},
            {"id": -1, "title": "negative id"},
            {"id": 8},
            "not an object"
          ]})",
      &list));
  ASSERT_EQ(list.size(), 3u);
  EXPECT_EQ(list[0].id, 3u);
  EXPECT_EQ(list[0].title, "Season 14");
  EXPECT_EQ(list[0].body, "Starts **Friday**");
  EXPECT_EQ(list[0].action, Checker::Action::None);
  EXPECT_EQ(list[1].action, Checker::Action::CheckForUpdate);
  // An action this client doesn't know leaves a plain announcement.
  EXPECT_EQ(list[2].id, 5u);
  EXPECT_EQ(list[2].action, Checker::Action::None);

  // What a server without the route, a captive portal or a broken proxy might send.
  for (const char* const bad :
       {"", "<html>404 Not Found</html>", "[]", "{}", R"({"announcements": {}})", "null"})
  {
    std::vector<Checker::Announcement> out;
    EXPECT_FALSE(Checker::ParseAnnouncements(bad, &out)) << bad;
    EXPECT_TRUE(out.empty());
  }

  std::vector<Checker::Announcement> empty;
  EXPECT_TRUE(Checker::ParseAnnouncements(R"({"announcements": []})", &empty));
  EXPECT_TRUE(empty.empty());
}

TEST(Announcements, SeenIds)
{
  EXPECT_EQ(Checker::ParseSeenIds(""), (std::set<u32>{}));
  EXPECT_EQ(Checker::ParseSeenIds("3,7,12"), (std::set<u32>{3, 7, 12}));
  EXPECT_EQ(Checker::ParseSeenIds(" 3 , ,x,010,-1,99999999999,7"), (std::set<u32>{3, 7, 10}));
  EXPECT_EQ(Checker::FormatSeenIds({12, 3, 7}), "3,7,12");
  EXPECT_EQ(Checker::FormatSeenIds({}), "");
}

TEST(Announcements, TakeUnseen)
{
  std::vector<Checker::Announcement> list(3);
  list[0].id = 2;
  list[1].id = 5;
  list[2].id = 9;

  // 1 is no longer listed, so it's forgotten; 5 was seen; 2 and 9 are new.
  std::set<u32> seen{1, 5};
  const auto unseen = Checker::TakeUnseen(list, &seen);
  ASSERT_EQ(unseen.size(), 2u);
  EXPECT_EQ(unseen[0].id, 2u);
  EXPECT_EQ(unseen[1].id, 9u);
  EXPECT_EQ(seen, (std::set<u32>{5}));
}

TEST(Announcements, IsAllowedLink)
{
  for (const char* const ok :
       {"https://projectrio.online", "http://projectrio.online/", "HTTPS://Example.com:8443/a?b=c#d",
        "https://discord.gg/abc123", "https://example.com/path_(x)"})
  {
    EXPECT_TRUE(Checker::IsAllowedLink(ok)) << ok;
  }
  for (const char* const bad :
       {"javascript:alert(1)", "file:///etc/passwd", "ftp://example.com", "https://", "https:// x",
        "//example.com", "rio:check-update", "https://exa mple.com", "data:text/html,hi"})
  {
    EXPECT_FALSE(Checker::IsAllowedLink(bad)) << bad;
  }
}

TEST(Announcements, BodyToRichText)
{
  // HTML in a body is shown as text, never as markup.
  EXPECT_EQ(Checker::BodyToRichText("<b>hi</b> & <img src=x>"),
            "&lt;b&gt;hi&lt;/b&gt; &amp; &lt;img src=x&gt;");

  // Markdown links and bare URLs become links.
  EXPECT_EQ(Checker::BodyToRichText("Join [our Discord](https://discord.gg/abc)."),
            "Join <a href=\"https://discord.gg/abc\">our Discord</a>.");
  EXPECT_EQ(Checker::BodyToRichText("See https://projectrio.online/news."),
            "See <a href=\"https://projectrio.online/news\">https://projectrio.online/news</a>.");
  EXPECT_EQ(Checker::BodyToRichText("\"https://a.com\""),
            "&quot;<a href=\"https://a.com\">https://a.com</a>&quot;");

  // Query strings keep their escaping, which is what an href needs.
  EXPECT_EQ(Checker::BodyToRichText("https://a.com/?x=1&y=2"),
            "<a href=\"https://a.com/?x=1&amp;y=2\">https://a.com/?x=1&amp;y=2</a>");

  // The Markdown renderer's * handling doesn't reach inside a URL.
  EXPECT_EQ(Checker::BodyToRichText("**Bold** https://a.com/*star*"),
            "<strong>Bold</strong> <a href=\"https://a.com/*star*\">https://a.com/*star*</a>");

  EXPECT_EQ(Checker::BodyToRichText("[Foo](https://en.wikipedia.org/wiki/Foo_(bar))"),
            "<a href=\"https://en.wikipedia.org/wiki/Foo_(bar)\">Foo</a>");

  // Only http(s) links are made: anything else keeps its label as plain text.
  EXPECT_EQ(Checker::BodyToRichText("[click](javascript:alert(1))"), "click");
  EXPECT_EQ(Checker::BodyToRichText("[open](file:///etc/passwd)"), "open");

  // Links inside bullets.
  EXPECT_EQ(Checker::BodyToRichText("- [Rules](https://a.com/rules)"),
            "<ul><li><a href=\"https://a.com/rules\">Rules</a></li></ul>");

  // A blank line after a heading doesn't add an empty line under it.
  EXPECT_EQ(Checker::BodyToRichText("## Rules\n\n- One"), "<h2>Rules</h2><ul><li>One</li></ul>");
  EXPECT_EQ(Checker::BodyToRichText("# A\n\n\n\nB"), "<h1>A</h1>B");
  // Many blank lines are handled in one pass rather than one pass per line.
  EXPECT_EQ(Checker::BodyToRichText("## A" + std::string(200000, '\n') + "B"), "<h2>A</h2>B");

  // Blank lines between paragraphs stay; trailing ones don't.
  EXPECT_EQ(Checker::BodyToRichText("One\n\nTwo\n\n\n"), "One<br/><br/>Two");

  // A body can't smuggle in the placeholder characters links use internally.
  EXPECT_EQ(Checker::BodyToRichText("a\x01" "0\x02" "b"), "a0b");
}
