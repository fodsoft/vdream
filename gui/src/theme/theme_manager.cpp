// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "theme_manager.h"
#include <QApplication>
#include <QFile>
#include <QTextStream>
#include <QWidget>
#include <QDir>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QStyleHints>
#include "settings/settings_manager.h"
#include "platform/mobile.h"

#ifdef Q_OS_WIN
#	include <dwmapi.h>
#	include <windows.h>
#	pragma comment(lib, "dwmapi.lib")
#endif

QString ThemeManager::LoadStylesheet(const QString& name)
{
	/* Looked up relative to the executable so both the "installed" layout
	 * and running straight from the build directory work without extra
	 * setup. */
	QStringList candidates = {
		QCoreApplication::applicationDirPath() + "/theme/" + name,
		QCoreApplication::applicationDirPath() + "/../gui/src/theme/" + name,
		":/theme/" + name /* Qt resource fallback, see resources.qrc */
	};

	for (const QString& path : candidates)
	{
		QFile file(path);
		if (file.exists() && file.open(QIODevice::ReadOnly | QIODevice::Text))
		{
			QTextStream stream(&file);
			return (stream.readAll());
		}
	}
	return (QString());
}

static QString s_mode = "system";

bool ThemeManager::IsDark()
{
	if (s_mode == "dark")
		return (true);
	if (s_mode == "light")
		return (false);
	return (QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark);
}

void ThemeManager::SetMode(const QString& mode)
{
	s_mode = (mode == "light" || mode == "dark") ? mode : QString("system");
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
	/* native parts (title bars, message boxes, scroll corners) follow too */
	QGuiApplication::styleHints()->setColorScheme(s_mode == "dark"	  ? Qt::ColorScheme::Dark
												  : s_mode == "light" ? Qt::ColorScheme::Light
																	  : Qt::ColorScheme::Unknown);
#endif
#ifdef VDREAM_MOBILE_UI
	/* the phone has its own look: Fusion, the theme's palette, and a sheet of big touch targets */
	Mobile::ApplyAppStyle();
	qApp->setStyleSheet(Mobile::Stylesheet());
	Mobile::SystemBars();
#else
	qApp->setStyleSheet(LoadStylesheet(IsDark() ? "theme_dark.qss" : "theme_light.qss"));
#endif
}

void ThemeManager::ApplyAeroTheme()
{
	static bool connected = false;

	if (!connected)
	{
		connected = true;
		QObject::connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, qApp,
						 []() { SetMode(SettingsManager::Instance().ThemeMode()); });
	}
	SetMode(SettingsManager::Instance().ThemeMode());
}

void ThemeManager::EnableRealGlassBlur(QWidget* window)
{
#ifdef Q_OS_WIN
	if (!window)
	{
		return;
	}
	HWND hwnd = reinterpret_cast<HWND>(window->winId());

	DWM_BLURBEHIND blurBehind = {};
	blurBehind.dwFlags		  = DWM_BB_ENABLE;
	blurBehind.fEnable		  = TRUE;
	blurBehind.hRgnBlur		  = nullptr;
	DwmEnableBlurBehindWindow(hwnd, &blurBehind);
#else
	(void)window; /* Real compositor blur-behind is a Windows DWM-specific
				   * API; Linux/Android/macOS rely on the QSS translucent
				   * gradients alone for the Aero look. */
#endif
}
