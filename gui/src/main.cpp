// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

/*
 * V.Dream Qt frontend entry point.
 *
 * On purpose, there is no splash screen / loading bar here: the app
 * opens straight to MainWindow.
 */
#include "app_paths.h"
#ifdef VDREAM_HAVE_UPDATER
#	include "updater.h"
#endif
#include <QApplication>
#include <QProcess>
#include <QFile>
#include <QIcon>
#include <QMessageBox>
#include <QTimer>
#include <cstdio>
#ifdef Q_OS_ANDROID
#	include <QJniObject>
#endif
#ifndef VDREAM_VERSION
#	define VDREAM_VERSION "2.0.0"
#endif
#include "launch_options.h"
#include "mainwindow.h"
#include "settings/language.h"
#include "platform/device_orientation.h"
#include "settings/core_settings.h"
#include "settings/settings_manager.h"
#include "theme/theme_manager.h"

extern "C"
{
#include "log.h"
#include "cpuinfo.h"
}

#ifdef Q_OS_ANDROID
/* A home-screen shortcut starts the activity with its command line in this extra. */
static QStringList IntentArguments()
{
	const QJniObject activity = QNativeInterface::QAndroidApplication::context();
	const QJniObject intent =
		activity.isValid() ? activity.callObjectMethod("getIntent", "()Landroid/content/Intent;") : QJniObject();

	if (!intent.isValid())
		return (QStringList());

	const QJniObject key = QJniObject::fromString("vdream_args");
	const QJniObject value =
		intent.callObjectMethod("getStringExtra", "(Ljava/lang/String;)Ljava/lang/String;", key.object<jstring>());

	return (value.isValid() ? QProcess::splitCommand(value.toString()) : QStringList());
}
#endif

int main(int argc, char** argv)
{
	QApplication app(argc, argv);
#ifdef Q_OS_WIN
	/* The Windows package carries Qt's own media backend and not FFmpeg (cmake/VDreamPackageRun.cmake): the
	 * only thing Qt Multimedia does here is play the emulator's audio. Qt would not pick it by itself. */
	{
		const QString plugins = QCoreApplication::applicationDirPath() + "/plugins/multimedia/";

		if (qEnvironmentVariableIsEmpty("QT_MEDIA_BACKEND") && QFile::exists(plugins + "windowsmediaplugin.dll") &&
			!QFile::exists(plugins + "ffmpegmediaplugin.dll"))
			qputenv("QT_MEDIA_BACKEND", "windows");
	}
#endif
	/* Windows takes the icon from the executable's resource; elsewhere the window and the task switcher
	 * get it from here. The same picture is the Android launcher icon (gui/android/res). */
	{
		const QString png = AppPaths::AssetDir() + "/desktop/icon/vdream.ico";

		if (QFile::exists(png))
			app.setWindowIcon(QIcon(png));
	}
	QApplication::setApplicationName("V.Dream");
	QApplication::setOrganizationName("VDream");
	QApplication::setApplicationVersion(VDREAM_VERSION);
	AppPaths::EnsureFolders();
#ifdef VDREAM_HAVE_UPDATER
	Updater_CleanLeftovers(AppPaths::InstallDir());
#endif

	QStringList arguments = app.arguments().mid(1);
#ifdef Q_OS_ANDROID
	if (arguments.isEmpty())
		arguments = IntentArguments();
#endif
	LaunchOptions options;
	QString optionsError;

	if (!LaunchOptions::Parse(arguments, &options, &optionsError))
	{
		fprintf(stderr, "%s\n\n%s\n", optionsError.toUtf8().constData(), LaunchOptions::Usage().toUtf8().constData());
		QMessageBox::critical(nullptr, QObject::tr("V.Dream"), optionsError + "\n\n" + LaunchOptions::Usage());
		return (2);
	}
	if (options.help)
	{
		printf("%s\n", LaunchOptions::Usage().toUtf8().constData());
		return (0);
	}

	Log_Init();
	HostCpu_Detect();
	CoreSettings::Load();
	SettingsManager::Instance().WriteMissingDefaults();
	Language::Install();

	ThemeManager::ApplyAeroTheme();

	DeviceOrientation::ApplySaved();
	MainWindow window;
	ThemeManager::EnableRealGlassBlur(&window);
	window.show();
	if (options.HasGame())
	{
		options.ApplyToCoreSettings();
		QTimer::singleShot(0, &window, [&window, options]() { window.LaunchFromOptions(options); });
	}

	return (app.exec());
}
