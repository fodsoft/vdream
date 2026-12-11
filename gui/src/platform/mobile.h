// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_MOBILE_H
#define VDREAM_MOBILE_H

#include <QColor>
#include <QIcon>
#include <QList>
#include <QString>
#include <functional>

class QAbstractScrollArea;
class QScrollArea;
class QWidget;

/* What the phone version of the interface is made of: the colours, the vector icons (drawn in code, so they
 * need no files and follow the theme), touch scrolling, and the fix-ups that make the desktop's dialogs fit a
 * narrow screen. Only the phone interface (Android, or a desktop build made to preview it, see VDREAM_MOBILE_UI)
 * uses it; every function is harmless elsewhere. */
namespace Mobile
{
constexpr bool Enabled()
{
#ifdef VDREAM_MOBILE_UI
	return (true);
#else
	return (false);
#endif
}

struct Colors
{
	QColor bg, surface, raised, text, muted, accent, accentText, outline;
	QColor header, headerText; /* the bar on top of every page */
};
/* The light or the dark set, following the theme the user picked. */
Colors Palette();

enum class Glyph
{
	Add,
	Settings,
	More,
	Search,
	Back,
	Up,
	List,
	Grid,
	Refresh,
	Folder,
	File,
	Close,
	Check,
	Chevron
};
QIcon Icon(Glyph glyph, const QColor& color, int size = 24);
/* In the text colour of the current theme. */
QIcon Icon(Glyph glyph, int size = 24);
/* The glyph in the colour of the text of a page's top bar. */
QIcon HeaderIcon(Glyph glyph, int size = 24);

/* The style sheet of the phone look, with the colours of Palette() filled in. */
QString Stylesheet();
/* Fusion plus the palette: the parts a style sheet does not draw (check marks, arrows) take the theme too. */
void ApplyAppStyle();
/* Status and navigation bars of the system in the colours of the interface. */
void SystemBars();

/* A choice offered from the bottom of the window: rows of an icon and a text. It lives inside the window (not in a
 * popup of its own, which Android places and routes touches to badly); a tap outside it or the back button
 * closes it. */
struct SheetItem
{
	QIcon icon;
	QString text;
	std::function<void()> action;
	bool enabled   = true;
	bool separator = false; /* a thin line above the row */
};
void Sheet(QWidget* from, const QString& title, const QList<SheetItem>& items);

/* Finger scrolling for a list, table or text. */
void Touch(QAbstractScrollArea* area);

/* A page that scrolls up and down only: its content is always as wide as the screen (a form drawn for a desktop
 * asks for more, which would push the right side out of reach) and as tall as it needs. */
QScrollArea* VerticalScroll(QWidget* content, QWidget* parent = nullptr);
/* Makes a dialog built for the desktop usable on a narrow screen: labels above their fields, fields that can
 * shrink, finger scrolling everywhere. */
void Adapt(QWidget* root);
} // namespace Mobile

#endif
