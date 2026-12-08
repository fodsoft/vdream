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

/* What the system's file picker answered, as a file the core can open. A document that lives on the storage
 * becomes its path; one that has none (a cloud drive, an app's own provider) is copied into the app's folder
 * first, and `progress` (percent in, false to cancel) is called while that happens. Empty when it failed or
 * was cancelled. */
/* The file another app asked V.Dream to open ("Open with"), once: the activity's intent is emptied when it is
 * taken. Empty when there is none, and on every system but Android. */
QString TakeIntentFile();

QString ToLocalFile(const QString& location, const std::function<bool(int)>& progress = nullptr);
} // namespace AndroidStorage

#endif
