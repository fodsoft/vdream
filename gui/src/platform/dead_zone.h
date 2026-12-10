// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_DEAD_ZONE_H
#define VDREAM_DEAD_ZONE_H

#include <QMargins>
#include <QSize>

/*
 * The part of the screen that a controller clipped to the phone (8BitDo, Razer Kishi, Backbone...) covers.
 *
 * Whatever is behind the controller is wasted: when the zone is on, the whole interface and the game are laid out
 * in what is left, as if the phone had that much less screen, and the bands in between stay black. Each side is a
 * percentage of the screen's width (left, right) or height (top, bottom), with a ceiling so the zone can never
 * swallow the window.
 */
namespace DeadZone
{
constexpr int kMaxSide = 30; /* percent, for one side */
constexpr int kMaxAxis = 50; /* percent, for the two sides of an axis together */

struct Values
{
	bool enabled = false;
	int left	 = 0;
	int top		 = 0;
	int right	 = 0;
	int bottom	 = 0;

	bool operator==(const Values& other) const
	{
		return (enabled == other.enabled && left == other.left && top == other.top && right == other.right &&
				bottom == other.bottom);
	}
};

/* What is saved in vdream.ini (Touch/DeadZone...), always within the limits. */
Values Load();
void Save(const Values& values);

/* The values brought within the limits: each side at most kMaxSide, an axis at most kMaxAxis. */
Values Clamped(const Values& values);

/* The bands, in pixels, for a window of that size; all zero while the zone is off. */
QMargins Margins(const Values& values, const QSize& window);
} // namespace DeadZone

#endif
