// Copyright 2026 Project Rio
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <QThread>

#include "UICommon/Announcements.h"

class QWidget;

// Fetches Rio Web announcements on a background thread and shows each unseen one in a popup styled
// like the update prompt. main.cpp starts it once the startup update check has finished, so the two
// popups never overlap.
class Announcements : public QThread, public AnnouncementChecker
{
  Q_OBJECT
public:
  explicit Announcements(QWidget* parent);

  void run() override;
  Choice OnAnnouncement(const Announcement& announcement) override;

  // Escapes HTML in a Markdown body and renders it the way the update prompt renders release
  // notes. Escaping first keeps a body from carrying its own markup.
  static QString BodyToRichText(const std::string& body);

private:
  QWidget* m_parent;
};
