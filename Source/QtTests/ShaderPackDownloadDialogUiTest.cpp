// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <QAbstractItemView>
#include <QDialog>
#include <QHeaderView>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QTableWidget>

#include <gtest/gtest.h>

#include "ui_ShaderPackDownloadDialog.h"

namespace
{
QWidget* NextTabFocusWidget(QWidget* widget)
{
  QWidget* next = widget;
  do
  {
    next = next->nextInFocusChain();
  } while (!(next->focusPolicy() & Qt::TabFocus));
  return next;
}
}  // namespace

TEST(ShaderPackDownloadDialogUiTest, FormOwnsShaderPackDownloaderStructure)
{
  QDialog dialog;
  Ui::ShaderPackDownloadDialog ui;
  ui.setupUi(&dialog);

  EXPECT_EQ(dialog.windowTitle(), QStringLiteral("Download Shader Packs"));
  ASSERT_EQ(ui.rootLayout->count(), 5);
  EXPECT_EQ(ui.rootLayout->itemAt(0)->widget(), ui.introLabel);
  EXPECT_EQ(ui.rootLayout->itemAt(1)->widget(), ui.packsTable);
  EXPECT_EQ(ui.rootLayout->itemAt(2)->widget(), ui.noteLabel);
  EXPECT_EQ(ui.rootLayout->itemAt(3)->widget(), ui.statusLabel);
  EXPECT_EQ(ui.rootLayout->itemAt(4)->layout(), ui.buttonLayout);

  EXPECT_TRUE(ui.introLabel->wordWrap());
  EXPECT_TRUE(ui.noteLabel->wordWrap());
  EXPECT_TRUE(ui.statusLabel->wordWrap());

  EXPECT_EQ(ui.packsTable->selectionMode(), QAbstractItemView::SelectionMode::NoSelection);
  EXPECT_EQ(ui.packsTable->editTriggers(), QAbstractItemView::EditTrigger::NoEditTriggers);
  EXPECT_FALSE(ui.packsTable->verticalHeader()->isVisible());
  EXPECT_TRUE(ui.packsTable->horizontalHeader()->stretchLastSection());
  ASSERT_EQ(ui.packsTable->columnCount(), 4);
  EXPECT_EQ(ui.packsTable->horizontalHeaderItem(0)->text(), QStringLiteral("Pack"));
  EXPECT_EQ(ui.packsTable->horizontalHeaderItem(1)->text(), QStringLiteral("Description"));
  EXPECT_EQ(ui.packsTable->horizontalHeaderItem(2)->text(), QStringLiteral("Licence"));
  EXPECT_EQ(ui.packsTable->horizontalHeaderItem(3)->text(), QStringLiteral("Status"));

  EXPECT_TRUE(ui.installButton->isDefault());
  EXPECT_FALSE(ui.uninstallButton->autoDefault());
  EXPECT_FALSE(ui.closeButton->autoDefault());

  EXPECT_EQ(NextTabFocusWidget(ui.packsTable), ui.installButton);
  EXPECT_EQ(NextTabFocusWidget(ui.installButton), ui.uninstallButton);
  EXPECT_EQ(NextTabFocusWidget(ui.uninstallButton), ui.closeButton);
}
