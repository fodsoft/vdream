// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef BABY_H
#define BABY_H

#include "defs.h"

/* V.Smile Baby has no pad protocol. Its controls are wired straight into the
 * UART: every press or release is a two-byte packet, (mode << 8 | code), where
 * mode is the position of the three-way function switch (Play Time, Watch &
 * Learn, Learn & Explore) and code identifies the button. */

void Baby_Reset(void);
/* `mask` uses the INPUT_BABY_* layout; only changes since the last call are sent. */
void Baby_SetButtons(uint32_t mask);

void Baby_SaveState(SaveStateWriter write);
bool Baby_LoadState(SaveStateReader read);

#endif
