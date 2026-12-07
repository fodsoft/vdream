// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

/* vdupdater: the stand-alone face of the updater module.
 *
 *   vdupdater --check              prints the versions; exit code 0 = up to date, 10 = update available, 2 = error
 *   vdupdater --update [--yes]     checks, downloads the package and installs it
 *   vdupdater --apply <file> --wait-pid <pid> [--restart <exe>]
 *                                  (used by V.Dream itself) waits for it to exit, then installs the package
 *   vdupdater                      (no options) opens the window: check, download with a progress bar, install
 *
 * --apply also opens the window when it can, so the person sees the progress; --console keeps it in text.
 */
#include "updater.h"
#ifdef VDUPDATER_WIDGETS
#	include "updater_window.h"
#	include <QApplication>
#	include <QIcon>
#endif
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <cstdio>
#ifdef Q_OS_WIN
#	include <windows.h>
#else
#	include <signal.h>
#	include <unistd.h>
#endif

static bool ProcessAlive(qint64 pid)
{
#ifdef Q_OS_WIN
	HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));

	if (!h)
		return false;
	const bool alive = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
	CloseHandle(h);
	return alive;
#else
	return kill(static_cast<pid_t>(pid), 0) == 0;
#endif
}

#ifdef VDUPDATER_WIDGETS
static int RunWindow(int argc, char** argv)
{
	QApplication app(argc, argv);

	QApplication::setApplicationName("V.Dream updater");
	app.setWindowIcon(QIcon(QCoreApplication::applicationDirPath() + "/assets/desktop/icon/vdupdater.ico"));

	const QStringList args = app.arguments();
	UpdaterWindow::Job job;

	for (int i = 1; i + 1 < args.size(); i++)
	{
		if (args[i] == "--apply")
			job.package = args[i + 1];
		else if (args[i] == "--wait-pid")
			job.pid = args[i + 1].toLongLong();
		else if (args[i] == "--restart")
			job.restart = args[i + 1];
	}
	UpdaterWindow window(job);

	window.Start();
	return app.exec();
}

static bool WantsWindow(int argc, char** argv)
{
	for (int i = 1; i < argc; i++)
	{
		const QByteArray a = argv[i];

		if (a == "--check" || a == "--update" || a == "--console" || a == "--help" || a == "-h")
			return false;
	}
#	ifdef Q_OS_UNIX
	/* No display, no window: fall back to the text mode */
	if (qEnvironmentVariableIsEmpty("DISPLAY") && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") &&
		qEnvironmentVariable("QT_QPA_PLATFORM").isEmpty())
		return false;
#	endif
	return true;
}
#endif

int main(int argc, char** argv)
{
#ifdef VDUPDATER_WIDGETS
	if (WantsWindow(argc, argv))
		return RunWindow(argc, argv);
#endif
#if defined(Q_OS_WIN) && defined(VDUPDATER_WIDGETS)
	/* The program is a window program: text mode reuses the console it was started from. */
	if (AttachConsole(ATTACH_PARENT_PROCESS))
	{
		freopen("CONOUT$", "w", stdout);
		freopen("CONOUT$", "w", stderr);
	}
#endif
	QCoreApplication app(argc, argv);
	QTextStream out(stdout), err(stderr);
	const QStringList args = app.arguments();

	auto value = [&args](const QString& name) -> QString
	{
		const int i = args.indexOf(name);
		return (i >= 0 && i + 1 < args.size()) ? args.at(i + 1) : QString();
	};

	if (args.contains("--apply"))
	{
		const QString package = value("--apply");
		const qint64 pid   = value("--wait-pid").toLongLong();
		QString error;

		for (int i = 0; pid > 0 && ProcessAlive(pid) && i < 300; i++) /* up to 30 s */
			QThread::msleep(100);
		if (!Updater_ApplyPackage(package, QCoreApplication::applicationDirPath(), &error))
		{
			err << "Update failed: " << error << "\n";
			return 2;
		}
		QFile::remove(package);
		Updater_CleanLeftovers(QCoreApplication::applicationDirPath());
		if (!value("--restart").isEmpty())
			QProcess::startDetached(value("--restart"), {});
		return 0;
	}

	Updater updater;
	int code = 0;

	if (!args.contains("--check") && !args.contains("--update"))
	{
		out << "V.Dream updater " << Updater::CurrentVersion() << "\n"
			<< "  vdupdater --check            look for a newer version\n"
			<< "  vdupdater --update [--yes]   download and install it\n";
		return 0;
	}
	QObject::connect(
		&updater, &Updater::CheckFinished, &app,
		[&](const UpdateInfo& info)
		{
			if (!info.ok)
			{
				err << "Could not check for updates: " << info.error << "\n";
				QCoreApplication::exit(2);
				return;
			}
			out << "Installed: " << info.current << "\nLatest:    " << info.latest << "\n";
			if (!info.updateAvailable)
			{
				out << "V.Dream is up to date.\n";
				QCoreApplication::exit(0);
				return;
			}
			out << "A newer version is available: " << info.releasePage << "\n";
			if (!args.contains("--update"))
			{
				QCoreApplication::exit(10);
				return;
			}
			if (!info.assetUrl.isValid())
			{
				err << "The release has no package for this system; download it from the page above.\n";
				QCoreApplication::exit(3);
				return;
			}
			out << "Downloading " << info.assetName << "...\n";
			out.flush();
			updater.Download(info);
		});
	QObject::connect(&updater, &Updater::Progress, &app,
					 [&](qint64 got, qint64 total)
					 {
						 if (total > 0)
							 out << "\r  " << (got * 100 / total) << "%   " << Qt::flush;
					 });
	QObject::connect(&updater, &Updater::DownloadFinished, &app,
					 [&](bool ok, const QString& fileOrError)
					 {
						 out << "\n";
						 if (!ok)
						 {
							 err << "Download failed: " << fileOrError << "\n";
							 QCoreApplication::exit(2);
							 return;
						 }
						 QString error;

						 if (!Updater_ApplyPackage(fileOrError, QCoreApplication::applicationDirPath(), &error))
						 {
							 err << "Install failed: " << error << "\n";
							 QCoreApplication::exit(2);
							 return;
						 }
						 QFile::remove(fileOrError);
						 out << "Updated. Restart V.Dream to use the new version.\n";
						 QCoreApplication::exit(0);
					 });
	QTimer::singleShot(0, &updater, &Updater::Check);
	code = app.exec();
	return code;
}
