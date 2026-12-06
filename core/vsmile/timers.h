// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef TIMERS_H
#	define TIMERS_H
#	include "defs.h"
#	include "vsmile.h"
#	define TIMERS_START 0x3d10
#	define TIMERS_SIZE 0x0010

enum
{
	TIMERS_A,
	TIMERS_B,
	NUM_ABTIMERS
};

typedef struct TMB_t
{
	int32_t time;
	uint32_t interval;
} TMB_t;

typedef struct
{
	uint16_t data;
	uint16_t ctrl;
	uint16_t enable;
} ABTimer_t;

typedef struct
{
	struct Alarm_t* sysTimers;
	uint16_t timer2khz, timer1khz, timer4hz;
	struct Alarm_t* tmb[2];
	uint16_t timebaseSetup;
	struct Alarm_t* timerABSource;
	struct Alarm_t* timerCSource;
	uint16_t timerASetup, timerBSetup, timerBRate, timerBDiv;
	ABTimer_t timers[NUM_ABTIMERS];
} Timers_t;

bool Timers_Init();
void Timers_Cleanup();
void Timers_SaveState(SaveStateWriter write);
bool Timers_LoadState(SaveStateReader read);
void Timers_Reset();
void Timers_Update(int32_t cycles);
uint16_t Timers_Read(uint16_t addr);
void Timers_Write(uint16_t addr, uint16_t data);
void Timers_SetTimebase(uint16_t data);
void Timers_SetTimerACTRL(uint16_t data);
void Timers_UpdateTimerB();
void Timers_TickSysTimers();
void Timers_TickTMB(uint32_t index);
void Timers_TickAB();
void Timers_TickA();
void Timers_TickC(int32_t index);

#endif
// FODSOFT(TM). Neo Fodere de Frutos.