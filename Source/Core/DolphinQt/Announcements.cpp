// Copyright 2026 Project Rio
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DolphinQt/Announcements.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <vector>

#include <QApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFont>
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QTextDocument>
#include <QTextBrowser>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>

#include "Common/Config/Config.h"
#include "Common/Logging/Log.h"
#include "Core/Config/MainSettings.h"
#include "Core/Core.h"

#include "DolphinQt/QtUtils/SetWindowDecorations.h"
#include "DolphinQt/Settings.h"
#include "DolphinQt/Updater.h"

namespace
{
// How often to look again while Rio is busy (in a game, in netplay, or showing another dialog).
constexpr int RETRY_MS = 3000;

// Width of the body text, and the height past which a long body scrolls instead of growing.
constexpr int BODY_WIDTH = 460;
constexpr int MAX_BODY_HEIGHT = 380;
}  // namespace

AnnouncementFetcher::AnnouncementFetcher()
{
  connect(this, &QThread::finished, this, &QObject::deleteLater);
}

void AnnouncementFetcher::run()
{
  if (const auto json = AnnouncementChecker::Fetch())
    emit Fetched(QByteArray::fromStdString(*json));
}

Announcements::Announcements(QWidget* main_window)
    : QObject(main_window), m_main_window(main_window), m_retry_timer(new QTimer(this))
{
  m_retry_timer->setSingleShot(true);
  m_retry_timer->setInterval(RETRY_MS);
  connect(m_retry_timer, &QTimer::timeout, this, &Announcements::ShowNextWhenIdle);
}

void Announcements::Start()
{
  auto* fetcher = new AnnouncementFetcher;
  // Fetched is emitted on the fetcher's thread, so Qt queues OnFetched onto this object's (the UI)
  // thread. If the main window, and with it this object, is gone by then, Qt drops the call.
  connect(fetcher, &AnnouncementFetcher::Fetched, this, &Announcements::OnFetched);
  fetcher->start();
}

void Announcements::OnFetched(const QByteArray& json)
{
  std::vector<AnnouncementChecker::Announcement> announcements;
  if (!AnnouncementChecker::ParseAnnouncements(json.toStdString(), &announcements))
  {
    ERROR_LOG_FMT(COMMON, "Announcements: unexpected reply from Rio Web");
    return;
  }

  const std::string stored = Config::Get(Config::MAIN_ANNOUNCEMENTS_SEEN);
  std::set<u32> seen = AnnouncementChecker::ParseSeenIds(stored);
  for (auto& announcement : AnnouncementChecker::TakeUnseen(announcements, &seen))
    m_pending.push_back(std::move(announcement));

  const std::string trimmed = AnnouncementChecker::FormatSeenIds(seen);
  if (trimmed != stored)
  {
    Config::SetBase(Config::MAIN_ANNOUNCEMENTS_SEEN, trimmed);
    Config::Save();
  }

  ShowNextWhenIdle();
}

void Announcements::OnUpdateCheckFinished()
{
  m_update_check_finished = true;
  ShowNextWhenIdle();
}

bool Announcements::IsIdle() const
{
  return m_update_check_finished && m_main_window->isVisible() && !m_main_window->isMinimized() &&
         Core::GetState() == Core::State::Uninitialized &&
         !Settings::Instance().GetNetPlayClient() && !Settings::Instance().GetNetPlayServer() &&
         !QApplication::activeModalWidget();
}

void Announcements::ShowNextWhenIdle()
{
  if (m_showing || m_pending.empty())
    return;

  if (!IsIdle())
  {
    m_retry_timer->start();
    return;
  }

  const AnnouncementChecker::Announcement announcement = std::move(m_pending.front());
  m_pending.pop_front();
  Show(announcement);
}

void Announcements::MarkSeen(u32 id)
{
  std::set<u32> seen = AnnouncementChecker::ParseSeenIds(Config::Get(Config::MAIN_ANNOUNCEMENTS_SEEN));
  seen.insert(id);
  Config::SetBase(Config::MAIN_ANNOUNCEMENTS_SEEN, AnnouncementChecker::FormatSeenIds(seen));
  // Save now so a dismissed announcement stays dismissed even if Rio doesn't shut down cleanly.
  Config::Save();
}

void Announcements::Show(const AnnouncementChecker::Announcement& announcement)
{
  m_showing = true;

  auto* dialog = new QDialog(m_main_window);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowTitle(tr("Project Rio announcement"));
  dialog->setWindowFlags(dialog->windowFlags() & ~Qt::WindowContextHelpButtonHint);

  // A bold title the size of the update prompt's heading, on the same left edge as the body.
  // A font rather than <h2> markup, which would add margins that push it out of line.
  auto* title = new QLabel(QString::fromStdString(announcement.title));
  title->setTextFormat(Qt::PlainText);
  title->setWordWrap(true);
  QFont title_font = title->font();
  title_font.setPointSizeF(title_font.pointSizeF() * 1.3);
  title_font.setBold(true);
  title->setFont(title_font);
  title->setFixedWidth(BODY_WIDTH);

  // The body reads as part of the dialog rather than a box inside it: no frame, no background, no
  // inner margin, and only as tall as its text, scrolling only past MAX_BODY_HEIGHT.
  auto* body = new QTextBrowser;
  body->setFrameShape(QFrame::NoFrame);
  body->viewport()->setAutoFillBackground(false);
  body->setStyleSheet(QStringLiteral("QTextBrowser { background: transparent; }"));
  body->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  body->document()->setDocumentMargin(0);
  body->document()->setDefaultStyleSheet(
      // Headings in a body stay smaller than the title.
      QStringLiteral("h1, h2, h3 { font-size: medium; margin-top: 4px; margin-bottom: 2px; }"
                     "ul { margin-top: 2px; margin-bottom: 8px; }"));
  body->setHtml(QString::fromStdString(AnnouncementChecker::BodyToRichText(announcement.body)));
  body->setFixedWidth(BODY_WIDTH);
  body->document()->setTextWidth(BODY_WIDTH);
  const int content_height = static_cast<int>(std::ceil(body->document()->size().height()));
  body->setFixedHeight(std::clamp(content_height, 1, MAX_BODY_HEIGHT));
  body->setVerticalScrollBarPolicy(content_height > MAX_BODY_HEIGHT ? Qt::ScrollBarAsNeeded :
                                                                      Qt::ScrollBarAlwaysOff);
  // Open links ourselves, and only http(s) ones, rather than letting Qt follow any href.
  body->setOpenLinks(false);
  connect(body, &QTextBrowser::anchorClicked, this, [](const QUrl& url) {
    if (AnnouncementChecker::IsAllowedLink(url.toString(QUrl::FullyEncoded).toStdString()))
      QDesktopServices::openUrl(url);
  });

  auto* buttons = new QDialogButtonBox;
  buttons->addButton(tr("Remind Me Later"), QDialogButtonBox::RejectRole);
  if (announcement.action == AnnouncementChecker::Action::CheckForUpdate)
  {
    auto* update = buttons->addButton(tr("Check for Updates"), QDialogButtonBox::ActionRole);
    connect(update, &QPushButton::clicked, dialog, [this, dialog] {
      // The same check as Help > Check for Updates, run off the UI thread. It installs only from
      // the signed releases of the repos built into this client, whatever the announcement says.
      (new Updater(m_main_window, Config::Get(Config::MAIN_AUTOUPDATE_UPDATE_TRACK),
                   Config::Get(Config::MAIN_AUTOUPDATE_HASH_OVERRIDE),
                   AutoUpdateChecker::CheckType::Manual))
          ->start();
      dialog->accept();
    });
  }
  buttons->addButton(tr("Got It"), QDialogButtonBox::AcceptRole);
  connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);

  // Faint 1px lines set the body apart from the title and the buttons. Grey at low opacity stays
  // subtle on both dark and light themes, where a sunken frame line draws bright.
  auto separator = [] {
    auto* line = new QFrame;
    line->setFixedHeight(1);
    line->setStyleSheet(
        QStringLiteral("QFrame { background-color: rgba(128, 128, 128, 0.25); border: none; }"));
    return line;
  };

  auto* layout = new QVBoxLayout;
  layout->setContentsMargins(20, 18, 20, 16);
  layout->setSpacing(12);
  layout->addWidget(title);
  layout->addWidget(separator());
  layout->addWidget(body);
  layout->addWidget(separator());
  layout->addWidget(buttons);
  // The dialog takes exactly the size its contents need.
  layout->setSizeConstraint(QLayout::SetFixedSize);
  dialog->setLayout(layout);
  SetQWidgetWindowDecorations(dialog);

  // "Got It" or "Check for Updates" dismiss it for good. "Remind Me Later" or the window's close
  // button show it again next launch.
  const u32 id = announcement.id;
  connect(dialog, &QDialog::finished, this, [this, id](int result) {
    if (result == QDialog::Accepted)
      MarkSeen(id);
    m_showing = false;
    ShowNextWhenIdle();
  });

  // open() rather than exec(): no nested event loop, and nothing waits for the user to answer.
  dialog->open();
}
