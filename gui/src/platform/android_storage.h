// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_ANDROID_STORAGE_H
#define VDREAM_ANDROID_STORAGE_H

#include <QList>
#include <functional>
#include <QString>

/* Where the games are on an Android device, and the permission to read them. The core and the library read
 * plain paths (fopen, QDir), which Android only allows inside the app's own folder unless the user grants
 * "All files access"; with it the internal storage, an SD card and a USB drive are all ordinary folders
 * under /storage. On other systems every function answers as if everything were allowed, so the callers
 * need no #ifdef. */
namespace AndroidStorage
{
struct Volume
{
	QString label;
	QString path; /* the root folder, without a trailing slash */
};

/* The internal storage first, then every SD card / USB drive that is plugged in. */
QList<Volume> Volumes();

bool HasAllFilesAccess();
/* Opens the system screen where the user allows it (a runtime prompt before Android 11). */
void RequestAllFilesAccess();

/* content://com.android.externalstorage.documents/tree/<volume>:<folder> -> the path of that folder.
 * Anything else comes back as it was. */
QString ToPath(const QString& location);

/* The file another app asked V.Dream to open ("Open with"), once: the activity's intent is emptied when it is
 * taken. Empty when there is none, and on every system but Android. */
QString TakeIntentFile();

/* What the system's file picker answered, as a file the core can open. A document that lives on the storage
 * and can be read becomes its path; one that has none (a cloud drive, an app's own provider) or that this app is
 * not allowed to read is copied into the app's folder first, and `progress` (percent in, false to cancel) is
 * called while that happens. Empty when it failed or was cancelled.
 *
 * `keep` is for a file the settings remember (a BIOS, a cover): its copy stays where it is. Without it the copy is
 * a throw-away one, and only the last of them is kept. */
QString ToLocalFile(const QString& location, const std::function<bool(int)>& progress = nullptr, bool keep = false);

/* A folder or file the system's picker answered with (content://...), as opposed to a path. */
bool IsContent(const QString& location);

/* Asks Android to remember the access to a picked folder or file after the program is closed. */
void KeepAccess(const QString& location);

/* The path of a picked folder when this program can really read it; otherwise the content:// address itself, which
 * ListTree and ToLocalFile read through Android (the drive may not be visible as a path: it was plugged in after the
 * program started, or the system shows it only to the picker). Anything that is not content:// comes back as it was. */
QString Usable(const QString& location);

/* A short readable name of a content:// address, for lists: "AC78-A4AE: emu/roms/VSmile". */
QString DisplayName(const QString& location);

struct Document
{
	QString name; /* with extension */
	QString uri;  /* content://..., what ToLocalFile reads */
	qint64 size = 0;
};

/* The files of a picked folder (and of its subfolders when `recursive`) whose name ends in one of `suffixes`
 * ("bin", "tar.gz"; lower case), listed through Android. `cancelled` is asked between folders. Empty on every
 * system but Android. */
QList<Document> ListTree(const QString& tree, bool recursive, const QStringList& suffixes,
						 const std::function<bool()>& cancelled = nullptr);

/* True when the program can open this path for reading. */
bool CanRead(const QString& path);

/* A few lines that say why a path cannot be used (it is not there, it is not readable, the access to the files is
 * off, which volumes the system shows): for the message the user can send when a drive does not work. */
QString Describe(const QString& path);
} // namespace AndroidStorage

#endif
