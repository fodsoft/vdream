// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "blue_style.h"
#include "theme_manager.h"
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>

namespace BlueStyle
{
namespace
{
struct Pair
{
	QColor from, to;
};

/* Light theme: the website's game rows. Dark theme: its deeper accessory rows. */
Pair Gradient(State state)
{
	const bool dark = ThemeManager::IsDark();

	switch (state)
	{
	case State::Selected:
		return dark ? Pair{QColor(0x3a, 0x8c, 0xe0), QColor(0x5a, 0xaa, 0xf0)} : Pair{QColor(0x5f, 0xbf, 0xff), QColor(0x8c, 0xd6, 0xff)};
	case State::Hover:
		return dark ? Pair{QColor(0x28, 0x74, 0xc0), QColor(0x3a, 0x92, 0xde)} : Pair{QColor(0x4f, 0xaf, 0xff), QColor(0x6f, 0xcb, 0xff)};
	case State::Normal:
		break;
	}
	return dark ? Pair{QColor(0x1d, 0x5f, 0xa3), QColor(0x2d, 0x7f, 0xcf)} : Pair{QColor(0x3f, 0x9f, 0xff), QColor(0x5f, 0xbf, 0xff)};
}
} // namespace

void PaintButton(QPainter* painter, const QRectF& rect, State state, qreal radius)
{
	const Pair colors = Gradient(state);
	const qreal border = 3;
	QLinearGradient fill(rect.topLeft(), rect.topRight());

	fill.setColorAt(0, colors.from);
	fill.setColorAt(1, colors.to);
	painter->save();
	painter->setRenderHint(QPainter::Antialiasing);
	painter->setPen(Qt::NoPen);

	/* the glow: a few wider, fainter outlines around the button */
	const int steps		  = state == State::Normal ? 3 : 5;
	const QColor glowBase = state == State::Normal ? QColor(100, 150, 255) : QColor(150, 200, 255);

	for (int i = steps; i >= 1; i--)
	{
		QColor glow = glowBase;

		glow.setAlpha((state == State::Normal ? 14 : 22) * (steps - i + 1) / steps);
		painter->setBrush(glow);
		painter->drawRoundedRect(rect.adjusted(-i, -i, i, i), radius + i, radius + i);
	}
	painter->setBrush(fill);
	painter->drawRoundedRect(rect, radius, radius);

	/* the pale border, drawn inside the edge */
	painter->setBrush(Qt::NoBrush);
	painter->setPen(QPen(QColor(255, 255, 255, state == State::Normal ? 150 : 200), border));
	painter->drawRoundedRect(rect.adjusted(border / 2, border / 2, -border / 2, -border / 2), radius - border / 2,
							 radius - border / 2);
	painter->restore();
}

void PaintPanel(QPainter* painter, const QRectF& rect, qreal radius)
{
	const bool dark = ThemeManager::IsDark();

	painter->save();
	painter->setRenderHint(QPainter::Antialiasing);
	painter->setBrush(dark ? QColor(255, 255, 255, 31) : QColor(255, 255, 255, 140));
	painter->setPen(QPen(dark ? QColor(255, 255, 255, 38) : QColor(255, 255, 255, 210), 2));
	painter->drawRoundedRect(rect.adjusted(1, 1, -1, -1), radius, radius);
	painter->restore();
}

QColor ButtonText()
{
	return QColor(255, 255, 255);
}

QColor ButtonMuted()
{
	return QColor(255, 255, 255, 215);
}

QColor PanelText()
{
	return ThemeManager::IsDark() ? QColor(255, 255, 255) : QColor(16, 58, 92);
}

QColor PanelMuted()
{
	return ThemeManager::IsDark() ? QColor(255, 255, 255, 190) : QColor(40, 84, 118);
}
} // namespace BlueStyle
