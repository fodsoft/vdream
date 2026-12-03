// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_GAMEPAD_POLLER_H
#define VDREAM_GAMEPAD_POLLER_H

#include <QString>

/*
 * Gamepads for the embedded core. Qt has no gamepad API, so SDL3 (already
 * built for the standalone launcher) is used just for this: no window, no
 * audio. When the frontend is built without SDL every query returns false.
 * Buttons are named as in vdcore.ini ("a", "dpup", "leftshoulder", ...) and
 * the left stick counts as the d-pad, exactly as in the launcher.
 */
class GamepadPoller
{
  public:
	static GamepadPoller& Instance();

	void Update(); /* once per frame */
	int Count() const;
	bool Held(int pad, const QString& buttonName) const;

  private:
	GamepadPoller() = default;
	bool m_started	= false;
};

#endif
