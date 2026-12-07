// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_FILE_PICKER_H
#define VDREAM_FILE_PICKER_H

#include <QString>

class QWidget;

/* The folder / file choosers of the program. The desktop uses the system's dialogs; Android uses the
 * in-app browser that hands back real paths (see StorageBrowser). An empty string means "cancelled". */
namespace FilePicker
{
QString Folder(QWidget* parent, const QString& title, const QString& start = QString());
/* `filter` is a QFileDialog filter: "Games (*.bin *.chd);;All files (*)". */
QString File(QWidget* parent, const QString& title, const QString& start = QString(),
			 const QString& filter = QString());
/* Where to write a file. Android has no "save as" browser: the folder is chosen and the name is the suggestion. */
QString Save(QWidget* parent, const QString& title, const QString& suggested, const QString& filter = QString());
} // namespace FilePicker

#endif
