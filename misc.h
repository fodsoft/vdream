#ifndef MISC_H
#define MISC_H
#include "vdream.h"
#include "vsmile.h"
#include "utils.h"
#define MISC_START 0x3d20
#define MISC_SIZE  0x0010

typedef struct 
{
	struct Timer_t* watchdogTimer;
	struct Timer_t* adcTimers[4];
	uint16_t adcValues[4];
	uint16_t sysCtrl;
	uint16_t irqCtrl;
	uint16_t irqStat;
	uint16_t extMemCtrl;
	uint16_t adcCtrl;
	uint16_t adcPad;
	uint16_t adcData;
	uint16_t sleepMode;
	uint16_t wakeupSrc;
	uint16_t wakeupTime;
	uint16_t tvSystem;
	uint16_t prng[2];
	uint16_t fiqSelect;
} Misc_t;

bool Misc_Init();
void Misc_Cleanup();
void Misc_SaveState(GuardarEstado write);
bool Misc_LoadState(CargarEstado read);
void Misc_Reset();
void Misc_Update(int32_t cycles);
uint16_t Misc_Read(uint16_t addr);
void Misc_Write(uint16_t addr, uint16_t write);
void Misc_SetIRQFlags(uint16_t addr, uint16_t data);
void Misc_UpdatePRNG(uint8_t index);
void Misc_SetExtMemoryCtrl(uint16_t data);
void Misc_ClearWatchdog(uint16_t data);
void Misc_WatchdogWakeup(int32_t index);
void Misc_WriteADCCtrl(uint16_t data);
void Misc_DoADCConversion(int32_t index);
void Misc_DisableADCPad(uint16_t data);

#endif
