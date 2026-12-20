// Copyright 2026 Project Rio
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DolphinQt/Announcements.h"

#include <set>
#include <vector>

#include <QApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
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

  auto* label = new QLabel(
      QStringLiteral("<h2>%1</h2>").arg(QString::fromStdString(announcement.title).toHtmlEscaped()));
  label->setTextFormat(Qt::RichText);
  label->setWordWrap(true);

  auto* body = new QTextBrowser;
  body->setHtml(QString::fromStdString(AnnouncementChecker::BodyToRichText(announcement.body)));
  body->setMinimumHeight(250);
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

  auto* layout = new QVBoxLayout;
  layout->addWidget(label);
  layout->addWidget(body);
  layout->addWidget(buttons);
  dialog->setLayout(layout);
  SetQWidgetWindowDecorations(dialog);
  dialog->resize(500, 450);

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
