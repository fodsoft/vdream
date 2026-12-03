// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "timers.h"

static Timers_t this;

bool Timers_Init()
{
	memset(&this, 0, sizeof(Timers_t));
	this.sysTimers = Alarm_Init(SYSCLOCK / 4096, (AlarmFunc_t)Timers_TickSysTimers, 0);
	if (!this.sysTimers)
		return (false);
	this.tmb[0] = Alarm_Init(SYSCLOCK / 128, (AlarmFunc_t)Timers_TickTMB, 0);
	if (!this.tmb[0])
		return (false);
	this.tmb[1] = Alarm_Init(SYSCLOCK / 8, (AlarmFunc_t)Timers_TickTMB, 1);
	if (!this.tmb[1])
		return (false);
	this.timerABSource = Alarm_Init(0, (AlarmFunc_t)Timers_TickAB, 0);
	if (!this.timerABSource)
		return (false);
	this.timerCSource = Alarm_Init(0, Timers_TickC, 0);
	if (!this.timerCSource)
		return (false);
	Alarm_Reset(this.sysTimers);
	Alarm_Reset(this.tmb[0]);
	Alarm_Reset(this.tmb[1]);
	return (true);
}

void Timers_Cleanup()
{
	if (this.timerABSource)
		Alarm_Cleanup(this.timerCSource);
	if (this.timerABSource)
		Alarm_Cleanup(this.timerABSource);
	if (this.tmb[1])
		Alarm_Cleanup(this.tmb[1]);
	if (this.tmb[0])
		Alarm_Cleanup(this.tmb[0]);
	if (this.sysTimers)
		Alarm_Cleanup(this.sysTimers);
}

void Timers_SaveState(SaveStateWriter write)
{
	write(&this, sizeof(Timers_t));
	Alarm_SaveState(this.sysTimers, write);
	Alarm_SaveState(this.tmb[0], write);
	Alarm_SaveState(this.tmb[1], write);
	Alarm_SaveState(this.timerABSource, write);
	Alarm_SaveState(this.timerCSource, write);
}

bool Timers_LoadState(SaveStateReader read)
{
	Alarm_t* sysTimers	   = this.sysTimers;
	Alarm_t* tmb0		   = this.tmb[0];
	Alarm_t* tmb1		   = this.tmb[1];
	Alarm_t* timerABSource = this.timerABSource;
	Alarm_t* timerCSource  = this.timerCSource;

	if (!read(&this, sizeof(Timers_t)))
		return (false);

	this.sysTimers	   = sysTimers;
	this.tmb[0]		   = tmb0;
	this.tmb[1]		   = tmb1;
	this.timerABSource = timerABSource;
	this.timerCSource  = timerCSource;

	if (!Alarm_LoadState(this.sysTimers, read) || !Alarm_LoadState(this.tmb[0], read) ||
		!Alarm_LoadState(this.tmb[1], read) || !Alarm_LoadState(this.timerABSource, read) ||
		!Alarm_LoadState(this.timerCSource, read))
	{
		return (false);
	}

	return (true);
}

void Timers_Reset()
{
	Alarm_Adjust(this.tmb[0], SYSCLOCK / 128);
	Alarm_Adjust(this.tmb[1], SYSCLOCK / 8);
	Alarm_Adjust(this.timerABSource, 0);
	Alarm_Adjust(this.timerCSource, 0);
	Alarm_Reset(this.sysTimers);
	Alarm_Reset(this.tmb[0]);
	Alarm_Reset(this.tmb[1]);
	Alarm_Reset(this.timerABSource);
	Alarm_Reset(this.timerCSource);
	this.timebaseSetup = 0x000f;
}

void Timers_Update(int32_t cycles)
{
	Alarm_Tick(this.sysTimers, cycles);
	Alarm_Tick(this.tmb[0], cycles);
	Alarm_Tick(this.tmb[1], cycles);
	Alarm_Tick(this.timerABSource, cycles);
	Alarm_Tick(this.timerCSource, cycles);
}

uint16_t Timers_Read(uint16_t addr)
{
	switch (addr)
	{
		case 0x3d10:
			return (this.timebaseSetup);
		case 0x3d12:
			return (this.timers[TIMERS_A].data);
		case 0x3d13:
			return (this.timers[TIMERS_A].ctrl);
		case 0x3d14:
			return (this.timers[TIMERS_A].enable);
		case 0x3d16:
			return (this.timers[TIMERS_B].data);
		case 0x3d17:
			return (this.timers[TIMERS_B].ctrl);
		case 0x3d18:
			return (this.timers[TIMERS_B].enable);
		case 0x3d1c:
			return (PPU_GetCurrLine());
	}
	return (0x0000);
}

void Timers_Write(uint16_t addr, uint16_t data)
{
	switch (addr)
	{
		case 0x3d10:
			Timers_SetTimebase(data);
			return;
		case 0x3d11:
			this.timer2khz = 0;
			this.timer1khz = 0;
			this.timer4hz  = 0;
			return;
		case 0x3d12:
			this.timers[TIMERS_A].data = data;
			this.timerASetup		   = data;
			return;
		case 0x3d13:
			Timers_SetTimerACTRL(data);
			return;
		case 0x3d14:
			this.timers[TIMERS_A].enable = data;
			return;
		case 0x3d15:
			Bus_Store(0x3d22, 0x0800);
			return;
		case 0x3d16:
			this.timers[TIMERS_B].data = data;
			this.timerBSetup		   = data;
			return;
		case 0x3d17:
			this.timers[TIMERS_B].ctrl = data;
			if (data == 1)
				Timers_UpdateTimerB();
			return;
		case 0x3d18:
			this.timers[TIMERS_B].enable = data & 1;
			if (data & 1)
				Timers_UpdateTimerB();
			else
			{
				Alarm_Adjust(this.timerCSource, 0);
				Alarm_Reset(this.timerCSource);
			}
			return;
		case 0x3d19:
			Bus_Store(0x3d22, 0x0400);
			return;
	}
}

void Timers_SetTimebase(uint16_t data)
{
	if ((this.timebaseSetup & 0x3) != (data & 0x3))
	{
		uint16_t hz = 8 << (data & 0x3);
		Alarm_Adjust(this.tmb[0], SYSCLOCK / hz);
		Alarm_Reset(this.tmb[0]);
	}
	if ((this.timebaseSetup & 0xc) != (data & 0xc))
	{
		uint16_t hz = 128 << ((data & 0xc) >> 2);
		Alarm_Adjust(this.tmb[1], SYSCLOCK / hz);
		Alarm_Reset(this.tmb[1]);
	}
	this.timebaseSetup = data;
}

void Timers_SetTimerACTRL(uint16_t data)
{
	uint32_t timerARate = 0;
	switch (data & 7)
	{
		case 2:
			Alarm_Adjust(this.timerABSource, SYSCLOCK / 32768);
			timerARate = 32768;
			break;
		case 3:
			Alarm_Adjust(this.timerABSource, SYSCLOCK / 8192);
			timerARate = 8192;
			break;
		case 4:
			Alarm_Adjust(this.timerABSource, SYSCLOCK / 4096);
			timerARate = 4096;
			break;
		default:
			Alarm_Adjust(this.timerABSource, 0);
			break;
	}
	Alarm_Reset(this.timerABSource);
	switch ((data >> 3) & 7)
	{
		case 0:
			this.timerBRate = timerARate / 2048;
			break;
		case 1:
			this.timerBRate = timerARate / 1024;
			break;
		case 2:
			this.timerBRate = timerARate / 256;
			break;
		case 3:
			this.timerBRate = 0;
			break;
		case 4:
			this.timerBRate = timerARate / 4;
			break;
		case 5:
			this.timerBRate = timerARate / 2;
			break;
		case 6:
			this.timerBRate = 1;
			break;
		case 7:
			this.timerBRate = 0;
			break;
	}
}

void Timers_UpdateTimerB()
{
	switch (this.timers[TIMERS_B].ctrl)
	{
		case 2:
			Alarm_Adjust(this.timerCSource, SYSCLOCK / 32768);
			break;
		case 3:
			Alarm_Adjust(this.timerCSource, SYSCLOCK / 8192);
			break;
		case 4:
			Alarm_Adjust(this.timerCSource, SYSCLOCK / 4096);
			break;
		default:
			Alarm_Adjust(this.timerCSource, 0);
			break;
	}
	Alarm_Reset(this.timerCSource);
}

void Timers_TickSysTimers()
{
	uint16_t timerIrq = 0x0040;
	this.timer2khz++;
	if (this.timer2khz == 2)
	{
		this.timer2khz = 0;
		timerIrq |= 0x0020;
		this.timer1khz++;
		if (this.timer1khz == 2)
		{
			this.timer1khz = 0;
			timerIrq |= 0x0010;
			this.timer4hz++;
			if (this.timer4hz == 256)
			{
				this.timer4hz = 0;
				timerIrq |= 0x0008;
			}
		}
	}
	Misc_SetIRQFlags(0x3d22, timerIrq);
	Alarm_Reset(this.sysTimers);
}

void Timers_TickTMB(uint32_t index)
{
	Misc_SetIRQFlags(0x3d22, 1 << index);
	Alarm_Reset(this.tmb[index]);
}

void Timers_TickAB()
{
	if (this.timerBRate)
	{
		this.timerBDiv++;
		if (this.timerBDiv >= this.timerBRate)
		{
			this.timerBDiv = 0;
			Timers_TickA();
		}
	}
	Alarm_Reset(this.timerABSource);
}

void Timers_TickA()
{
	this.timers[TIMERS_A].data++;
	if (!this.timers[TIMERS_A].data)
	{
		this.timers[TIMERS_A].data = this.timerASetup;
		Misc_SetIRQFlags(0x3d22, 0x0800);
	}
}

void Timers_TickC(int32_t index)
{
	this.timers[TIMERS_B].data++;
	if (!this.timers[TIMERS_B].data)
	{
		this.timers[TIMERS_B].data = this.timerBSetup;
		Misc_SetIRQFlags(0x3d22, 0x0400);
	}
	Alarm_Reset(this.timerCSource);
}
// FODSOFT(TM). Neo Fodere de Frutos.