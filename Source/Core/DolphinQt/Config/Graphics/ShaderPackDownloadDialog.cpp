// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DolphinQt/Config/Graphics/ShaderPackDownloadDialog.h"

#include <algorithm>
#include <utility>

#include <QHeaderView>
#include <QMetaObject>
#include <QProgressBar>
#include <QPushButton>
#include <QStringList>
#include <QTableWidget>
#include <QTableWidgetItem>

#include "Common/Assert.h"
#include "Common/FileUtil.h"
#include "Common/HttpRequest.h"

#include "DolphinQt/QtUtils/ModalMessageBox.h"

#include "ui_ShaderPackDownloadDialog.h"

namespace
{
enum Column
{
  COLUMN_PACK = 0,
  COLUMN_DESCRIPTION,
  COLUMN_LICENSE,
  COLUMN_STATUS,
};
}  // namespace

ShaderPackDownloadDialog::ShaderPackDownloadDialog(QWidget* parent)
    : QDialog(parent), m_ui(std::make_unique<Ui::ShaderPackDownloadDialog>()),
      m_shaders_root(File::GetUserPath(D_SHADERS_IDX))
{
  m_ui->setupUi(this);
  m_ui->packsTable->horizontalHeader()->setSectionResizeMode(COLUMN_DESCRIPTION,
                                                             QHeaderView::Stretch);

  connect(m_ui->installButton, &QPushButton::clicked, this,
          &ShaderPackDownloadDialog::OnInstallClicked);
  connect(m_ui->uninstallButton, &QPushButton::clicked, this,
          &ShaderPackDownloadDialog::OnUninstallClicked);
  connect(m_ui->closeButton, &QPushButton::clicked, this,
          &ShaderPackDownloadDialog::OnCloseClicked);

  PopulateTable();
  RefreshStatuses();

  // Look up the latest versions in the background; statuses update when it finishes.
  m_ui->progressBar->setVisible(false);
  std::vector<std::string> all_ids;
  for (const VideoCommon::ShaderPackSource& pack : VideoCommon::GetShaderPackSources())
    all_ids.push_back(pack.id);
  StartWorker(Mode::Resolve, std::move(all_ids));
}

ShaderPackDownloadDialog::~ShaderPackDownloadDialog()
{
  ASSERT(!m_worker);
}

void ShaderPackDownloadDialog::done(int r)
{
  CancelWorker();
  QDialog::done(r);
}

void ShaderPackDownloadDialog::PopulateTable()
{
  const auto& packs = VideoCommon::GetShaderPackSources();
  m_ui->packsTable->setRowCount(static_cast<int>(packs.size()));
  int row = 0;
  for (const VideoCommon::ShaderPackSource& pack : packs)
  {
    auto* name = new QTableWidgetItem(QString::fromStdString(pack.display_name));
    name->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
    name->setCheckState(Qt::Unchecked);
    name->setData(Qt::UserRole, QString::fromStdString(pack.id));
    m_ui->packsTable->setItem(row, COLUMN_PACK, name);
    m_ui->packsTable->setItem(row, COLUMN_DESCRIPTION,
                              new QTableWidgetItem(QString::fromStdString(pack.description)));
    m_ui->packsTable->setItem(row, COLUMN_LICENSE,
                              new QTableWidgetItem(QString::fromStdString(pack.license)));
    m_ui->packsTable->setItem(row, COLUMN_STATUS, new QTableWidgetItem(tr("Checking...")));
    ++row;
  }
  m_ui->packsTable->resizeColumnsToContents();
}

void ShaderPackDownloadDialog::RefreshStatuses()
{
  for (int row = 0; row < m_ui->packsTable->rowCount(); ++row)
  {
    QTableWidgetItem* name = m_ui->packsTable->item(row, COLUMN_PACK);
    const std::string id = name->data(Qt::UserRole).toString().toStdString();
    const VideoCommon::ShaderPackSource* source = VideoCommon::FindShaderPackSource(id);
    const std::optional<VideoCommon::InstalledShaderPack> installed =
        VideoCommon::ReadShaderPackMarker(m_shaders_root, id);
    const bool legacy = !installed.has_value() && source != nullptr &&
                        VideoCommon::HasLegacyShaderPackInstall(*source, m_shaders_root);
    const auto resolved = m_resolved.find(id);

    QString text;
    bool check = false;
    // Install writes a marker with an empty version when extraction aborted part-way.
    const bool incomplete = installed.has_value() && installed->version.empty();
    if (incomplete)
    {
      text = tr("Installed (incomplete, reinstall recommended)");
      check = true;
    }
    else if (legacy)
    {
      text = tr("Installed (unknown version, update recommended)");
      check = true;
    }
    else if (resolved == m_resolved.end())
    {
      text = installed ? tr("Installed %1 (checking for updates...)")
                             .arg(QString::fromStdString(installed->version)) :
                         tr("Not installed (checking...)");
    }
    else if (!resolved->second.version.has_value())
    {
      text = installed ? tr("Installed %1 (could not check for updates)")
                             .arg(QString::fromStdString(installed->version)) :
                         tr("Not installed (could not check: %1)")
                             .arg(QString::fromStdString(resolved->second.error));
      check = !installed;
    }
    else if (!installed)
    {
      text = tr("Not installed (latest %1)")
                 .arg(QString::fromStdString(resolved->second.version->version));
      check = true;
    }
    else if (installed->version != resolved->second.version->version)
    {
      text = tr("Update available: %1 → %2")
                 .arg(QString::fromStdString(installed->version),
                      QString::fromStdString(resolved->second.version->version));
      check = true;
    }
    else
    {
      text = tr("Installed %1 (up to date)").arg(QString::fromStdString(installed->version));
    }

    m_ui->packsTable->item(row, COLUMN_STATUS)->setText(text);
    if (incomplete || legacy || resolved != m_resolved.end())
      name->setCheckState(check ? Qt::Checked : Qt::Unchecked);
  }
  m_ui->packsTable->resizeColumnToContents(COLUMN_STATUS);
}

std::vector<std::string> ShaderPackDownloadDialog::CheckedIds(bool installed_only) const
{
  std::vector<std::string> ids;
  for (int row = 0; row < m_ui->packsTable->rowCount(); ++row)
  {
    const QTableWidgetItem* name = m_ui->packsTable->item(row, COLUMN_PACK);
    if (name->checkState() != Qt::Checked)
      continue;
    const std::string id = name->data(Qt::UserRole).toString().toStdString();
    if (installed_only && !VideoCommon::ReadShaderPackMarker(m_shaders_root, id).has_value())
      continue;
    ids.push_back(id);
  }
  return ids;
}

void ShaderPackDownloadDialog::OnWorkerStatus(const QString& text)
{
  m_ui->statusLabel->setText(text);
}

void ShaderPackDownloadDialog::OnWorkerProgress(int value, int max)
{
  if (max <= 0)
  {
    if (m_ui->progressBar->minimum() != 0 || m_ui->progressBar->maximum() != 0)
      m_ui->progressBar->setRange(0, 0);
    return;
  }

  if (m_ui->progressBar->minimum() != 0 || m_ui->progressBar->maximum() != max)
    m_ui->progressBar->setRange(0, max);
  m_ui->progressBar->setValue(value);
}

void ShaderPackDownloadDialog::OnWorkerFinished()
{
  if (!m_worker)
    return;

  m_worker->wait();
  const Mode mode = m_worker->GetMode();

  if (mode == Mode::Resolve)
  {
    m_resolved = m_worker->GetResolved();
    m_ui->statusLabel->setText(tr("Select the packs to install or update."));
  }
  else
  {
    QStringList failed;
    bool cancelled = false;
    for (const VideoCommon::ShaderPackInstallResult& result : m_worker->GetResults())
    {
      cancelled |= result.cancelled;
      if (mode == Mode::Install && result.success)
      {
        // Keep m_resolved in sync if the user succeeded after an earlier offline check.
        if (const auto installed = VideoCommon::ReadShaderPackMarker(m_shaders_root, result.id);
            installed.has_value() && !installed->version.empty())
        {
          ResolveOutcome& outcome = m_resolved[result.id];
          if (!outcome.version.has_value())
          {
            outcome.version = VideoCommon::ResolvedShaderPackVersion{
                .version = installed->version,
                .download_url = installed->source_url,
            };
            outcome.error.clear();
          }
        }
      }
      if (!result.success && !result.cancelled)
      {
        const VideoCommon::ShaderPackSource* pack = VideoCommon::FindShaderPackSource(result.id);
        failed.append(QStringLiteral("%1: %2")
                          .arg(pack != nullptr ? QString::fromStdString(pack->display_name) :
                                                 QString::fromStdString(result.id),
                               QString::fromStdString(result.message)));
      }
    }

    if (cancelled)
      m_ui->statusLabel->setText(tr("Cancelled."));
    else if (!failed.isEmpty())
      m_ui->statusLabel->setText(
          tr("Completed with errors: %1").arg(failed.join(QStringLiteral("; "))));
    else
      m_ui->statusLabel->setText(mode == Mode::Install ? tr("Done.") : tr("Uninstalled."));

    if (m_ui->progressBar->maximum() > 0)
      m_ui->progressBar->setValue(m_ui->progressBar->maximum());
  }

  m_worker.reset();
  m_ui->progressBar->setVisible(false);
  RefreshStatuses();
  UpdateEnabled();
}

void ShaderPackDownloadDialog::OnInstallClicked()
{
  if (m_worker)
  {
    CancelWorker();
    return;
  }

  std::vector<std::string> ids = CheckedIds(false);
  if (ids.empty())
  {
    m_ui->statusLabel->setText(tr("Select at least one pack."));
    return;
  }

  const std::vector<std::string> expanded =
      VideoCommon::ExpandShaderPackDependencies(m_shaders_root, ids);
  if (expanded.size() != ids.size())
  {
    QStringList names;
    for (const std::string& id : expanded)
    {
      const VideoCommon::ShaderPackSource* pack = VideoCommon::FindShaderPackSource(id);
      names.append(pack != nullptr ? QString::fromStdString(pack->display_name) :
                                     QString::fromStdString(id));
    }
    m_ui->statusLabel->setText(tr("Installing: %1").arg(names.join(QStringLiteral(", "))));
  }
  StartWorker(Mode::Install, expanded);
}

void ShaderPackDownloadDialog::OnUninstallClicked()
{
  if (m_worker)
    return;

  const std::vector<std::string> ids = CheckedIds(true);
  if (ids.empty())
  {
    m_ui->statusLabel->setText(tr("Select at least one installed pack."));
    return;
  }

  QStringList names;
  for (const std::string& id : ids)
  {
    const VideoCommon::ShaderPackSource* pack = VideoCommon::FindShaderPackSource(id);
    names.append(pack != nullptr ? QString::fromStdString(pack->display_name) :
                                   QString::fromStdString(id));
  }
  QString question =
      tr("Remove the files installed by the following packs?\n\n%1").arg(names.join(QStringLiteral("\n")));

  const auto is_checked = [&ids](const char* id) {
    return std::ranges::find(ids, id) != ids.end();
  };
  if (is_checked("libretro") && !is_checked("retrocrisis") &&
      VideoCommon::ReadShaderPackMarker(m_shaders_root, "retrocrisis").has_value())
  {
    question += tr(
        "\n\nThe RetroCrisis presets require the libretro slang shaders and will stop working.");
  }

  if (ModalMessageBox::question(this, tr("Uninstall Shader Packs"), question) != QMessageBox::Yes)
    return;

  StartWorker(Mode::Uninstall, ids);
}

void ShaderPackDownloadDialog::OnCloseClicked()
{
  CancelWorker();
  done(0);
}

void ShaderPackDownloadDialog::StartWorker(Mode mode, std::vector<std::string> ids)
{
  m_worker = std::make_unique<Worker>(this, mode, m_shaders_root, std::move(ids));
  connect(m_worker.get(), &QThread::finished, this, &ShaderPackDownloadDialog::OnWorkerFinished);
  m_ui->progressBar->setRange(0, 100);
  m_ui->progressBar->setValue(0);
  m_ui->progressBar->setVisible(mode != Mode::Resolve);
  m_worker->start();
  UpdateEnabled();
}

void ShaderPackDownloadDialog::CancelWorker()
{
  if (!m_worker)
    return;

  m_worker->disconnect(this);
  m_worker->RequestCancel();
  m_worker->wait();
  m_worker.reset();
  m_ui->progressBar->setVisible(false);
  m_ui->statusLabel->setText(tr("Cancelled."));
  RefreshStatuses();
  UpdateEnabled();
}

void ShaderPackDownloadDialog::UpdateEnabled()
{
  const bool running = static_cast<bool>(m_worker);
  const bool installing = running && m_worker->GetMode() == Mode::Install;
  m_ui->installButton->setText(installing ? tr("Cancel") : tr("Install"));
  m_ui->installButton->setEnabled(!running || installing);
  m_ui->uninstallButton->setEnabled(!running);
  m_ui->closeButton->setEnabled(!running);
  m_ui->packsTable->setEnabled(!running);
}

ShaderPackDownloadDialog::Worker::Worker(ShaderPackDownloadDialog* dialog, Mode mode,
                                         std::string shaders_root, std::vector<std::string> ids)
    : m_dialog(dialog), m_mode(mode), m_shaders_root(std::move(shaders_root)),
      m_ids(std::move(ids))
{
}

ShaderPackDownloadDialog::Worker::~Worker() = default;

void ShaderPackDownloadDialog::Worker::RequestCancel()
{
  m_cancelled.store(true, std::memory_order_relaxed);
  std::lock_guard lock(m_request_mutex);
  if (m_active_request != nullptr)
    m_active_request->Cancel();
}

void ShaderPackDownloadDialog::Worker::SetActiveRequest(Common::HttpRequest* req)
{
  std::lock_guard lock(m_request_mutex);
  m_active_request = req;
  if (req != nullptr && m_cancelled.load(std::memory_order_relaxed))
    req->Cancel();
}

void ShaderPackDownloadDialog::Worker::PostStatus(const std::string& text)
{
  const QString qtext = QString::fromStdString(text);
  QMetaObject::invokeMethod(
      m_dialog, [dialog = m_dialog, qtext] { dialog->OnWorkerStatus(qtext); },
      Qt::QueuedConnection);
}

void ShaderPackDownloadDialog::Worker::PostProgress(int value, int max)
{
  QMetaObject::invokeMethod(
      m_dialog, [dialog = m_dialog, value, max] { dialog->OnWorkerProgress(value, max); },
      Qt::QueuedConnection);
}

void ShaderPackDownloadDialog::Worker::run()
{
  VideoCommon::ShaderPackCallbacks callbacks{
      .on_status = [this](const std::string& text) { PostStatus(text); },
      .on_progress = [this](int value, int max) { PostProgress(value, max); },
      .is_cancelled = [this] { return IsCancelled(); },
      .on_active_request = [this](Common::HttpRequest* req) { SetActiveRequest(req); },
  };

  switch (m_mode)
  {
  case Mode::Resolve:
    for (const std::string& id : m_ids)
    {
      if (IsCancelled())
        break;
      const VideoCommon::ShaderPackSource* pack = VideoCommon::FindShaderPackSource(id);
      if (pack == nullptr)
        continue;
      ResolveOutcome& outcome = m_resolved[id];
      std::string error;
      outcome.version = VideoCommon::ResolveLatestShaderPack(*pack, &error, &callbacks);
      if (!outcome.version.has_value())
        outcome.error = std::move(error);
      if (IsCancelled())
        break;
    }
    break;

  case Mode::Install:
    m_results = VideoCommon::InstallShaderPacks(m_shaders_root, m_ids, &callbacks);
    break;

  case Mode::Uninstall:
  {
    const int total = static_cast<int>(m_ids.size());
    int done_count = 0;
    for (const std::string& id : m_ids)
    {
      if (IsCancelled())
        break;
      const VideoCommon::ShaderPackSource* pack = VideoCommon::FindShaderPackSource(id);
      if (pack != nullptr)
        PostStatus("Removing " + pack->display_name + "...");
      PostProgress(done_count, total);

      VideoCommon::ShaderPackInstallResult result;
      result.id = id;
      std::string error;
      result.success = VideoCommon::UninstallShaderPack(m_shaders_root, id, &error);
      if (!result.success)
        result.message = std::move(error);
      m_results.push_back(std::move(result));
      ++done_count;
      PostProgress(done_count, total);
    }
    break;
  }
  }
}
