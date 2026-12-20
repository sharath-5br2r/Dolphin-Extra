// Copyright 2026 Project Rio
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DolphinQt/Announcements.h"

#include <optional>

#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QTextEdit>
#include <QVBoxLayout>

#include "DolphinQt/QtUtils/RunOnObject.h"
#include "DolphinQt/QtUtils/SetWindowDecorations.h"
#include "DolphinQt/Updater.h"

Announcements::Announcements(QWidget* parent) : m_parent(parent)
{
  connect(this, &QThread::finished, this, &QObject::deleteLater);
}

void Announcements::run()
{
  CheckForAnnouncements();
}

QString Announcements::BodyToRichText(const std::string& body)
{
  const QString escaped = QString::fromStdString(body).toHtmlEscaped();
  return QString::fromStdString(Updater::MarkDownToRichText(escaped.toStdString()));
}

AnnouncementChecker::Choice Announcements::OnAnnouncement(const Announcement& announcement)
{
  const std::optional<int> result = RunOnObject(m_parent, [&] {
    QDialog* dialog = new QDialog(m_parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Project Rio announcement"));
    dialog->setWindowFlags(dialog->windowFlags() & ~Qt::WindowContextHelpButtonHint);

    auto* label = new QLabel(
        QStringLiteral("<h2>%1</h2>")
            .arg(QString::fromStdString(announcement.title).toHtmlEscaped()));
    label->setTextFormat(Qt::RichText);
    label->setWordWrap(true);

    auto* body = new QTextEdit;
    body->setHtml(BodyToRichText(announcement.body));
    body->setReadOnly(true);
    body->setMinimumHeight(250);

    auto* buttons = new QDialogButtonBox;
    buttons->addButton(tr("Remind Me Later"), QDialogButtonBox::RejectRole);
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

    return dialog->exec();
  });

  // Closing the window with its X counts as "remind me later": only "Got It" dismisses it for good.
  return result && *result == QDialog::Accepted ? Choice::Dismissed : Choice::RemindLater;
}
