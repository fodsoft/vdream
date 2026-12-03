// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "about_dialog.h"
#include <QCoreApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPalette>
#include <QPixmap>
#include <QPushButton>
#include <QVBoxLayout>

#ifndef VDREAM_VERSION
#	define VDREAM_VERSION "2.0.0"
#endif

namespace
{
QLabel* TextLabel(const QString& html, QWidget* parent)
{
	auto* label = new QLabel(html, parent);

	label->setTextFormat(Qt::RichText);
	label->setWordWrap(true);
	label->setAlignment(Qt::AlignCenter);
	label->setOpenExternalLinks(true);
	label->setTextInteractionFlags(Qt::TextBrowserInteraction);
	return label;
}

QLabel* ImageLabel(const QString& file, int width, int maxHeight, QWidget* parent)
{
	auto* label = new QLabel(parent);
	QPixmap pixmap(QCoreApplication::applicationDirPath() + "/assets/img/" + file);

	if (!pixmap.isNull())
	{
		pixmap.setDevicePixelRatio(1.0);
		label->setPixmap(
			pixmap.scaled(width, maxHeight, Qt::KeepAspectRatio, Qt::SmoothTransformation));
	}
	label->setAlignment(Qt::AlignCenter);
	return label;
}
} // namespace

AboutDialog::AboutDialog(QWidget* parent) : QDialog(parent)
{
	setWindowTitle(tr("About V.Dream"));
	setModal(true);
	setMinimumWidth(640);

	const bool dark		 = palette().window().color().lightness() < 128;
	const QString link	 = dark ? "#8ab4f8" : "#0b57d0";
	const QString anchor = QStringLiteral("<a href=\"%1\" style=\"color:%2\">%3</a>");
	QPalette pal		 = palette();

	pal.setColor(QPalette::Link, QColor(link));
	pal.setColor(QPalette::LinkVisited, QColor(link));
	setPalette(pal);

	auto* layout = new QVBoxLayout(this);

	layout->setContentsMargins(28, 22, 28, 18);
	layout->setSpacing(14);
	layout->addWidget(ImageLabel("logo.png", 320, 80, this), 0, Qt::AlignHCenter);

	auto* version = TextLabel(tr("<span style=\"font-size:15pt;font-weight:600\">V.Dream</span> "
								 "<span style=\"font-size:12pt\">v%1</span>")
								  .arg(QStringLiteral(VDREAM_VERSION)),
							  this);

	layout->addWidget(version);
	layout->addWidget(TextLabel(
		tr("V.Dream is a free and open-source emulator and debugger for the VTech V.Smile family systems: V.Smile "
		   "(2004), V.Smile Baby (2006) and V.Flash / V.Smile Pro (2006). It runs original games and homebrew, "
		   "either as a core embedded in this window or as an external process, with a library for each system "
		   "and a settings menu that spares you from editing .ini files. It is developed and published by "
		   "<b>FODSOFT</b> for Microsoft Windows, GNU/Linux and Android."),
		this));
	layout->addWidget(
		TextLabel(anchor.arg("https://fodsoft.com", link, tr("Website")) + " &nbsp;|&nbsp; " +
					  anchor.arg("https://fodsoft.com/vdream/compatibility", link, tr("Compatibility")) + " &nbsp;|&nbsp; " +
					  anchor.arg("https://github.com/fodsoft/vdream", link, tr("GitHub repository")) + " &nbsp;|&nbsp; " +
					  anchor.arg("https://github.com/fodsoft/vdream/blob/main/LICENSE", link, tr("License")),
				  this));

	auto* line = new QFrame(this);

	line->setFrameShape(QFrame::HLine);
	line->setFrameShadow(QFrame::Sunken);
	layout->addWidget(line);

	auto* footer = new QHBoxLayout();
	auto* credit = new QVBoxLayout();
	auto* legal	 = TextLabel(tr("V.Dream is an independent project of FODSOFT&trade; and is not affiliated with, "
								"endorsed by, or in any way connected to VTech&reg; or any of its subsidiaries or "
								"affiliates."),
							 this);
	auto* rights = TextLabel(tr("&copy; 2026 FODSOFT&trade;. N&eacute;o Foder&eacute; de Frutos."), this);

	legal->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	rights->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	legal->setStyleSheet(QStringLiteral("font-size:8pt;"));
	rights->setStyleSheet(QStringLiteral("font-size:8pt;font-weight:600;"));
	credit->setSpacing(4);
	credit->addWidget(legal);
	credit->addWidget(rights);
	footer->setSpacing(16);
	footer->addWidget(ImageLabel("fodsoft.png", 96, 60, this), 0, Qt::AlignVCenter);
	footer->addLayout(credit, 1);
	layout->addLayout(footer);

	auto* buttons = new QHBoxLayout();
	auto* close	  = new QPushButton(tr("Close"), this);

	close->setDefault(true);
	close->setMinimumWidth(120);
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	buttons->addStretch();
	buttons->addWidget(close);
	buttons->addStretch();
	layout->addLayout(buttons);
	layout->setSizeConstraint(QLayout::SetFixedSize);
}
