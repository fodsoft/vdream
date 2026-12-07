// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "updater.h"
#include "app_paths.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>
#include <functional>

#ifdef Q_OS_WIN
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	include <windows.h>
#	include <shellapi.h>
#	include <string>
#endif

#ifdef VDREAM_HAVE_ARCHIVE
#	include <archive.h>
#	include <archive_entry.h>
#endif

#ifndef VDREAM_VERSION
#	define VDREAM_VERSION "2.0.0"
#endif

namespace
{
QSettings& Ini()
{
	static QSettings s(QDir::cleanPath(AppPaths::DataDir() + "/vdream.ini"), QSettings::IniFormat);
	return s;
}

/* "x64", "arm64" or "x86" when a package name says which processor it is for. */
QString ArchOf(const QString& name)
{
	if (name.contains("arm64") || name.contains("aarch64"))
		return QStringLiteral("arm64");
	if (name.contains("x64") || name.contains("x86_64") || name.contains("amd64"))
		return QStringLiteral("x64");
	if (name.contains("x86") || name.contains("i386"))
		return QStringLiteral("x86");
	return QString();
}

QString HostArch()
{
	const QString arch = QSysInfo::currentCpuArchitecture().toLower();

	if (arch.contains("arm64") || arch.contains("aarch64"))
		return QStringLiteral("arm64");
	if (arch.contains("x86_64") || arch.contains("amd64"))
		return QStringLiteral("x64");
	return QStringLiteral("x86");
}
} // namespace

Updater::Updater(QObject* parent) : QObject(parent), m_net(new QNetworkAccessManager(this))
{
	m_net->setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
}

QString Updater::CurrentVersion()
{
	return Normalise(QStringLiteral(VDREAM_VERSION));
}

bool Updater::ParseVersion(const QString& text, int out[3])
{
	static const QRegularExpression re(R"((\d+)(?:\.(\d+))?(?:\.(\d+))?)");
	const QRegularExpressionMatch m = re.match(text);

	out[0] = out[1] = out[2] = 0;
	if (!m.hasMatch())
		return false;
	for (int i = 0; i < 3; i++)
		out[i] = m.captured(i + 1).toInt(); /* an absent group is empty: 0 */
	return true;
}

QString Updater::Normalise(const QString& text)
{
	int v[3];

	if (!ParseVersion(text, v))
		return QString();
	return QStringLiteral("%1.%2.%3").arg(v[0]).arg(v[1]).arg(v[2]);
}

int Updater::Compare(const QString& a, const QString& b)
{
	int x[3], y[3];

	ParseVersion(a, x);
	ParseVersion(b, y);
	for (int i = 0; i < 3; i++)
		if (x[i] != y[i])
			return x[i] < y[i] ? -1 : 1;
	return 0;
}

QStringList Updater::VersionUrls()
{
	const QString custom = Ini().value("Updates/VersionUrl").toString();
	QStringList urls;

	if (!custom.isEmpty())
		urls << custom;
	/* The address the site is documented under, then the other form it is also reachable by. */
	urls << QStringLiteral("https://resources.fodsoft.com/check-version/vdream-latest")
		 << QStringLiteral("https://resources.fodsoft.com/current-version/vdream-latest");
	return urls;
}

QString Updater::ReleasesApiUrl()
{
	return Ini().value("Updates/ReleasesApi", "https://api.github.com/repos/fodsoft/vdream/releases/latest").toString();
}

QString Updater::PlatformKeyword()
{
#if defined(Q_OS_ANDROID)
	return "android";
#elif defined(Q_OS_WIN)
	return "windows";
#elif defined(Q_OS_MACOS)
	return "macos";
#else
	return "linux";
#endif
}

QNetworkReply* Updater::Get(const QUrl& url, const QByteArray& accept)
{
	QNetworkRequest req(url);

	req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("VDream-Updater/%1").arg(CurrentVersion()));
	if (!accept.isEmpty())
		req.setRawHeader("Accept", accept);
	req.setTransferTimeout(15000);
	return m_net->get(req);
}

void Updater::Check()
{
	AskVersion(0);
}

/* The website's answer is a version, possibly with a missing last number ("2.0"), possibly
 * wrapped in JSON. Whatever the format, the first version-looking number is taken. */
void Updater::AskVersion(int urlIndex)
{
	const QStringList urls = VersionUrls();

	if (urlIndex >= urls.size())
	{
		UpdateInfo info;

		info.current = CurrentVersion();
		info.error	 = tr("The version server could not be reached.");
		emit CheckFinished(info);
		return;
	}
	QNetworkReply* reply = Get(QUrl(urls.at(urlIndex)));

	connect(reply, &QNetworkReply::finished, this,
			[this, reply, urlIndex]()
			{
				const QByteArray body = reply->readAll().left(4096);
				const bool ok    = reply->error() == QNetworkReply::NoError;

				reply->deleteLater();
				const QString version = ok ? Normalise(QString::fromUtf8(body)) : QString();

				if (version.isEmpty())
				{
					AskVersion(urlIndex + 1);
					return;
				}
				UpdateInfo info;

				info.ok     = true;
				info.current   = CurrentVersion();
				info.latest    = version;
				info.updateAvailable = Compare(info.current, version) < 0;
				if (!info.updateAvailable)
				{
					emit CheckFinished(info);
					return;
				}
				AskRelease(info);
			});
}

/* The release (notes and packages) on GitHub. If GitHub does not answer the update is still
 * reported, with a link to the releases page instead of a package. */
void Updater::AskRelease(UpdateInfo info)
{
	QNetworkReply* reply = Get(QUrl(ReleasesApiUrl()), "application/vnd.github+json");

	connect(reply, &QNetworkReply::finished, this,
			[this, reply, info]() mutable
			{
				const QByteArray body = reply->readAll();
				const bool ok    = reply->error() == QNetworkReply::NoError;

				reply->deleteLater();
				info.releasePage = QStringLiteral("https://github.com/fodsoft/vdream/releases");
				if (ok)
				{
					const QJsonObject release = QJsonDocument::fromJson(body).object();
					const QString tag    = release.value("tag_name").toString();

					info.releaseNotes = release.value("body").toString();
					if (!release.value("html_url").toString().isEmpty())
						info.releasePage = release.value("html_url").toString();
					/* The site said which version is current; GitHub's latest release may lag behind. */
					if (!tag.isEmpty() && Compare(Normalise(tag), info.latest) != 0)
						info.releaseNotes.clear();
					else
					{
						const QString keyword = PlatformKeyword();
						int best			  = -1;
						const bool portable	  = AppPaths::IsPortable();

						for (const QJsonValue& v : release.value("assets").toArray())
						{
							const QJsonObject a = v.toObject();
							const QString name	= a.value("name").toString().toLower();
							const QUrl url		= QUrl(a.value("browser_download_url").toString());
							int score			= 0;

							if (name == "sha256sums.txt")
							{
								info.checksumUrl = url;
								continue;
							}
							if (!name.contains(keyword) && !(keyword == "windows" && name.contains("win")))
								continue;
							score += 10;
							/* the processor: a package for another one is worse than none */
							const QString packageArch = ArchOf(name);

							if (!packageArch.isEmpty())
								score += packageArch == HostArch() ? 5 : -40;
							/* an installed copy updates through the installer (it asks for the rights the
							 * program folder needs); a portable one by unpacking its own kind of package */
							const bool installer = name.endsWith(".exe") || name.endsWith(".msi") || name.endsWith(".appimage");
							const bool archive	 = name.endsWith(".zip") || name.endsWith(".tar.gz") || name.endsWith(".7z");

							if (keyword == "windows")
							{
								if (portable)
									score += archive && name.contains("portable") ? 8 : (installer ? 1 : 0);
								else
									score += installer ? 8 : -10;
							}
							else
								score += installer ? 3 : (archive ? 2 : 0);
							if (name.contains("core"))
								score -= 30; /* the core alone, without the interface */
							if (name.contains("debug") || name.contains("symbols") || name.endsWith(".sha256") ||
							name.endsWith(".flatpak"))
								score -= 20;
							if (score > best)
							{
								best		   = score;
								info.assetName = a.value("name").toString();
								info.assetUrl  = url;
								info.assetSize = static_cast<qint64>(a.value("size").toDouble());
							}
						}
					}
				}
				emit CheckFinished(info);
			});
}

void Updater::Download(const UpdateInfo& info)
{
	if (!info.assetUrl.isValid())
	{
		emit DownloadFinished(false, tr("This release has no package for this system."));
		return;
	}
	const QString folder = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/vdream-update";
	const QString target = folder + "/" + QFileInfo(info.assetName).fileName();

	QDir().mkpath(folder);

	QFile* file = new QFile(target, this);

	if (!file->open(QIODevice::WriteOnly | QIODevice::Truncate))
	{
		emit DownloadFinished(false, tr("Cannot write to %1").arg(target));
		file->deleteLater();
		return;
	}
	QNetworkReply* reply = Get(info.assetUrl);

	connect(reply, &QNetworkReply::readyRead, file, [reply, file]() { file->write(reply->readAll()); });
	connect(reply, &QNetworkReply::downloadProgress, this, &Updater::Progress);
	connect(reply, &QNetworkReply::finished, this,
			[this, reply, file, target, info = UpdateInfo(info)]()
			{
				file->write(reply->readAll());
				file->close();
				file->deleteLater();
				if (reply->error() != QNetworkReply::NoError)
				{
					QFile::remove(target);
					emit DownloadFinished(false, reply->errorString());
				}
				else if (info.checksumUrl.isValid())
					VerifyDownload(info, target);
				else
					emit DownloadFinished(true, target);
				reply->deleteLater();
			});
}

/* The release publishes SHA256SUMS.txt (the format of `sha256sum`): a package that does not match its
 * line is damaged or not what was published, so it is thrown away instead of installed. A release
 * without the file, or without a line for this package, is taken as it is (the download is over HTTPS). */
void Updater::VerifyDownload(const UpdateInfo& info, const QString& file)
{
	QNetworkReply* reply = Get(info.checksumUrl);

	connect(reply, &QNetworkReply::finished, this,
			[this, reply, info, file]()
			{
				const QByteArray body = reply->readAll();
				const bool ok		  = reply->error() == QNetworkReply::NoError;
				QString expected;

				reply->deleteLater();
				if (ok)
					for (const QByteArray& line : body.split('\n'))
					{
						const QList<QByteArray> parts = line.simplified().split(' ');

						if (parts.size() >= 2 && QString::fromUtf8(parts.last()).remove('*') == info.assetName)
							expected = QString::fromLatin1(parts.first()).toLower();
					}
				if (expected.isEmpty())
				{
					emit DownloadFinished(true, file);
					return;
				}
				QFile package(file);
				QCryptographicHash hash(QCryptographicHash::Sha256);

				if (!package.open(QIODevice::ReadOnly) || !hash.addData(&package))
				{
					emit DownloadFinished(false, tr("The downloaded file could not be checked."));
					return;
				}
				package.close();
				if (QString::fromLatin1(hash.result().toHex()) != expected)
				{
					QFile::remove(file);
					emit DownloadFinished(false, tr("The download does not match its published checksum (SHA-256) and "
													"was discarded. Try again."));
					return;
				}
				emit DownloadFinished(true, file);
			});
}

bool Updater::LaunchInstaller(const QString& package, bool restartAfter)
{
#ifdef Q_OS_WIN
	const QString tool = QCoreApplication::applicationDirPath() + "/vdupdater.exe";
#else
	const QString tool = QCoreApplication::applicationDirPath() + "/vdupdater";
#endif
	QStringList args = {"--apply", package, "--wait-pid", QString::number(QCoreApplication::applicationPid())};

	if (restartAfter)
		args << "--restart" << QCoreApplication::applicationFilePath();
	if (!QFile::exists(tool))
		return false;
	return QProcess::startDetached(tool, args);
}

/* ---- applying a package ---------------------------------------------------- */

#ifdef Q_OS_WIN
/* The Inno Setup installer asks for administrator rights (the program lives in Program Files), which a
 * plain CreateProcess cannot grant: ShellExecute raises the prompt. It is waited for, so the caller knows
 * when to start the new version. */
static bool RunInstaller(const QString& package, QString* error, const std::function<void(int percent)>& progress)
{
	const std::wstring file	  = QDir::toNativeSeparators(package).toStdWString();
	const std::wstring params = L"/SILENT /NOCANCEL /SP- /CLOSEAPPLICATIONS";
	SHELLEXECUTEINFOW info	  = {};

	info.cbSize		  = sizeof(info);
	info.fMask		  = SEE_MASK_NOCLOSEPROCESS;
	info.lpVerb		  = L"open";
	info.lpFile		  = file.c_str();
	info.lpParameters = params.c_str();
	info.nShow		  = SW_SHOWNORMAL;
	if (!ShellExecuteExW(&info) || !info.hProcess)
	{
		if (error)
			*error = QObject::tr("The installer could not be started (was the administrator prompt declined?).");
		return false;
	}
	int percent = 0;

	while (WaitForSingleObject(info.hProcess, 200) == WAIT_TIMEOUT)
	{
		/* the installer shows its own progress; this just keeps the window alive and moving */
		if (progress)
			progress(percent = qMin(95, percent + 1));
		QCoreApplication::processEvents();
	}
	DWORD code = 1;

	GetExitCodeProcess(info.hProcess, &code);
	CloseHandle(info.hProcess);
	if (code != 0)
	{
		if (error)
			*error = QObject::tr("The installer finished with an error (code %1).").arg(code);
		return false;
	}
	if (progress)
		progress(100);
	return true;
}
#endif

void Updater_CleanLeftovers(const QString& installDir)
{
	QDirIterator it(installDir, {QStringLiteral("*.old")}, QDir::Files, QDirIterator::Subdirectories);

	while (it.hasNext())
		QFile::remove(it.next());
}

bool Updater_ApplyPackage(const QString& package, const QString& installDir, QString* error,
						  const std::function<void(int percent)>& progress)
{
	const QString lower = package.toLower();

	if (lower.endsWith(".exe") || lower.endsWith(".msi") || lower.endsWith(".appimage"))
	{
		/* An installer does its own replacing. */
#ifdef Q_OS_WIN
		if (lower.endsWith(".exe"))
			return RunInstaller(package, error, progress);
#endif
		if (lower.endsWith(".appimage"))
			QFile::setPermissions(package, QFile::permissions(package) | QFile::ExeOwner);
		if (!QProcess::startDetached(package, {}))
		{
			if (error)
				*error = QObject::tr("The installer could not be started.");
			return false;
		}
		return true;
	}
	/* An installed copy sits in a folder the user cannot write to (Program Files): unpacking would only fail
	 * half way, so say what to do instead. */
	{
		QFile probe(QDir(installDir).filePath(".vdream_update_test"));

		if (!probe.open(QIODevice::WriteOnly))
		{
			if (error)
				*error = QObject::tr("The program folder is write protected. Update with the installer package "
									 "(vdream-x.y.z-windows-installer.exe) instead of the portable zip.");
			return false;
		}
		probe.remove();
	}
#ifdef VDREAM_HAVE_ARCHIVE
	struct archive* a = archive_read_new();
	struct archive_entry* e;
	const QByteArray path = QFile::encodeName(package);

	archive_read_support_filter_all(a);
	archive_read_support_format_all(a);
	if (archive_read_open_filename(a, path.constData(), 1 << 16) != ARCHIVE_OK)
	{
		if (error)
			*error = QString::fromUtf8(archive_error_string(a));
		archive_read_free(a);
		return false;
	}
	/* A release zip often has one top folder ("vdream-2.1.0/"): strip it when every file shares it. */
	QString top;
	{
		struct archive* probe = archive_read_new();
		bool single     = true;

		archive_read_support_filter_all(probe);
		archive_read_support_format_all(probe);
		if (archive_read_open_filename(probe, path.constData(), 1 << 16) == ARCHIVE_OK)
			while (archive_read_next_header(probe, &e) == ARCHIVE_OK)
			{
				const QString name = QString::fromUtf8(archive_entry_pathname(e));
				const QString first = name.section('/', 0, 0);

				if (!name.contains('/'))
					single = false;
				else if (top.isEmpty())
					top = first;
				else if (top != first)
					single = false;
			}
		archive_read_free(probe);
		if (!single)
			top.clear();
	}
	const qint64 packageSize = qMax<qint64>(1, QFileInfo(package).size());

	while (archive_read_next_header(a, &e) == ARCHIVE_OK)
	{
		QString name = QString::fromUtf8(archive_entry_pathname(e));

		if (progress)
			progress(static_cast<int>(qMin<qint64>(99, archive_filter_bytes(a, -1) * 100 / packageSize)));
		if (!top.isEmpty() && name.startsWith(top + "/"))
			name = name.mid(top.size() + 1);
		/* An archive is not trusted with paths outside the install folder. */
		if (name.isEmpty() || name.startsWith('/') || name.contains("..") || (name.size() > 1 && name[1] == ':'))
			continue;
		const QString dest = QDir(installDir).filePath(name);

		if (archive_entry_filetype(e) == AE_IFDIR)
		{
			QDir().mkpath(dest);
			continue;
		}
		if (archive_entry_filetype(e) != AE_IFREG)
			continue;
		QDir().mkpath(QFileInfo(dest).absolutePath());
		/* vdream.ini, vdcore.ini, covers, roms and saves belong to the user: never overwritten. */
		if (name.endsWith(".ini") && QFile::exists(dest))
			continue;
		/* A running program cannot be overwritten on Windows: move it aside first. */
		if (QFile::exists(dest))
		{
			QFile::remove(dest + ".old");
			QFile::rename(dest, dest + ".old");
		}
		QFile out(dest);

		if (!out.open(QIODevice::WriteOnly))
		{
			if (error)
				*error = QObject::tr("Cannot write %1").arg(dest);
			archive_read_free(a);
			return false;
		}
		const void* buf;
		size_t size;
		la_int64_t offset;

		while (archive_read_data_block(a, &buf, &size, &offset) == ARCHIVE_OK)
			out.write(static_cast<const char*>(buf), static_cast<qint64>(size));
		out.close();
		if (archive_entry_perm(e) & 0100)
			out.setPermissions(out.permissions() | QFile::ExeOwner | QFile::ExeGroup | QFile::ExeOther);
	}
	archive_read_free(a);
	if (progress)
		progress(100);
	return true;
#else
	Q_UNUSED(installDir)
	Q_UNUSED(progress)
	if (error)
		*error = QObject::tr("This build cannot unpack archives.");
	return false;
#endif
}
