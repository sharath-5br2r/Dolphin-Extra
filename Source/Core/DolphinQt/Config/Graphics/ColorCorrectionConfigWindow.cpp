// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DolphinQt/Config/Graphics/ColorCorrectionConfigWindow.h"

#include <array>
#include <span>
#include <utility>

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QSlider>
#include <QVBoxLayout>

#include "Core/Config/GraphicsSettings.h"

#include "DolphinQt/Config/Binder/ConfigWidgetBinder.h"

#include "VideoCommon/VideoConfig.h"

namespace
{
QSlider* CreateFloatSlider(float minimum, float maximum, float step)
{
  auto* const slider = new QSlider(Qt::Horizontal);
  slider->setRange(0, ConfigWidget::FloatSliderRange{minimum, maximum, step}.MaximumPosition());
  return slider;
}
}  // namespace

ColorCorrectionConfigWindow::ColorCorrectionConfigWindow(QWidget* parent) : QDialog(parent)
{
  setWindowTitle(tr("Color Correction Configuration"));
  resize(640, 480);

  auto* const color_space_box = new QGroupBox(tr("Color Space"), this);
  auto* const color_space_layout = new QGridLayout(color_space_box);
  m_correct_color_space = new QCheckBox(tr("Correct Color Space"), color_space_box);
  m_game_color_space = new QComboBox(color_space_box);
  color_space_layout->addWidget(m_correct_color_space, 0, 0, 1, 2);
  color_space_layout->addWidget(new QLabel(tr("Game Color Space:"), color_space_box), 1, 0);
  color_space_layout->addWidget(m_game_color_space, 1, 1);
  ConfigWidget::Bind(m_correct_color_space, Config::GFX_CC_CORRECT_COLOR_SPACE);

  const std::array<std::pair<QString, ColorCorrectionRegion>, 3> color_space_options{{
      {tr("NTSC-M (SMPTE 170M)"), ColorCorrectionRegion::SMPTE_NTSCM},
      {tr("NTSC-J (ARIB TR-B9)"), ColorCorrectionRegion::SYSTEMJ_NTSCJ},
      {tr("PAL (EBU)"), ColorCorrectionRegion::EBU_PAL},
  }};
  ConfigWidget::BindMapped(m_game_color_space, Config::GFX_CC_GAME_COLOR_SPACE,
                           std::span<const std::pair<QString, ColorCorrectionRegion>>{
                               color_space_options});

  auto* const gamma_box = new QGroupBox(tr("Gamma"), this);
  auto* const gamma_layout = new QGridLayout(gamma_box);
  m_game_gamma = CreateFloatSlider(Config::GFX_CC_GAME_GAMMA_MIN,
                                   Config::GFX_CC_GAME_GAMMA_MAX, 0.01f);
  m_game_gamma_value = new QLabel(gamma_box);
  gamma_layout->addWidget(new QLabel(tr("Game Gamma:"), gamma_box), 0, 0);
  gamma_layout->addWidget(m_game_gamma, 0, 1);
  gamma_layout->addWidget(m_game_gamma_value, 0, 2);
  const auto game_gamma = ConfigWidget::BindFloat(
      m_game_gamma, Config::GFX_CC_GAME_GAMMA, Config::GFX_CC_GAME_GAMMA_MIN,
      Config::GFX_CC_GAME_GAMMA_MAX, 0.01f);
  ConfigWidget::MirrorFloatValue(m_game_gamma_value, game_gamma, QStringLiteral("%.2f"));

  m_correct_gamma = new QCheckBox(tr("Correct SDR Gamma"), gamma_box);
  m_sdr_display_gamma_srgb = new QCheckBox(tr("Use sRGB SDR Display Gamma"), gamma_box);
  m_sdr_display_custom_gamma =
      CreateFloatSlider(Config::GFX_CC_DISPLAY_GAMMA_MIN, Config::GFX_CC_DISPLAY_GAMMA_MAX,
                        0.01f);
  m_sdr_display_custom_gamma_value = new QLabel(gamma_box);
  gamma_layout->addWidget(m_correct_gamma, 1, 0, 1, 3);
  gamma_layout->addWidget(m_sdr_display_gamma_srgb, 2, 0, 1, 3);
  gamma_layout->addWidget(new QLabel(tr("Custom SDR Display Gamma:"), gamma_box), 3, 0);
  gamma_layout->addWidget(m_sdr_display_custom_gamma, 3, 1);
  gamma_layout->addWidget(m_sdr_display_custom_gamma_value, 3, 2);
  ConfigWidget::Bind(m_correct_gamma, Config::GFX_CC_CORRECT_GAMMA);
  ConfigWidget::Bind(m_sdr_display_gamma_srgb, Config::GFX_CC_SDR_DISPLAY_GAMMA_SRGB);
  const auto display_gamma = ConfigWidget::BindFloat(
      m_sdr_display_custom_gamma, Config::GFX_CC_SDR_DISPLAY_CUSTOM_GAMMA,
      Config::GFX_CC_DISPLAY_GAMMA_MIN, Config::GFX_CC_DISPLAY_GAMMA_MAX, 0.01f);
  ConfigWidget::MirrorFloatValue(m_sdr_display_custom_gamma_value, display_gamma,
                                 QStringLiteral("%.2f"));

  auto* const hdr_box = new QGroupBox(tr("HDR"), this);
  auto* const hdr_layout = new QGridLayout(hdr_box);
  m_hdr_paper_white_nits =
      CreateFloatSlider(Config::GFX_CC_HDR_PAPER_WHITE_NITS_MIN,
                        Config::GFX_CC_HDR_PAPER_WHITE_NITS_MAX, 1.0f);
  m_hdr_paper_white_nits_value = new QLabel(hdr_box);
  hdr_layout->addWidget(new QLabel(tr("HDR Paper White Nits:"), hdr_box), 0, 0);
  hdr_layout->addWidget(m_hdr_paper_white_nits, 0, 1);
  hdr_layout->addWidget(m_hdr_paper_white_nits_value, 0, 2);
  const auto paper_white = ConfigWidget::BindFloat(
      m_hdr_paper_white_nits, Config::GFX_CC_HDR_PAPER_WHITE_NITS,
      Config::GFX_CC_HDR_PAPER_WHITE_NITS_MIN, Config::GFX_CC_HDR_PAPER_WHITE_NITS_MAX, 1.0f);
  ConfigWidget::MirrorFloatValue(m_hdr_paper_white_nits_value, paper_white, QStringLiteral("%.0f"));

  auto* const button_box = new QDialogButtonBox(QDialogButtonBox::Close, this);
  auto* const layout = new QVBoxLayout(this);
  layout->addWidget(color_space_box);
  layout->addWidget(gamma_box);
  layout->addWidget(hdr_box);
  layout->addWidget(button_box);

  connect(m_correct_color_space, &QCheckBox::toggled, this,
          &ColorCorrectionConfigWindow::UpdateEnabledState);
  connect(m_correct_gamma, &QCheckBox::toggled, this,
          &ColorCorrectionConfigWindow::UpdateEnabledState);
  connect(m_sdr_display_gamma_srgb, &QCheckBox::toggled, this,
          &ColorCorrectionConfigWindow::UpdateEnabledState);
  connect(button_box, &QDialogButtonBox::rejected, this, &QDialog::reject);
  UpdateEnabledState();
}

void ColorCorrectionConfigWindow::UpdateEnabledState()
{
  m_game_color_space->setEnabled(m_correct_color_space->isChecked());
  m_sdr_display_gamma_srgb->setEnabled(m_correct_gamma->isChecked());
  m_sdr_display_custom_gamma->setEnabled(m_correct_gamma->isChecked() &&
                                         !m_sdr_display_gamma_srgb->isChecked());
}
