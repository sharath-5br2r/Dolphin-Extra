// Copyright 2018 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>

#include <QThread>

#include "UICommon/AutoUpdate.h"

// Refer to docs/autoupdate_overview.md for a detailed overview of the autoupdate process

class QWidget;

class Updater : public QThread, public AutoUpdateChecker
{
  Q_OBJECT
public:
  // start() runs a check of check_type on a background thread. An announcement's update button
  // uses CheckType::Manual, so it reports "up to date" and errors like the Help menu's check does.
  explicit Updater(QWidget* parent, std::string update_track, std::string hash_override,
                   CheckType check_type = CheckType::Automatic);

  void run() override;
  void OnUpdateAvailable(const NewVersionInformation& info) override;
  void CheckForUpdate();

private:
  // Shown when we can't install the update ourselves: tells the user where to get it instead.
  void ShowDownloadPrompt(const NewVersionInformation& info, const std::string& changes);

  QWidget* m_parent;
  std::string m_update_track;
  std::string m_hash_override;
  CheckType m_check_type;
};
