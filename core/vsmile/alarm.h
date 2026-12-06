// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef ALARM_H
#	define ALARM_H
#	include "defs.h"

typedef void (*AlarmFunc_t)(int32_t index);

typedef struct Alarm_t
{
	int32_t resetValue;
	int32_t ticksLeft;
	int32_t index;
	AlarmFunc_t callback;
} Alarm_t;

struct Alarm_t* Alarm_Init(int32_t resetValue, AlarmFunc_t callback, int32_t index);
void Alarm_Cleanup(struct Alarm_t* this);
void Alarm_SaveState(Alarm_t* t, SaveStateWriter write);
bool Alarm_LoadState(Alarm_t* t, SaveStateReader read);
void Alarm_Tick(struct Alarm_t* this, int32_t cycles);
void Alarm_Reset(struct Alarm_t* this);
void Alarm_Adjust(struct Alarm_t* this, int32_t newResetValue);
void Alarm_Stop(struct Alarm_t* this);

#endif
// FODSOFT(TM). Neo Fodere de Frutos.