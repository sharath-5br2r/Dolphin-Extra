// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <QDialog>

class QCheckBox;
class QComboBox;
class QLabel;
class QSlider;

class ColorCorrectionConfigWindow final : public QDialog
{
  Q_OBJECT

public:
  explicit ColorCorrectionConfigWindow(QWidget* parent);

private:
  void UpdateEnabledState();

  QCheckBox* m_correct_color_space;
  QComboBox* m_game_color_space;
  QSlider* m_game_gamma;
  QLabel* m_game_gamma_value;
  QCheckBox* m_correct_gamma;
  QCheckBox* m_sdr_display_gamma_srgb;
  QSlider* m_sdr_display_custom_gamma;
  QLabel* m_sdr_display_custom_gamma_value;
  QSlider* m_hdr_paper_white_nits;
  QLabel* m_hdr_paper_white_nits_value;
};
