// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "licenses_dialog.h"
#include <QDialogButtonBox>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QSplitter>
#include <QTextBrowser>
#include <QVBoxLayout>

namespace
{
struct Component
{
	const char* name;
	const char* license;
	const char* file;
	const char* url;
};

const Component kComponents[] = {
	{ "Qt 6", "LGPL-3.0", "qt", "https://www.qt.io" },
	{ "SDL3", "zlib", "sdl", "https://libsdl.org" },
	{ "cubeb", "ISC", "cubeb", "https://github.com/mozilla/cubeb" },
	{ "Speex", "BSD-3-Clause", "speex", "https://www.speex.org" },
	{ "zlib", "zlib", "zlib", "https://zlib.net" },
	{ "XZ Utils (liblzma)", "0BSD", "xz", "https://tukaani.org/xz" },
	{ "libarchive", "BSD-2-Clause", "libarchive", "https://libarchive.org" },
	{ "libchdr", "BSD-3-Clause", "libchdr", "https://github.com/rtissera/libchdr" },
	{ "rcheevos", "MIT", "rcheevos", "https://github.com/RetroAchievements/rcheevos" },
};

QString ReadText(const QString& file)
{
	QFile f(QStringLiteral(":/licenses/%1.txt").arg(file));

	if (!f.open(QIODevice::ReadOnly))
		return QString();
	return QString::fromUtf8(f.readAll());
}
} // namespace

LicensesDialog::LicensesDialog(Kind kind, QWidget* parent) : QDialog(parent)
{
	auto* layout  = new QVBoxLayout(this);
	auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);

	m_text = new QTextBrowser(this);
	m_text->setOpenExternalLinks(true);
	m_text->setFont(QFont(QStringLiteral("monospace")));
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::accept);

	if (kind == VDream)
	{
		setWindowTitle(tr("V.Dream License"));
		auto* title = new QLabel(tr("V.Dream is free software under the GNU General Public License, version 3."), this);

		title->setWordWrap(true);
		m_text->setPlainText(ReadText(QStringLiteral("vdream")));
		layout->addWidget(title);
		layout->addWidget(m_text, 1);
		resize(720, 560);
	}
	else
	{
		setWindowTitle(tr("Open-source licenses"));
		m_list = new QListWidget(this);
		m_list->setMinimumWidth(190);
		for (const Component& c : kComponents)
			m_list->addItem(QStringLiteral("%1  (%2)").arg(QString::fromUtf8(c.name), QString::fromUtf8(c.license)));

		auto* intro = new QLabel(tr("V.Dream is built with these open-source components. Their licenses follow."), this);
		auto* split = new QSplitter(Qt::Horizontal, this);

		intro->setWordWrap(true);
		split->addWidget(m_list);
		split->addWidget(m_text);
		split->setStretchFactor(1, 1);
		layout->addWidget(intro);
		layout->addWidget(split, 1);
		connect(m_list, &QListWidget::currentRowChanged, this, &LicensesDialog::ShowEntry);
		m_list->setCurrentRow(0);
		resize(860, 560);
	}
	layout->addWidget(buttons);
}

void LicensesDialog::ShowEntry(int row)
{
	if (row < 0 || row >= int(sizeof kComponents / sizeof kComponents[0]))
		return;

	const Component& c = kComponents[row];
	const QString head = QStringLiteral("%1 - %2\n%3\n\n").arg(QString::fromUtf8(c.name), QString::fromUtf8(c.license),
															   QString::fromUtf8(c.url));
	QString body	   = ReadText(QString::fromUtf8(c.file));

	if (QString::fromUtf8(c.file) == "qt")
		body += tr("\n\nThe GNU Lesser General Public License, version 3, supplements the GNU General Public License, "
				   "version 3, whose text is the V.Dream license.");
	m_text->setPlainText(head + body);
}
