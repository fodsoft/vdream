// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "input.h"
#include "platform.h"
#include "config.h"
#include "log.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#define MAX_PADS 2
#define DEADZONE 12000
#define MAX_BINDS 16
#define ALTS 2
#define COMBO_MAX 3

typedef struct
{
	SDL_Gamepad* handle;
	SDL_JoystickID id;
} Pad;

typedef struct
{
	int bit;
	SDL_Scancode keys[ALTS];
	SDL_GamepadButton pad[ALTS];
	int mouse[ALTS]; /* SDL_BUTTON_*, 0 = none */
} Bind;

typedef struct
{
	SDL_Scancode keys[ALTS];
	/* Each alternative is a combination of up to COMBO_MAX buttons. */
	SDL_GamepadButton combo[ALTS][COMBO_MAX];
} HotkeyBind;

static Console s_console;
static Pad s_pads[MAX_PADS];
static Bind s_binds[MAX_BINDS];
static int s_bindCount;
static HotkeyBind s_hotkeys[HK_COUNT];
static uint64_t s_prevHeld;
static uint64_t s_tapped; /* hotkeys pressed since the last poll */

const char* Hotkey_Name(Hotkey hotkey)
{
	int count;

	return ((unsigned)hotkey < HK_COUNT ? Hotkeys_Get(&count)[hotkey].name : "?");
}

/* Splits "a, b" into trimmed tokens, at most `max` of them. */
static int Split(const char* text, char sep, char out[][48], int max)
{
	int n = 0;

	while (*text && n < max)
	{
		const char* end = strchr(text, sep);
		size_t len		= end ? (size_t)(end - text) : strlen(text);

		while (len && *text == ' ')
		{
			text++;
			len--;
		}
		while (len && text[len - 1] == ' ')
			len--;
		if (len)
		{
			if (len >= 48)
				len = 47;
			memcpy(out[n], text, len);
			out[n][len] = 0;
			n++;
		}
		if (!end)
			break;
		text = end + 1;
	}
	return (n);
}

static void ParseKeys(const char* text, SDL_Scancode out[ALTS])
{
	char tokens[ALTS][48];
	int count = Split(text, ',', tokens, ALTS);
	int n	  = 0;

	for (int i = 0; i < ALTS; i++)
		out[i] = SDL_SCANCODE_UNKNOWN;
	for (int i = 0; i < count; i++)
	{
		SDL_Scancode sc = SDL_GetScancodeFromName(tokens[i]);

		if (sc != SDL_SCANCODE_UNKNOWN)
			out[n++] = sc;
		else
			Log_Warn("Input", "Unknown key name '%s'", tokens[i]);
	}
}

static SDL_GamepadButton ParseButton(const char* name)
{
	SDL_GamepadButton button = SDL_GetGamepadButtonFromString(name);

	if (button == SDL_GAMEPAD_BUTTON_INVALID)
		Log_Warn("Input", "Unknown gamepad button '%s'", name);
	return (button);
}

static void ParsePads(const char* text, SDL_GamepadButton out[ALTS])
{
	char tokens[ALTS][48];
	int count = Split(text, ',', tokens, ALTS);
	int n	  = 0;

	for (int i = 0; i < ALTS; i++)
		out[i] = SDL_GAMEPAD_BUTTON_INVALID;
	for (int i = 0; i < count; i++)
	{
		SDL_GamepadButton button = ParseButton(tokens[i]);

		if (button != SDL_GAMEPAD_BUTTON_INVALID)
			out[n++] = button;
	}
}

static int MouseFromName(const char* name)
{
	if (!strcasecmp(name, "left"))
		return (SDL_BUTTON_LEFT);
	if (!strcasecmp(name, "middle"))
		return (SDL_BUTTON_MIDDLE);
	if (!strcasecmp(name, "right"))
		return (SDL_BUTTON_RIGHT);
	if (!strcasecmp(name, "x1"))
		return (SDL_BUTTON_X1);
	if (!strcasecmp(name, "x2"))
		return (SDL_BUTTON_X2);
	Log_Warn("Input", "Unknown mouse button '%s' (use Left, Middle, Right, X1, X2)", name);
	return (0);
}

static void ParseMouse(const char* text, int out[ALTS])
{
	char tokens[ALTS][48];
	int count = Split(text, ',', tokens, ALTS);
	int n	  = 0;

	for (int i = 0; i < ALTS; i++)
		out[i] = 0;
	for (int i = 0; i < count; i++)
	{
		int button = MouseFromName(tokens[i]);

		if (button)
			out[n++] = button;
	}
}

static void ParseCombos(const char* text, SDL_GamepadButton out[ALTS][COMBO_MAX])
{
	char alts[ALTS][48];
	int count = Split(text, ',', alts, ALTS);

	for (int a = 0; a < ALTS; a++)
		for (int b = 0; b < COMBO_MAX; b++)
			out[a][b] = SDL_GAMEPAD_BUTTON_INVALID;
	for (int a = 0; a < count; a++)
	{
		char parts[COMBO_MAX][48];
		int n = Split(alts[a], '+', parts, COMBO_MAX);

		for (int b = 0; b < n; b++)
			out[a][b] = ParseButton(parts[b]);
	}
}

static void LoadBinds(Console console, Bind* out, int* outCount)
{
	char keySection[64], padSection[64], mouseSection[64];
	int count;
	const BindingDef* defs = Bindings_Get(console, &count);

	snprintf(keySection, sizeof(keySection), "Keyboard.%s", Console_Key(console));
	snprintf(padSection, sizeof(padSection), "Gamepad.%s", Console_Key(console));
	snprintf(mouseSection, sizeof(mouseSection), "Mouse.%s", Console_Key(console));
	for (int i = 0; i < count; i++)
	{
		out[i].bit = defs[i].bit;
		ParseKeys(Config_GetString(keySection, defs[i].name, defs[i].keys), out[i].keys);
		ParsePads(Config_GetString(padSection, defs[i].name, defs[i].pad), out[i].pad);
		ParseMouse(Config_GetString(mouseSection, defs[i].name, defs[i].mouse), out[i].mouse);
	}
	*outCount = count;
}

static void LoadHotkeys(void)
{
	int count;
	const HotkeyDef* defs = Hotkeys_Get(&count);

	for (int i = 0; i < count; i++)
	{
		ParseKeys(Config_GetString("Hotkeys", defs[i].name, defs[i].key), s_hotkeys[i].keys);
		ParseCombos(Config_GetString("HotkeysPad", defs[i].name, defs[i].pad), s_hotkeys[i].combo);
	}
}

void Input_Init(Console console)
{
	s_console = console;
	memset(s_pads, 0, sizeof(s_pads));
	s_prevHeld = 0;

	/* All three consoles are loaded so vdcore.ini is complete from the very
	 * first run; only the one being played is kept. */
	for (int c = CONSOLE_VSMILE; c < CONSOLE_COUNT; c++)
	{
		Bind scratch[MAX_BINDS];
		int count;

		if (c == (int)console || (console == CONSOLE_NONE && c == CONSOLE_VSMILE))
			LoadBinds((Console)c, s_binds, &s_bindCount);
		else
			LoadBinds((Console)c, scratch, &count);
	}
	LoadHotkeys();
	for (int i = 0; i < MAX_PADS; i++)
		Core_SetPortConnected((uint32_t)i, i == 0);
}

/* Switches the console buttons to another console's bindings without touching
 * the open gamepads (the auto-open may move a game to another console). */
void Input_SetConsole(Console console)
{
	s_console = console;
	LoadBinds(console, s_binds, &s_bindCount);
	for (int i = 0; i < MAX_PADS; i++)
		Core_SetPortConnected((uint32_t)i, i == 0 || s_pads[i].handle != NULL);
}

void Input_Shutdown(void)
{
	for (int i = 0; i < MAX_PADS; i++)
	{
		if (s_pads[i].handle)
			SDL_CloseGamepad(s_pads[i].handle);
	}
	memset(s_pads, 0, sizeof(s_pads));
}

void Input_AddGamepad(unsigned int id)
{
	for (int i = 0; i < MAX_PADS; i++)
	{
		if (s_pads[i].handle)
			continue;
		s_pads[i].handle = SDL_OpenGamepad((SDL_JoystickID)id);
		s_pads[i].id	 = (SDL_JoystickID)id;
		if (s_pads[i].handle)
		{
			Log_Info("Input", "Gamepad %d: %s", i + 1, SDL_GetGamepadName(s_pads[i].handle));
			/* A second physical pad means a second player. */
			if (i == 1)
				Core_SetPortConnected(1, true);
		}
		return;
	}
}

void Input_RemoveGamepad(unsigned int id)
{
	for (int i = 0; i < MAX_PADS; i++)
	{
		if (s_pads[i].handle && s_pads[i].id == (SDL_JoystickID)id)
		{
			SDL_CloseGamepad(s_pads[i].handle);
			s_pads[i].handle = NULL;
			if (i == 1)
				Core_SetPortConnected(1, false);
		}
	}
}

bool Input_HasGamepad(void)
{
	return (s_pads[0].handle != NULL);
}

static uint32_t ReadKeyboardAndMouse(void)
{
	const bool* keys			 = SDL_GetKeyboardState(NULL);
	SDL_MouseButtonFlags buttons = SDL_GetMouseState(NULL, NULL);
	uint32_t mask				 = 0;

	for (int i = 0; i < s_bindCount; i++)
	{
		for (int a = 0; a < ALTS; a++)
		{
			SDL_Scancode sc = s_binds[i].keys[a];
			int mb			= s_binds[i].mouse[a];

			if ((sc != SDL_SCANCODE_UNKNOWN && keys[sc]) || (mb && (buttons & SDL_BUTTON_MASK(mb))))
				mask |= 1u << s_binds[i].bit;
		}
	}
	return (mask);
}

/* The left stick always acts as a d-pad: a bind on a d-pad direction is also
 * triggered by pushing the stick that way. */
static bool ButtonHeld(SDL_Gamepad* pad, SDL_GamepadButton button, Sint16 x, Sint16 y)
{
	if (button == SDL_GAMEPAD_BUTTON_INVALID)
		return (false);
	if (button == SDL_GAMEPAD_BUTTON_DPAD_UP && y < -DEADZONE)
		return (true);
	if (button == SDL_GAMEPAD_BUTTON_DPAD_DOWN && y > DEADZONE)
		return (true);
	if (button == SDL_GAMEPAD_BUTTON_DPAD_LEFT && x < -DEADZONE)
		return (true);
	if (button == SDL_GAMEPAD_BUTTON_DPAD_RIGHT && x > DEADZONE)
		return (true);
	return (SDL_GetGamepadButton(pad, button));
}

static uint32_t ReadGamepad(SDL_Gamepad* pad)
{
	uint32_t mask = 0;
	Sint16 x	  = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX);
	Sint16 y	  = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);

	for (int i = 0; i < s_bindCount; i++)
	{
		for (int a = 0; a < ALTS; a++)
		{
			if (ButtonHeld(pad, s_binds[i].pad[a], x, y))
				mask |= 1u << s_binds[i].bit;
		}
	}
	return (mask);
}

void Input_Update(void)
{
	uint32_t port0 = ReadKeyboardAndMouse();

	if (s_pads[0].handle)
		port0 |= ReadGamepad(s_pads[0].handle);
	Core_SetInputPort(0, port0);
	if (s_pads[1].handle)
		Core_SetInputPort(1, ReadGamepad(s_pads[1].handle));
}

void Input_NoteKeyDown(int scancode)
{
	for (int h = 0; h < HK_COUNT; h++)
	{
		for (int a = 0; a < ALTS; a++)
		{
			if (s_hotkeys[h].keys[a] != SDL_SCANCODE_UNKNOWN && (int)s_hotkeys[h].keys[a] == scancode)
				s_tapped |= 1ull << h;
		}
	}
}

void Input_PollHotkeys(uint64_t* held, uint64_t* pressed)
{
	const bool* keys = SDL_GetKeyboardState(NULL);
	uint64_t now	 = 0;

	for (int h = 0; h < HK_COUNT; h++)
	{
		bool down = false;

		for (int a = 0; a < ALTS && !down; a++)
		{
			SDL_Scancode sc = s_hotkeys[h].keys[a];

			down = sc != SDL_SCANCODE_UNKNOWN && keys[sc];
		}
		for (int p = 0; p < MAX_PADS && !down; p++)
		{
			if (!s_pads[p].handle)
				continue;
			for (int a = 0; a < ALTS && !down; a++)
			{
				int n = 0, ok = 0;

				for (int b = 0; b < COMBO_MAX; b++)
				{
					SDL_GamepadButton button = s_hotkeys[h].combo[a][b];

					if (button == SDL_GAMEPAD_BUTTON_INVALID)
						break;
					n++;
					ok += SDL_GetGamepadButton(s_pads[p].handle, button) ? 1 : 0;
				}
				down = n > 0 && ok == n;
			}
		}
		if (down)
			now |= 1ull << h;
	}
	*held	   = now;
	*pressed   = (now & ~s_prevHeld) | s_tapped;
	s_tapped   = 0;
	s_prevHeld = now;
}
