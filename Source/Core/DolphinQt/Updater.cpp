// Copyright 2018 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DolphinQt/Updater.h"

#include <cstdlib>
#include <optional>
#include <string>
#include <utility>

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QTextEdit>
#include <QVBoxLayout>

#include "Common/Config/Config.h"
#include "Common/Version.h"

#include "DolphinQt/QtUtils/RunOnObject.h"
#include "DolphinQt/QtUtils/SetWindowDecorations.h"
#include "DolphinQt/Settings.h"
#include <qdesktopservices.h>

// Refer to docs/autoupdate_overview.md for a detailed overview of the autoupdate process

Updater::Updater(QWidget* parent, std::string update_track, std::string hash_override,
                 CheckType check_type)
    : m_parent(parent), m_update_track(std::move(update_track)),
      m_hash_override(std::move(hash_override)), m_check_type(check_type)
{
  connect(this, &QThread::finished, this, &QObject::deleteLater);
}

void Updater::run()
{
  AutoUpdateChecker::CheckForUpdate(m_update_track, m_hash_override, m_check_type);
}

void Updater::CheckForUpdate()
{
  AutoUpdateChecker::CheckForUpdate(m_update_track, m_hash_override,
                                    AutoUpdateChecker::CheckType::Manual);
}

void Updater::ShowDownloadPrompt(const NewVersionInformation& info, const std::string& changes)
{
  RunOnObject(m_parent, [&] {
    QDialog* dialog = new QDialog(m_parent);
    dialog->setWindowTitle(tr("Update available"));
    dialog->setWindowFlags(dialog->windowFlags() & ~Qt::WindowContextHelpButtonHint);

    auto* label =
        new QLabel(tr("<h2>A new version of Rio is available!</h2>"
                      "<h4>Head to the Project Rio website to download the latest update!</h4>"
                      "<u>New Version:</u><strong> %1</strong><br/>"
                      "<u>Your Version:</u><strong> %2</strong><br/>"
                      "<h3>Changelog</h3>")
                       .arg(QString::fromStdString(info.new_shortrev))
                       .arg(QString::fromStdString(Common::GetRioRevStr())));
    label->setTextFormat(Qt::RichText);

    auto* changelog = new QTextEdit;
    changelog->setHtml(QString::fromStdString(changes));
    changelog->setReadOnly(true);

    auto* buttons = new QDialogButtonBox;
    auto* projectrio =
        buttons->addButton(tr("Go to Project Rio website"), QDialogButtonBox::AcceptRole);
    connect(projectrio, &QPushButton::clicked, this, []() {
      QDesktopServices::openUrl(QUrl(QStringLiteral("https://www.projectrio.online/")));
    });

    auto* layout = new QVBoxLayout;
    layout->addWidget(label);
    layout->addWidget(changelog);
    layout->addWidget(buttons);
    dialog->setLayout(layout);
    SetQWidgetWindowDecorations(dialog);
    dialog->resize(500, 600);
    changelog->setMinimumHeight(350);
    return dialog->exec();
  });
}

void Updater::OnUpdateAvailable(const NewVersionInformation& info)
{
  const std::string changes = MarkDownToRichText(info.changelog_html);

  // Without an updater binary or a release asset for this platform we can only point the user at
  // the download page.
  if (info.package_url.empty() || !AutoUpdateChecker::SystemSupportsAutoUpdates())
  {
    ShowDownloadPrompt(info, changes);
    return;
  }

  bool later = false;

  std::optional<int> choice = RunOnObject(m_parent, [&] {
    QDialog* dialog = new QDialog(m_parent);
    dialog->setWindowTitle(tr("Update available"));
    dialog->setWindowFlags(dialog->windowFlags() & ~Qt::WindowContextHelpButtonHint);

    auto* label =
        new QLabel(tr("<h2>A new version of Rio is available!</h2>"
                      "<u>New Version:</u><strong> %1</strong><br/>"
                      "<u>Your Version:</u><strong> %2</strong><br/>"
                      "<br/>Would you like to update now?"
                      "<h3>Changelog</h3>")
                       .arg(QString::fromStdString(info.new_shortrev))
                       .arg(QString::fromStdString(Common::GetRioRevStr())));
    label->setTextFormat(Qt::RichText);

    auto* changelog = new QTextEdit;
    changelog->setHtml(QString::fromStdString(changes));
    changelog->setReadOnly(true);
    changelog->setMinimumHeight(350);

    auto* update_later_check = new QCheckBox(tr("Update after closing Rio"));
    connect(update_later_check, &QCheckBox::toggled, [&](bool checked) { later = checked; });

    auto* buttons = new QDialogButtonBox;
    auto* never_btn =
        buttons->addButton(tr("Never Auto-Update"), QDialogButtonBox::DestructiveRole);
    buttons->addButton(tr("Remind Me Later"), QDialogButtonBox::RejectRole);
    buttons->addButton(tr("Install Update"), QDialogButtonBox::AcceptRole);

    connect(never_btn, &QPushButton::clicked, [dialog] {
      Settings::Instance().SetAutoUpdateTrack(QString{});
      // Write it out now so "never" sticks even if Rio doesn't get to shut down cleanly.
      Config::Save();
      dialog->reject();
    });
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);

    auto* layout = new QVBoxLayout;
    layout->addWidget(label);
    layout->addWidget(changelog);
    layout->addWidget(update_later_check);
    layout->addWidget(buttons);
    dialog->setLayout(layout);
    SetQWidgetWindowDecorations(dialog);
    dialog->resize(500, 600);

    return dialog->exec();
  });

  if (!choice || *choice != QDialog::Accepted)
    return;

  // Stay open if the updater didn't start, or Rio would close with nothing updated.
  if (!TriggerUpdate(info, later ? AutoUpdateChecker::RestartMode::NO_RESTART_AFTER_UPDATE :
                                   AutoUpdateChecker::RestartMode::RESTART_AFTER_UPDATE))
  {
    return;
  }

  // The updater waits for us to exit before it touches any files.
  if (!later)
  {
    RunOnObject(m_parent, [this] {
      m_parent->close();
      return 0;
    });
  }
}
