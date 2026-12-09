// Copyright 2018 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>

#include <QThread>

#include "UICommon/AutoUpdate.h"

class QWidget;

class Updater : public QThread, public AutoUpdateChecker
{
  Q_OBJECT
public:
  explicit Updater(QWidget* parent, std::string update_track, std::string version_override,
                   std::string skipped_version,
                   CheckType check_type = CheckType::Automatic);

  void run() override;

protected:
  void OnUpdateAvailable(const NewVersionInformation& info) override;
  void OnUpToDate(CheckType check_type) override;
  void OnCheckFailed(CheckType check_type, const std::string& error) override;

private:
  bool DownloadWithProgress(const NewVersionInformation& info, const std::string& zip_path,
                            std::string* error_out);

  QWidget* m_parent;
  std::string m_update_track;
  std::string m_version_override;
  std::string m_skipped_version;
  CheckType m_check_type;
};
