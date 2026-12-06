// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_INPUT_MAPPER_H
#define VDREAM_INPUT_MAPPER_H

#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

extern "C"
{
#include "bindings.h"
#include "core.h"
}

class QKeyEvent;

/*
 * Turns what happens on the Qt widget (keys, mouse buttons) and on gamepads
 * into the core's button masks and the emulator hotkeys, using the very
 * bindings the standalone launcher reads from vdcore.ini.
 */
class InputMapper
{
  public:
	void Load(Console console);

	void Key(const QKeyEvent* event, bool down);
	void MouseButton(int qtButton, bool down);
	void ReleaseAll();

	/* Console buttons held by the given player (0 = keyboard + mouse + first pad). */
	uint32_t ButtonMask(int player) const;

	/* Bit per Hotkey held right now / newly pressed since the last call. */
	void PollHotkeys(quint64* held, quint64* pressed);

  private:
	struct Bind
	{
		int bit;
		QStringList keys, pads, mouse;
	};
	struct HotBind
	{
		QStringList keys;
		QVector<QStringList> padCombos; /* each alternative: all of these buttons */
	};

	static QStringList Split(const QString& text);

	QVector<Bind> m_binds;
	QVector<HotBind> m_hotkeys;
	QSet<QString> m_down;	/* lower-case key and mouse names currently held */
	QSet<QString> m_tapped; /* pressed since the last poll, even if already released */
	quint64 m_previousHeld = 0;
};

#endif
