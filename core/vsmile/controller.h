// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef CONTROLLER_H
#define CONTROLLER_H
#include "vsmile.h"
#include "alarm.h"
#include "defs.h"

typedef void (*ControllerFunc_t)();
struct Alarm_t;

typedef struct Controller_t
{
	struct Alarm_t* txTimer;
	struct Alarm_t* rxTimer;
	struct Alarm_t* rtsTimer;
	struct Alarm_t* idleTimer;
	bool select, request, active;
	uint8_t txFifo[16];
	uint8_t txHead, txTail;
	uint8_t rxBuffer, txBuffer;
	bool txEmpty, txActive;
	uint8_t pastBytes[2];
	uint16_t stale;
	uint8_t ledStatus;
	bool connected;
	uint32_t held; /* what the host is pressing, INPUT_* bits */
	uint32_t sent; /* what the game has been told so far */
} Controller_t;

/* Groups of inputs that are re-reported together. */
enum
{
	STALE_UPDOWN	= 1 << 0,
	STALE_LEFTRIGHT = 1 << 1,
	STALE_COLORS	= 1 << 2,
	STALE_ENTER		= 1 << 3,
	STALE_EXIT		= 1 << 4,
	STALE_HELP		= 1 << 5,
	STALE_ABC		= 1 << 6,
	STALE_BUTTONS	= STALE_ENTER | STALE_EXIT | STALE_HELP | STALE_ABC,
	STALE_ALL		= STALE_UPDOWN | STALE_LEFTRIGHT | STALE_COLORS | STALE_BUTTONS
};

bool Controller_Init();
void Controller_Cleanup();
void Controller_SaveState(SaveStateWriter write);
bool Controller_LoadState(SaveStateReader read);
void Controller_Tick(int32_t cycles);
uint16_t Controller_GetRequests();
void Controller_SetSelects(uint16_t data);
uint8_t Controller_SendByte();
void Controller_ReceiveByte(uint8_t data);
void Controller_SetRequest(uint8_t ctrlNum, bool request);
bool Controller_GetRequest(uint8_t ctrlNum);
void Controller_SetSelect(uint8_t ctrlNum, bool select);
bool Controller_GetSelect(uint8_t ctrlNum);
bool Controller_PushTx(uint8_t ctrlNum, uint8_t data);
uint8_t Controller_PopTx(uint8_t ctrlNum);
bool Controller_QueueTx(uint8_t ctrlNum, uint8_t data);
void Controller_TxComplete(uint8_t ctrlNum);
void Controller_TxTimeout(uint8_t ctrlNum);
void Controller_TxExpired(uint8_t ctrlNum);
void Controller_RxExpired(uint8_t ctrlNum);
void Controller_RTSExpired(uint8_t ctrlNum);
void Controller_IdleExpired(uint8_t ctrlNum);
void Controller_SetButtons(uint8_t ctrlNum, uint32_t buttons);
void Controller_Connect(uint8_t ctrlNum, bool connected);
uint8_t Controller_GetTxValue(uint8_t index);

#endif
