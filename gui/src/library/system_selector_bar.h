// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_SYSTEM_SELECTOR_BAR_H
#define VDREAM_SYSTEM_SELECTOR_BAR_H

#include <QWidget>

extern "C"
{
#include "core.h"
}

class QToolButton;
class QButtonGroup;

/*
 * The row of four tabs directly under the window's menu bar: V.Smile,
 * V.Smile Baby, V.Flash and a General tab that aggregates all three.
 * Each of the three console tabs uses its real icon (assets/img/
 * vsmile.png, vsmilebaby.png, vflash.png) -- unlike the System/Tools/
 * Settings/Help menu bar itself, which intentionally stays icon-less
 * for now (see MainWindow), this bar is exactly the "three machine
 * icons" element that was explicitly asked for, so it gets them.
 */
class SystemSelectorBar : public QWidget
{
	Q_OBJECT

  public:
	explicit SystemSelectorBar(QWidget* parent = nullptr);

	Console CurrentSelection() const;
	/* The phone turned on its side: the tabs take less height (an icon beside the name). */
	void SetCompact(bool compact);

  signals:
	void SelectionChanged(Console console); // CONSOLE_NONE == "General"

  private:
	QToolButton* MakeTabButton(const QString& text, const QString& iconPath, int id);

	QButtonGroup* m_group;
};

#endif // VDREAM_SYSTEM_SELECTOR_BAR_H
