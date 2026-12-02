// Copyright 2016 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DolphinQt/AboutDialog.h"

#include <QLabel>
#include <QtGlobal>
#ifdef HAVE_SDL3
#include <SDL3/SDL_version.h>
#endif

#include "Common/Version.h"

#include "DolphinQt/Resources.h"

#include "ui_AboutDialog.h"

AboutDialog::AboutDialog(QWidget* parent)
    : QDialog(parent), m_ui(std::make_unique<Ui::AboutDialog>())
{
  m_ui->setupUi(this);

  QString branch_str = QString::fromStdString(Common::GetScmBranchStr());
  const int commits_ahead = Common::GetScmCommitsAheadMaster();
  if (commits_ahead > 0)
  {
    branch_str = tr("%1 (%2)").arg(
        branch_str,
        // i18n: A positive number of version control commits made compared to some named branch
        tr("%1 commit(s) ahead of %2").arg(commits_ahead).arg(QStringLiteral("master")));
  }

#ifdef HAVE_SDL3
  const int sdl_version = SDL_GetVersion();
  QString sdl_str = QString::fromStdString("%1.%2.%3")
                        .arg(SDL_VERSIONNUM_MAJOR(sdl_version))
                        .arg(SDL_VERSIONNUM_MINOR(sdl_version))
                        .arg(SDL_VERSIONNUM_MICRO(sdl_version));
#endif

  const QString text =
      QStringLiteral(R"(
<p style='font-size:34pt; font-weight:400;'>Dolphin Extra</p>

<p style='font-size:18pt;'>%VERSION_STRING%</p>

<p style='font-size: small;'>
%BRANCH%<br>
%REVISION%<br><br>
%QT_VERSION%<br>
%SDL_VERSION%
</p>

<p>
Dolphin Extra is an unofficial fork of Dolphin. %CHECK_FOR_UPDATES%: <a href='https://github.com/sharath-5br2r/Dolphin-Extra/releases'>Dolphin Extra releases.</a>
</p>

<p>
%ABOUT_DOLPHIN%
</p>

<p>
%GAMES_YOU_OWN%
</p>

<p>
<a href='https://github.com/dolphin-emu/dolphin/blob/master/COPYING'>License</a> |
<a href='https://github.com/dolphin-emu/dolphin/graphs/contributors'>Dolphin Authors</a> |
<a href='https://dolphin-emu.org/docs/guides/'>Dolphin Support</a>
</p>
<p>
Fork contributions: <a href='https://github.com/JoeysRetroHandhelds/DolphinCS'>DolphinCS</a>,
<a href='https://github.com/Gavin-S-Dev/Better-Wii-Menu-DE'>Better Wii Menu DE</a>,
<a href='https://github.com/gdiazbanuelos/dolphin-cloudsync'>Dolphin CloudSync</a>,
<a href='https://github.com/Project-Plus-Development-Team/Project-Plus-Dolphin'>Project+ Dolphin</a>,
<a href='https://github.com/shiiion/dolphin'>PrimeHack</a>, and
<a href='https://github.com/ilyalissoboi/dolphin'>ilyalissoboi/dolphin</a>.
</p>
<p>
Unofficial fork based on
<a href='https://github.com/dolphin-emu/dolphin'>Dolphin</a>,
<a href='https://github.com/shiiion/dolphin'>PrimeHack</a> (<a href='https://discord.gg/vdssRDg'>Discord</a>), and
<a href='https://github.com/Project-Plus-Development-Team/Project-Plus-Dolphin'>Project+ / CloudSync</a>

)")
          .replace(QStringLiteral("%VERSION_STRING%"),
                   QString::fromUtf8(Common::GetScmDescStr().c_str()))
          .replace(QStringLiteral("%BRANCH%"),
                   // i18n: "Branch" means the version control term, not a literal tree branch.
                   tr("Branch: %1").arg(branch_str))
          .replace(QStringLiteral("%REVISION%"),
                   tr("Revision: %1").arg(QString::fromUtf8(Common::GetScmRevGitStr().c_str())))
          .replace(QStringLiteral("%QT_VERSION%"),
                   tr("Using Qt %1").arg(QStringLiteral(QT_VERSION_STR)))
#ifdef HAVE_SDL3
          .replace(QStringLiteral("%SDL_VERSION%"), tr("Using SDL %1").arg(sdl_str))
#else
          .replace(QStringLiteral("%SDL_VERSION%"), tr("SDL disabled"))
#endif
          .replace(QStringLiteral("%CHECK_FOR_UPDATES%"), tr("Check for updates"))
          .replace(QStringLiteral("%ABOUT_DOLPHIN%"),
                   // i18n: The word "free" in the standard phrase "free and open source"
                   // is "free" as in "freedom" - it refers to certain properties of the
                   // software's license, not the software's price. (It is true that Dolphin
                   // can be downloaded at no cost, but that's not what this message says.)
                   tr("Dolphin is a free and open-source GameCube and Wii emulator."))
          .replace(QStringLiteral("%GAMES_YOU_OWN%"),
                   tr("This software should not be used to play games you do not legally own."))
          .replace(QStringLiteral("%LICENSE%"), tr("License"))
          .replace(QStringLiteral("%AUTHORS%"), tr("Authors"))
          .replace(QStringLiteral("%SUPPORT%"), tr("Support"));

  m_ui->textLabel->setText(text);
  m_ui->copyrightLabel->setText(
      QStringLiteral("<small>%1</small>")
          .arg(
              // i18n: This message uses curly quotes in English. If you want to use curly quotes
              // in your translation, please use the type of curly quotes that's appropriate for
              // your language. If you aren't sure which type is appropriate, see
              // https://en.wikipedia.org/wiki/Quotation_mark#Specific_language_features
              tr("\u00A9 2003-2025+ Dolphin Team. \u201cGameCube\u201d and \u201cWii\u201d are "
                 "trademarks of Nintendo. Dolphin is not affiliated with Nintendo in any way.")));

  m_ui->logoLabel->setPixmap(Resources::GetAppIcon().pixmap(200, 200));
}

AboutDialog::~AboutDialog() = default;
