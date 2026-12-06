// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_KEY_NAMES_H
#define VDREAM_KEY_NAMES_H

#include <QString>

class QKeyEvent;

/*
 * vdcore.ini names keys the way SDL does ("Return", "Left Shift", "Keypad +").
 * Qt reports Qt::Key values, so this is the translation between the two. It
 * only covers keys a person would plausibly bind; anything else returns an
 * empty name and cannot be bound from the GUI (it can still be typed into the
 * file by hand for the standalone launcher).
 */
namespace KeyNames
{
QString FromEvent(const QKeyEvent* event);
QString MouseButtonName(int qtButton); /* "Left", "Middle", ... or empty */
} // namespace KeyNames

#endif
