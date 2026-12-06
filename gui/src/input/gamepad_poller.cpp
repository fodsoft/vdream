// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "gamepad_poller.h"

#ifdef VDREAM_GUI_GAMEPAD
#	include <SDL3/SDL.h>
#	include <QByteArray>

namespace
{
constexpr int kMaxPads	= 2;
constexpr int kDeadzone = 12000;

SDL_Gamepad* s_pads[kMaxPads] = {};
} // namespace

GamepadPoller& GamepadPoller::Instance()
{
	static GamepadPoller instance;
	return (instance);
}

void GamepadPoller::Update()
{
	if (!m_started)
	{
		m_started = true;
		SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
		if (!SDL_Init(SDL_INIT_GAMEPAD))
			return;
	}
	SDL_UpdateGamepads();

	/* Plug and unplug are detected by comparing against the open handles. */
	int count			= 0;
	SDL_JoystickID* ids = SDL_GetGamepads(&count);

	for (int slot = 0; slot < kMaxPads; slot++)
	{
		if (s_pads[slot] && !SDL_GamepadConnected(s_pads[slot]))
		{
			SDL_CloseGamepad(s_pads[slot]);
			s_pads[slot] = nullptr;
		}
	}
	for (int i = 0; ids && i < count; i++)
	{
		bool known = false;

		for (int slot = 0; slot < kMaxPads; slot++)
			known = known || (s_pads[slot] && SDL_GetGamepadID(s_pads[slot]) == ids[i]);
		if (known)
			continue;
		for (int slot = 0; slot < kMaxPads; slot++)
		{
			if (!s_pads[slot])
			{
				s_pads[slot] = SDL_OpenGamepad(ids[i]);
				break;
			}
		}
	}
	SDL_free(ids);
}

int GamepadPoller::Count() const
{
	int n = 0;

	for (SDL_Gamepad* pad : s_pads)
		n += pad ? 1 : 0;
	return (n);
}

bool GamepadPoller::Held(int pad, const QString& buttonName) const
{
	if (pad < 0 || pad >= kMaxPads || !s_pads[pad] || buttonName.isEmpty())
		return (false);

	const SDL_GamepadButton button = SDL_GetGamepadButtonFromString(buttonName.toUtf8().constData());
	const Sint16 x				   = SDL_GetGamepadAxis(s_pads[pad], SDL_GAMEPAD_AXIS_LEFTX);
	const Sint16 y				   = SDL_GetGamepadAxis(s_pads[pad], SDL_GAMEPAD_AXIS_LEFTY);

	if (button == SDL_GAMEPAD_BUTTON_INVALID)
		return (false);
	if (button == SDL_GAMEPAD_BUTTON_DPAD_UP && y < -kDeadzone)
		return (true);
	if (button == SDL_GAMEPAD_BUTTON_DPAD_DOWN && y > kDeadzone)
		return (true);
	if (button == SDL_GAMEPAD_BUTTON_DPAD_LEFT && x < -kDeadzone)
		return (true);
	if (button == SDL_GAMEPAD_BUTTON_DPAD_RIGHT && x > kDeadzone)
		return (true);
	return (SDL_GetGamepadButton(s_pads[pad], button));
}

#else

GamepadPoller& GamepadPoller::Instance()
{
	static GamepadPoller instance;
	return (instance);
}

void GamepadPoller::Update()
{
}
int GamepadPoller::Count() const
{
	return (0);
}
bool GamepadPoller::Held(int, const QString&) const
{
	return (false);
}

#endif
