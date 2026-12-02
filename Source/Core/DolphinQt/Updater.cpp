// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later
#include "DolphinQt/Updater.h"
#include <QCoreApplication>
#include <QDesktopServices>
#include <QMessageBox>
#include <QUrl>
#include <QWidget>
#include <chrono>
#include "Common/DolphinExtra.h"
#include "Common/HttpRequest.h"
#include "UICommon/ForkRelease.h"

Updater::Updater(QWidget* parent, std::string track, std::string) : m_enabled(!track.empty())
{
  connect(this, &QThread::finished, this, &QObject::deleteLater);
  connect(qApp, &QCoreApplication::aboutToQuit, this, [this] {
    requestInterruption();
    wait();
  });
  connect(this, &Updater::Result, parent, [this, parent](const QString& tag, const QString& error) {
    if (!error.isEmpty())
    {
      if (m_manual)
        QMessageBox::warning(parent, tr("Fork update check"), error);
      return;
    }
    QMessageBox box(QMessageBox::Information, tr("Dolphin Extra release"),
                    tr("Latest stable Dolphin Extra release: %1.\n\nOpen the releases page?")
                        .arg(tag),
                    QMessageBox::Yes | QMessageBox::No, parent);
    box.setTextFormat(Qt::PlainText);
    if (box.exec() == QMessageBox::Yes)
      QDesktopServices::openUrl(QUrl(QString::fromLatin1(DolphinExtra::RELEASES_URL)));
  });
}
void Updater::CheckForUpdate()
{
  m_manual = true;
  start();
}
void Updater::run()
{
  if (!m_enabled && !m_manual)
    return;
  Common::HttpRequest request(std::chrono::seconds(10), [this](s64, s64 downloaded, s64, s64) {
    return !isInterruptionRequested() && downloaded < 1024 * 1024;
  });
  auto response =
      request.Get(DolphinExtra::RELEASES_API, {{"Accept", "application/vnd.github+json"},
                                                {"User-Agent", "Dolphin-Extra"}});
  if (!response)
  {
    emit Result({},
                tr("Could not check fork releases. Check your connection and try again later."));
    return;
  }
  const auto tag = UICommon::ParseForkRelease(
      std::string_view(reinterpret_cast<const char*>(response->data()), response->size()));
  if (!tag)
  {
    emit Result({}, tr("The fork release service returned an invalid response. Try again later."));
    return;
  }
  emit Result(QString::fromStdString(*tag), {});
}
