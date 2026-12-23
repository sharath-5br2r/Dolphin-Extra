// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <QDialog>
#include <QThread>

#include "VideoCommon/PostProcessing/ShaderPackDownload.h"
#include "VideoCommon/PostProcessing/ShaderPackSource.h"

namespace Common
{
class HttpRequest;
}

namespace Ui
{
class ShaderPackDownloadDialog;
}

// Installs, updates, and removes curated RetroArch slang shader packs into the user Shaders
// folder. All network and filesystem work runs on a cancellable background thread.
class ShaderPackDownloadDialog final : public QDialog
{
  Q_OBJECT

public:
  explicit ShaderPackDownloadDialog(QWidget* parent = nullptr);
  ~ShaderPackDownloadDialog() override;

  // Every exit path (Close button, Escape, window close) passes through done(), ensuring the
  // worker thread is cancelled and joined before the dialog is destroyed.
  void done(int r) override;

private:
  enum class Mode
  {
    Resolve,
    Install,
    Uninstall,
  };

  struct ResolveOutcome
  {
    std::optional<VideoCommon::ResolvedShaderPackVersion> version;
    std::string error;
  };

  class Worker final : public QThread
  {
  public:
    Worker(ShaderPackDownloadDialog* dialog, Mode mode, std::string shaders_root,
           std::vector<std::string> ids);
    ~Worker() override;

    void RequestCancel();
    bool IsCancelled() const { return m_cancelled.load(std::memory_order_relaxed); }

    Mode GetMode() const { return m_mode; }
    const std::map<std::string, ResolveOutcome>& GetResolved() const { return m_resolved; }
    const std::vector<VideoCommon::ShaderPackInstallResult>& GetResults() const
    {
      return m_results;
    }

  protected:
    void run() override;

  private:
    void SetActiveRequest(Common::HttpRequest* req);
    void PostStatus(const std::string& text);
    void PostProgress(int value, int max);

    ShaderPackDownloadDialog* m_dialog;
    Mode m_mode;
    std::string m_shaders_root;
    std::vector<std::string> m_ids;
    std::atomic<bool> m_cancelled{false};
    std::mutex m_request_mutex;
    Common::HttpRequest* m_active_request = nullptr;
    std::map<std::string, ResolveOutcome> m_resolved;
    std::vector<VideoCommon::ShaderPackInstallResult> m_results;
  };

  void PopulateTable();
  void RefreshStatuses();
  std::vector<std::string> CheckedIds(bool installed_only) const;
  void StartWorker(Mode mode, std::vector<std::string> ids);
  void CancelWorker();
  void UpdateEnabled();

  void OnWorkerStatus(const QString& text);
  void OnWorkerProgress(int value, int max);
  void OnWorkerFinished();
  void OnInstallClicked();
  void OnUninstallClicked();
  void OnCloseClicked();

  std::unique_ptr<Ui::ShaderPackDownloadDialog> m_ui;
  std::string m_shaders_root;
  std::unique_ptr<Worker> m_worker;
  std::map<std::string, ResolveOutcome> m_resolved;
};
