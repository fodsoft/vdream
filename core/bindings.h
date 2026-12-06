// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef BINDINGS_H
#define BINDINGS_H

#include "core.h"

#ifdef __cplusplus
extern "C"
{
#endif

	/* The default controls and hotkeys, as the text that goes into vdcore.ini.
	 * Plain data with no SDL in it, so the launcher (which binds them) and the Qt
	 * frontend (which edits them) work from the very same table.
	 *
	 *   keys   SDL key names, up to two separated by commas ("Return,Keypad Enter")
	 *   pad    SDL gamepad button names; hotkeys may combine with '+' ("back+start")
	 *   mouse  Left, Middle, Right, X1, X2
	 * Face buttons are position based: a = south, b = east, x = west, y = north. */

	typedef struct BindingDef
	{
		const char* name; /* key in the .ini and label in the UI */
		int bit;		  /* INPUT_* bit sent to the core */
		const char* keys;
		const char* pad;
		const char* mouse;
	} BindingDef;

	typedef enum Hotkey
	{
		HK_PAUSE = 0,
		HK_RESET,
		HK_FRAME_ADVANCE,
		HK_FULLSCREEN,
		HK_SAVE_STATE,
		HK_LOAD_STATE,
		HK_NEXT_SLOT,
		HK_PREV_SLOT,
		HK_SCREENSHOT,
		HK_FAST_FORWARD,
		HK_SLOW_MOTION,
		HK_SPEED_UP,
		HK_SPEED_DOWN,
		HK_SPEED_RESET,
		HK_REWIND,
		HK_MUTE,
		HK_VOLUME_UP,
		HK_VOLUME_DOWN,
		HK_NEXT_FILTER,
		HK_SCALE_UP,
		HK_SCALE_DOWN,
		HK_RESOLUTION_UP,
		HK_RESOLUTION_DOWN,
		HK_SHOW_FPS,
		HK_FREECAM_TOGGLE,
		HK_FREECAM_RESET,
		HK_FREECAM_FORWARD,
		HK_FREECAM_BACK,
		HK_FREECAM_LEFT,
		HK_FREECAM_RIGHT,
		HK_FREECAM_UP,
		HK_FREECAM_DOWN,
		HK_FREECAM_LOOK_LEFT,
		HK_FREECAM_LOOK_RIGHT,
		HK_FREECAM_LOOK_UP,
		HK_FREECAM_LOOK_DOWN,
		HK_QUIT,
		HK_COUNT
	} Hotkey;

	typedef struct HotkeyDef
	{
		const char* name;  /* key in the .ini */
		const char* label; /* shown in menus and the settings dialog */
		const char* key;
		const char* pad;
	} HotkeyDef;

	const BindingDef* Bindings_Get(Console console, int* count);
	const HotkeyDef* Hotkeys_Get(int* count);

#ifdef __cplusplus
}
#endif

#endif
