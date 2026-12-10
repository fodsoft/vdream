// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_FILE_PICKER_H
#define VDREAM_FILE_PICKER_H

#include <QString>

class QWidget;

/* The folder / file choosers of the program. The desktop uses the system's dialogs; Android uses the
 * Android's own pickers, whose answers are turned into paths the core can open (see AndroidStorage). An
 * empty string means "cancelled". */
namespace FilePicker
{
QString Folder(QWidget* parent, const QString& title, const QString& start = QString());
/* `filter` is a QFileDialog filter: "Games (*.bin *.chd);;All files (*)". */
QString File(QWidget* parent, const QString& title, const QString& start = QString(),
			 const QString& filter = QString());
/* The same, for a file that the settings remember (a BIOS, a cover): on Android a document that cannot be read in
 * place is copied to a folder of the program where it stays, instead of a throw-away copy. */
QString KeptFile(QWidget* parent, const QString& title, const QString& start = QString(),
				 const QString& filter = QString());
/* A location the system handed over (a picked document, or the file another app asked to open) as a file path the
 * program can open. Empty when that was not possible or was cancelled. `keep` is as for KeptFile. */
QString Resolve(QWidget* parent, const QString& location, bool keep = false);
/* Where to write a file. Android has no "save as" browser: the folder is chosen and the name is the suggestion. */
QString Save(QWidget* parent, const QString& title, const QString& suggested, const QString& filter = QString());
} // namespace FilePicker

#endif
