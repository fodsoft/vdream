// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_UPDATER_H
#define VDREAM_UPDATER_H

#include <QObject>
#include <functional>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;

/*
 * The updater: a module of its own, like the core, the debugger and the GUI.
 * The same code is used by the graphical window (Tools > Check for Updates,
 * and the optional check at start-up) and by the stand-alone `vdupdater`
 * program, so it works with or without the interface.
 *
 * Versions have three numbers, major.minor.patch. The website may answer
 * "2.0": a missing number counts as 0, so that is 2.0.0.
 *
 * The newest version is asked of the website; if it is newer than the one
 * running, the release with that version is looked up on the GitHub releases
 * of fodsoft/vdream and the package for this system is downloaded from it.
 */
struct UpdateInfo
{
	bool ok      = false; /* the question could be answered */
	QString error;				   /* why not */
	QString current;			   /* "2.0.0" */
	QString latest;				   /* the newest, normalised to three numbers */
	bool updateAvailable  = false;
	QString releaseNotes;		   /* body of the GitHub release, if it was reachable */
	QString releasePage;		   /* html page of the release */
	QString assetName;			   /* the package for this system, if the release has one */
	QUrl assetUrl;
	qint64 assetSize = 0;
	QUrl checksumUrl;			   /* SHA256SUMS.txt of the release, to check the download against */
};

class Updater : public QObject
{
	Q_OBJECT

  public:
	explicit Updater(QObject* parent = nullptr);

	/* The version this program was built as. */
	static QString CurrentVersion();

	/* "2" -> {2,0,0}; "2.0" -> {2,0,0}; "v2.1.3-beta" -> {2,1,3}. false if there are no digits. */
	static bool ParseVersion(const QString& text, int out[3]);
	static QString Normalise(const QString& text); /* "2.0" -> "2.0.0", "" if unparsable */
	/* <0 if a is older than b, 0 if equal, >0 if newer. Unparsable counts as 0.0.0. */
	static int Compare(const QString& a, const QString& b);

	/* The addresses used; both can be changed in vdream.ini ([Updates] VersionUrl, ReleasesApi). */
	static QStringList VersionUrls();
	static QString ReleasesApiUrl();

	/* Asks the website, then GitHub. Emits CheckFinished once. */
	void Check();
	/* Downloads the package of `info` to the temporary folder. Emits Progress and DownloadFinished. */
	void Download(const UpdateInfo& info);
	/* Starts the stand-alone updater on `package` and returns true; the caller must then quit
	 * so that the files can be replaced. */
	static bool LaunchInstaller(const QString& package, bool restartAfter);

	/* What the system needs, to pick a package: "windows", "linux", "macos", "android". */
	static QString PlatformKeyword();

  signals:
	void CheckFinished(const UpdateInfo& info);
	void Progress(qint64 received, qint64 total);
	void DownloadFinished(bool ok, const QString& fileOrError);

  private:
	void AskVersion(int urlIndex);
	void AskRelease(UpdateInfo info);
	void VerifyDownload(const UpdateInfo& info, const QString& file);
	QNetworkReply* Get(const QUrl& url, const QByteArray& accept = QByteArray());

	QNetworkAccessManager* m_net;
};

/* Replaces the installation with the files of `package` (a .zip/.tar.gz/.7z archive into a portable copy;
 * an installer is run, with the elevation it asks for, and waited for). Used by the stand-alone updater
 * after the program has exited. */
bool Updater_ApplyPackage(const QString& package, const QString& installDir, QString* error,
						  const std::function<void(int percent)>& progress = {});

/* Deletes the *.old files an update leaves behind (a running program cannot be overwritten on Windows,
 * so it is moved aside first). */
void Updater_CleanLeftovers(const QString& installDir);

#endif
