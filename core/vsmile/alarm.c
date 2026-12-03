// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "alarm.h"

struct Alarm_t* Alarm_Init(int32_t resetValue, AlarmFunc_t callback, int32_t index)
{
	struct Alarm_t* this = malloc(sizeof(Alarm_t));
	memset(this, 0, sizeof(Alarm_t));
	this->resetValue = resetValue;
	this->callback	 = callback;
	this->index		 = index;
	return (this);
}

void Alarm_Cleanup(struct Alarm_t* this)
{
	if (this)
		free(this);
}

void Alarm_SaveState(Alarm_t* t, SaveStateWriter write)
{
	write(t, sizeof(Alarm_t));
}

bool Alarm_LoadState(Alarm_t* t, SaveStateReader read)
{
	AlarmFunc_t callback = t->callback;
	if (!read(t, sizeof(Alarm_t)))
		return (false);
	t->callback = callback;
	return (true);
}

void Alarm_Tick(struct Alarm_t* this, int32_t cycles)
{
	if (this->ticksLeft > 0)
	{
		this->ticksLeft -= cycles;
		if (this->ticksLeft <= 0 && this->callback)
			this->callback(this->index);
	}
}

void Alarm_Reset(struct Alarm_t* this)
{
	this->ticksLeft = this->resetValue;
}

void Alarm_Adjust(struct Alarm_t* this, int32_t newResetValue)
{
	this->resetValue = newResetValue;
	this->ticksLeft	 = newResetValue;
}

void Alarm_Stop(struct Alarm_t* this)
{
	this->ticksLeft = 0;
}
// FODSOFT(TM). Neo Fodere de Frutos.