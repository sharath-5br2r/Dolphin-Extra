// Copyright 2026 Project Rio
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <deque>

#include <QByteArray>
#include <QObject>
#include <QThread>

#include "UICommon/Announcements.h"

class QTimer;
class QWidget;

// Fetches the announcements JSON on its own thread and hands it over with Fetched. It deletes
// itself when done and never touches a widget, so nothing waits on it: not startup, not the UI,
// and not quitting.
class AnnouncementFetcher : public QThread
{
  Q_OBJECT
public:
  AnnouncementFetcher();
  void run() override;

signals:
  void Fetched(const QByteArray& json);
};

// Shows Rio Web announcements in a popup styled like the update prompt, one at a time and only
// while Rio is idle: never during a game or a netplay session, and never over another dialog.
// Owned by the main window, so it goes away with it.
class Announcements : public QObject
{
  Q_OBJECT
public:
  explicit Announcements(QWidget* main_window);

  // Starts the fetch in the background and returns at once.
  void Start();

  // Nothing is shown until the startup update check has finished, so an announcement never lands
  // on top of the update prompt.
  void OnUpdateCheckFinished();

private:
  void OnFetched(const QByteArray& json);
  void ShowNextWhenIdle();
  bool IsIdle() const;
  void Show(const AnnouncementChecker::Announcement& announcement);
  void MarkSeen(u32 id);

  QWidget* m_main_window;
  QTimer* m_retry_timer;
  std::deque<AnnouncementChecker::Announcement> m_pending;
  bool m_showing = false;
  bool m_update_check_finished = false;
};
