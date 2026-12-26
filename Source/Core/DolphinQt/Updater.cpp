// Copyright 2018 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DolphinQt/Updater.h"

#include <atomic>
#include <cstdlib>
#include <mutex>
#include <utility>

#include <QCheckBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QMetaObject>
#include <QProgressDialog>
#include <QPushButton>
#include <QUrl>

#include "Common/HttpRequest.h"
#include "Common/Version.h"
#include "Core/Config/MainSettings.h"

#include "DolphinQt/QtUtils/ModalMessageBox.h"
#include "DolphinQt/QtUtils/RunOnObject.h"
#include "DolphinQt/Settings.h"

#include "ui_UpdateAvailableDialog.h"

Updater::Updater(QWidget* parent, std::string update_track, std::string version_override,
                 std::string skipped_version, CheckType check_type)
    : m_parent(parent), m_update_track(std::move(update_track)),
      m_version_override(std::move(version_override)),
      m_skipped_version(std::move(skipped_version)), m_check_type(check_type)
{
  connect(this, &QThread::finished, this, &QObject::deleteLater);
  start();
}

void Updater::run()
{
  AutoUpdateChecker::CheckForUpdate(m_update_track, m_version_override, m_skipped_version,
                                    m_check_type);
}

void Updater::OnUpToDate(CheckType check_type)
{
  if (check_type != CheckType::Manual)
    return;

  RunOnObject(m_parent, [this] {
    ModalMessageBox::information(
        m_parent, tr("Automatic Updater"),
        tr("You are running the latest version available (%1).")
            .arg(QString::fromStdString(Common::GetScmDescStr())));
    return 0;
  });
}

void Updater::OnCheckFailed(CheckType check_type, const std::string& error)
{
  if (check_type != CheckType::Manual)
    return;

  const QString qerr = QString::fromStdString(error);
  RunOnObject(m_parent, [this, qerr] {
    ModalMessageBox::warning(m_parent, tr("Automatic Updater"), qerr);
    return 0;
  });
}

bool Updater::DownloadWithProgress(const NewVersionInformation& info, const std::string& zip_path,
                                   std::string* error_out)
{
  std::atomic<bool> cancelled{false};
  std::mutex req_mutex;
  Common::HttpRequest* active_req = nullptr;

  QProgressDialog* progress_dialog = nullptr;
  const QString label = tr("Downloading Dolphin Extra %1 (%2 MB)...")
                            .arg(QString::fromStdString(info.tag_name))
                            .arg(static_cast<double>(info.download_size) / 1048576.0, 0, 'f', 1);

  RunOnObject(m_parent, [&] {
    progress_dialog = new QProgressDialog(label, tr("Cancel"), 0, 100, m_parent);
    progress_dialog->setWindowTitle(tr("Downloading Update"));
    progress_dialog->setWindowModality(Qt::WindowModal);
    progress_dialog->setMinimumDuration(0);
    progress_dialog->setAutoClose(false);
    progress_dialog->setAutoReset(false);
    progress_dialog->setValue(0);
    QObject::connect(progress_dialog, &QProgressDialog::canceled, progress_dialog, [&] {
      cancelled.store(true, std::memory_order_relaxed);
      std::lock_guard lock(req_mutex);
      if (active_req != nullptr)
        active_req->Cancel();
    });
    progress_dialog->show();
    return 0;
  });

  const auto on_progress = [&](s64 downloaded, s64 total) -> bool {
    if (cancelled.load(std::memory_order_relaxed))
      return false;
    const int pct = total > 0 ? static_cast<int>((downloaded * 100) / total) : 0;
    QMetaObject::invokeMethod(
        progress_dialog,
        [progress_dialog, pct, total] {
          if (total <= 0)
          {
            if (progress_dialog->maximum() != 0)
              progress_dialog->setRange(0, 0);
          }
          else
          {
            if (progress_dialog->maximum() != 100)
              progress_dialog->setRange(0, 100);
            progress_dialog->setValue(pct);
          }
        },
        Qt::QueuedConnection);
    return !cancelled.load(std::memory_order_relaxed);
  };

  const auto on_active_request = [&](Common::HttpRequest* req) {
    std::lock_guard lock(req_mutex);
    active_req = req;
    if (req != nullptr && cancelled.load(std::memory_order_relaxed))
      req->Cancel();
  };

  const bool ok =
      AutoUpdateChecker::DownloadUpdate(info, zip_path, on_progress, on_active_request, error_out);

  RunOnObject(m_parent, [&] {
    if (progress_dialog != nullptr)
    {
      progress_dialog->close();
      progress_dialog->deleteLater();
    }
    return 0;
  });

  return ok;
}

void Updater::OnUpdateAvailable(const NewVersionInformation& info)
{
  bool later = false;

  std::optional<int> choice = RunOnObject(m_parent, [&] {
    QDialog* dialog = new QDialog(m_parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose, true);
    Ui::UpdateAvailableDialog ui;
    ui.setupUi(dialog);

    QString new_desc = QString::fromStdString(info.tag_name);
    if (!info.published_at.empty())
    {
      // ISO-8601 date prefix (YYYY-MM-DD).
      const QString date = QString::fromStdString(info.published_at).left(10);
      new_desc = QStringLiteral("%1 (%2)").arg(new_desc, date);
    }
    ui.updateLabel->setText(
        ui.updateLabel->text().arg(new_desc, QString::fromStdString(Common::GetScmDescStr())));

#if QT_CONFIG(textmarkdownreader)
    QString notes = QString::fromStdString(info.release_notes_markdown);
    if (notes.trimmed().isEmpty() && !info.release_url.empty())
    {
      notes = tr("Release notes are available on [GitHub](%1).")
                  .arg(QString::fromStdString(info.release_url));
    }
    if (info.download_size > 0)
    {
      notes += QStringLiteral("\n\n---\n\n") +
               tr("Download size: **%1 MB**")
                   .arg(static_cast<double>(info.download_size) / 1048576.0, 0, 'f', 1);
    }
    ui.changelogBrowser->setMarkdown(notes);
#else
    const QString raw_notes = QString::fromStdString(info.release_notes_markdown).trimmed();
    QString html;
    if (raw_notes.isEmpty())
    {
      if (!info.release_url.empty())
      {
        const QString escaped_url = QString::fromStdString(info.release_url).toHtmlEscaped();
        html = tr("Release notes are available on <a href=\"%1\">GitHub</a>.").arg(escaped_url);
      }
    }
    else
    {
      const QStringList lines = raw_notes.split(QLatin1Char('\n'));
      bool in_list = false;
      for (const QString& raw_line : lines)
      {
        const QString line = raw_line.trimmed();
        if (line.startsWith(QStringLiteral("### ")))
        {
          if (in_list)
          {
            html += QStringLiteral("</ul>");
            in_list = false;
          }
          html += QStringLiteral("<h4>%1</h4>").arg(line.mid(4).toHtmlEscaped());
        }
        else if (line.startsWith(QStringLiteral("## ")))
        {
          if (in_list)
          {
            html += QStringLiteral("</ul>");
            in_list = false;
          }
          html += QStringLiteral("<h3>%1</h3>").arg(line.mid(3).toHtmlEscaped());
        }
        else if (line.startsWith(QStringLiteral("# ")))
        {
          if (in_list)
          {
            html += QStringLiteral("</ul>");
            in_list = false;
          }
          html += QStringLiteral("<h2>%1</h2>").arg(line.mid(2).toHtmlEscaped());
        }
        else if (line.startsWith(QStringLiteral("- ")) || line.startsWith(QStringLiteral("* ")))
        {
          if (!in_list)
          {
            html += QStringLiteral("<ul>");
            in_list = true;
          }
          html += QStringLiteral("<li>%1</li>").arg(line.mid(2).toHtmlEscaped());
        }
        else if (line.isEmpty())
        {
          if (in_list)
          {
            html += QStringLiteral("</ul>");
            in_list = false;
          }
        }
        else
        {
          if (in_list)
          {
            html += QStringLiteral("</ul>");
            in_list = false;
          }
          html += QStringLiteral("<p>%1</p>").arg(line.toHtmlEscaped());
        }
      }
      if (in_list)
        html += QStringLiteral("</ul>");
    }
    if (info.download_size > 0)
    {
      html += QStringLiteral("<hr><p>") +
              tr("Download size: <b>%1 MB</b>")
                  .arg(static_cast<double>(info.download_size) / 1048576.0, 0, 'f', 1) +
              QStringLiteral("</p>");
    }
    if (!info.release_url.empty() && !raw_notes.isEmpty())
    {
      const QString escaped_url = QString::fromStdString(info.release_url).toHtmlEscaped();
      html += QStringLiteral("<p><a href=\"%1\">%2</a></p>")
                  .arg(escaped_url, tr("View release on GitHub"));
    }
    ui.changelogBrowser->setHtml(html);
#endif

    const bool can_self_update =
        AutoUpdateChecker::SystemSupportsAutoUpdates() && !info.download_url.empty();

    connect(ui.updateLaterCheckBox, &QCheckBox::toggled, [&](bool checked) { later = checked; });
    if (!can_self_update)
      ui.updateLaterCheckBox->hide();

    auto* skip_btn =
        ui.buttonBox->addButton(tr("Skip This Update"), QDialogButtonBox::DestructiveRole);
    ui.buttonBox->addButton(tr("Remind Me Later"), QDialogButtonBox::RejectRole);
    if (can_self_update)
    {
      ui.buttonBox->addButton(tr("Download and Install…"), QDialogButtonBox::AcceptRole);
    }
    else if (!info.release_url.empty())
    {
      auto* open_btn =
          ui.buttonBox->addButton(tr("Open Release Page"), QDialogButtonBox::ActionRole);
      connect(open_btn, &QPushButton::clicked, [dialog, url = info.release_url] {
        QDesktopServices::openUrl(QUrl(QString::fromStdString(url)));
        dialog->reject();
      });
    }

    connect(skip_btn, &QPushButton::clicked, [dialog, tag = info.tag_name] {
      Config::SetBase(Config::MAIN_AUTOUPDATE_SKIPPED_VERSION, tag);
      dialog->reject();
    });

    connect(ui.buttonBox, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(ui.buttonBox, &QDialogButtonBox::rejected, dialog, &QDialog::reject);

    return dialog->exec();
  });

  if (!choice || *choice != QDialog::Accepted ||
      !AutoUpdateChecker::SystemSupportsAutoUpdates() || info.download_url.empty())
  {
    return;
  }

  const std::string zip_path = AutoUpdateChecker::GetDefaultUpdateZipPath();
  std::string download_error;
  if (!DownloadWithProgress(info, zip_path, &download_error))
  {
    if (download_error != "Cancelled.")
    {
      const QString qerr = QString::fromStdString(download_error);
      RunOnObject(m_parent, [this, qerr] {
        ModalMessageBox::critical(m_parent, tr("Update Failed"), qerr);
        return 0;
      });
    }
    return;
  }

  std::string trigger_error;
  if (!TriggerUpdate(zip_path,
                     later ? AutoUpdateChecker::RestartMode::NO_RESTART_AFTER_UPDATE :
                             AutoUpdateChecker::RestartMode::RESTART_AFTER_UPDATE,
                     &trigger_error))
  {
    const QString qerr = QString::fromStdString(trigger_error);
    RunOnObject(m_parent, [this, qerr] {
      ModalMessageBox::critical(m_parent, tr("Update Failed"), qerr);
      return 0;
    });
    return;
  }

  if (!later)
  {
    RunOnObject(m_parent, [this] {
      m_parent->close();
      return 0;
    });
  }
}
