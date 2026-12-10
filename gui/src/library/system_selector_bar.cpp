// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "system_selector_bar.h"
#include "app_paths.h"
#include <QToolButton>
#include <QButtonGroup>
#include <QHBoxLayout>
#include <QIcon>
#include <QCoreApplication>
#include <QSizePolicy>

// Encodes the four tabs as small integers for QButtonGroup's id system;
// -1 is used for "General" since CONSOLE_NONE is already 0 and
// QButtonGroup ids default to -1 meaning "unset", so keeping General's
// id distinct and easy to special-case in the signal handler.
static constexpr int kGeneralTabId = 100;

SystemSelectorBar::SystemSelectorBar(QWidget* parent) : QWidget(parent)
{
	setObjectName("SystemSelectorBar");
#ifdef VDREAM_MOBILE_UI
	setAttribute(Qt::WA_StyledBackground, true); /* a subclass: its style sheet background is not painted otherwise */
#endif

	m_group = new QButtonGroup(this);
	m_group->setExclusive(true);

	QString iconDir = AppPaths::AssetDir() + "/img/";

#ifdef VDREAM_MOBILE_UI
	/* the bottom navigation of the phone: icon over a short name, four equal buttons */
	QToolButton* vsmileButton  = MakeTabButton(tr("V.Smile"), iconDir + "vsmile.png", (int)CONSOLE_VSMILE);
	QToolButton* babyButton	   = MakeTabButton(tr("Baby"), iconDir + "vsmilebaby.png", (int)CONSOLE_VSMILEBABY);
	QToolButton* vflashButton  = MakeTabButton(tr("V.Flash"), iconDir + "vflash.png", (int)CONSOLE_VFLASH);
	QToolButton* generalButton = MakeTabButton(tr("All"), iconDir + "vdcore.png", kGeneralTabId);

	QHBoxLayout* layout = new QHBoxLayout(this);
	layout->setContentsMargins(8, 6, 8, 6);
	layout->setSpacing(6);
	for (QToolButton* button : {generalButton, vsmileButton, babyButton, vflashButton})
	{
		button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
		button->setIconSize(QSize(30, 30));
		button->setMinimumHeight(64);
		button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
		layout->addWidget(button, 1);
	}
#else
	QToolButton* vsmileButton = MakeTabButton(tr(" V.Smile"), iconDir + "vsmile.png", (int)CONSOLE_VSMILE);
	QToolButton* babyButton	  = MakeTabButton(tr(" V.Smile Baby"), iconDir + "vsmilebaby.png", (int)CONSOLE_VSMILEBABY);
	QToolButton* vflashButton = MakeTabButton(tr(" V.Flash (V.Smile Pro)"), iconDir + "vflash.png", (int)CONSOLE_VFLASH);
	QToolButton* generalButton = MakeTabButton(tr(" All systems"), iconDir + "vdcore.png", kGeneralTabId);

	QHBoxLayout* layout = new QHBoxLayout(this);
	layout->setContentsMargins(6, 0, 6, 0);
	layout->setSpacing(0);
	layout->addWidget(generalButton);
	layout->addWidget(vsmileButton);
	layout->addWidget(babyButton);
	layout->addWidget(vflashButton);
	layout->addStretch(1);
#endif

	generalButton->setChecked(true);

	connect(m_group, &QButtonGroup::idClicked, this,
			[this](int id)
			{
				Console console = (id == kGeneralTabId) ? CONSOLE_NONE : static_cast<Console>(id);
				emit SelectionChanged(console);
			});
}

QToolButton* SystemSelectorBar::MakeTabButton(const QString& text, const QString& iconPath, int id)
{
	QToolButton* button = new QToolButton(this);
	button->setObjectName("SystemTabButton");
	button->setText(text);
	button->setCheckable(true);
	button->setCursor(Qt::PointingHandCursor);
	button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	button->setIconSize(QSize(24, 24));

	QIcon icon(iconPath);
	if (!icon.isNull())
	{
		button->setIcon(icon);
	}

	m_group->addButton(button, id);
	return (button);
}

void SystemSelectorBar::SetCompact(bool compact)
{
#ifdef VDREAM_MOBILE_UI
	for (QToolButton* button : findChildren<QToolButton*>(QStringLiteral("SystemTabButton"), Qt::FindDirectChildrenOnly))
	{
		button->setToolButtonStyle(compact ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonTextUnderIcon);
		button->setMinimumHeight(compact ? 44 : 64);
		button->setIconSize(compact ? QSize(24, 24) : QSize(30, 30));
	}
#else
	Q_UNUSED(compact);
#endif
}

Console SystemSelectorBar::CurrentSelection() const
{
	int id = m_group->checkedId();
	return (id == kGeneralTabId || id < 0) ? CONSOLE_NONE : static_cast<Console>(id);
}
