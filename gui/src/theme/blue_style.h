// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_BLUE_STYLE_H
#define VDREAM_BLUE_STYLE_H

#include <QColor>
#include <QRectF>

class QPainter;

/* The look of the compatibility list on the website: blue buttons with a horizontal
 * gradient, a thick pale border and a glow, over translucent panels. The in-game menu and
 * the library list share it. */
namespace BlueStyle
{
enum class State
{
	Normal,
	Hover,
	Selected
};

void PaintButton(QPainter* painter, const QRectF& rect, State state, qreal radius = 9);
/* A pane of translucent white over whatever is behind it */
void PaintPanel(QPainter* painter, const QRectF& rect, qreal radius = 12);
/* Text on a button, always white */
QColor ButtonText();
QColor ButtonMuted();
/* Text on a panel: follows the theme */
QColor PanelText();
QColor PanelMuted();
} // namespace BlueStyle

#endif
