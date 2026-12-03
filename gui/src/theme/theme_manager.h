// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_THEME_MANAGER_H
#define VDREAM_THEME_MANAGER_H

#include <QString>

class QWidget;

/*
 * Loads gui/src/theme/theme_light.qss or theme_dark.qss and applies it application-wide.
 * The QSS alone gets V.Dream most of the way to the "Windows Vista Aero"
 * look (translucent blue glass gradients, glossy buttons); on Windows,
 * EnableRealGlassBlur() additionally asks DWM to blur the desktop behind
 * the window itself (DwmEnableBlurBehindWindow), which QSS cannot do on
 * its own. That call is a no-op on Linux/Android/macOS builds.
 */
class ThemeManager
{
  public:
	/* "system" follows the operating system's light/dark setting (and its
	 * changes while the program runs); "light" and "dark" force one. */
	static void ApplyAeroTheme();
	static void SetMode(const QString& mode);
	static bool IsDark();
	static void EnableRealGlassBlur(QWidget* window);

  private:
	static QString LoadStylesheet(const QString& name);
};

#endif // VDREAM_THEME_MANAGER_H
