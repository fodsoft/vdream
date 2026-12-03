// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef CORE_INTERNAL_H
#define CORE_INTERNAL_H

#include "state.h"

/* What state.c and rewind.c need from core.c; not part of the public API. */
void Core_MachineSave(SaveStateWriter write);
bool Core_MachineLoad(SaveStateReader read);
uint32_t Core_MachineSignature(void);
const char* Core_GetGamePath(void);
void Core_AfterStateLoad(void);

#endif
