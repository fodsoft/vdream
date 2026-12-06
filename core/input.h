// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef INPUT_H
#define INPUT_H

#include "bindings.h"
#include "core.h"

/* Everything that can be bound lives in vdcore.ini:
 *   [Keyboard.<console>] / [Gamepad.<console>] / [Mouse.<console>]  console buttons
 *   [Hotkeys] / [HotkeysPad]                                        emulator actions
 * Each value takes up to two alternatives separated by commas. Gamepad
 * hotkeys also accept combinations written with '+' (e.g. back+start). */

const char* Hotkey_Name(Hotkey hotkey);

void Input_Init(Console console);
void Input_Shutdown(void);
void Input_SetConsole(Console console);
void Input_AddGamepad(unsigned int id);
void Input_RemoveGamepad(unsigned int id);
bool Input_HasGamepad(void);

/* Pushes the console buttons held right now to the core. */
void Input_Update(void);

/* Called for every key-down event so a tap shorter than one frame is not lost. */
void Input_NoteKeyDown(int scancode);

/* Samples every hotkey; `held` has a bit per Hotkey, `pressed` only the ones
 * that went down since the previous call. */
void Input_PollHotkeys(uint64_t* held, uint64_t* pressed);

#endif
