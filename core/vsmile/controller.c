// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "controller.h"
#include "video.h"
#include "sound.h"
#include "baby.h"

static Controller_t controllers[2];
/* What the pad has to say about each group of buttons. The values are the
 * ones MAME's V.Smile pad sends; colors use bits Green=1, Blue=2, Yellow=4,
 * Red=8 and the face buttons are numbered OK=1, Quit=2, Help=3, ABC=4. */
static uint8_t UpDownCode(uint32_t held)
{
	bool up	  = (held & (1u << INPUT_UP)) != 0;
	bool down = (held & (1u << INPUT_DOWN)) != 0;

	if (up)
		return (0x87);
	if (down)
		return (0x8f);
	return (0x80);
}

static uint8_t LeftRightCode(uint32_t held)
{
	bool left  = (held & (1u << INPUT_LEFT)) != 0;
	bool right = (held & (1u << INPUT_RIGHT)) != 0;

	if (left)
		return (0xcf);
	if (right)
		return (0xc7);
	return (0xc0);
}

static uint8_t ColorsCode(uint32_t held)
{
	uint8_t code = 0x90;

	if (held & (1u << INPUT_GREEN))
		code |= 0x01;
	if (held & (1u << INPUT_BLUE))
		code |= 0x02;
	if (held & (1u << INPUT_YELLOW))
		code |= 0x04;
	if (held & (1u << INPUT_RED))
		code |= 0x08;
	return (code);
}

bool Controller_Init()
{
	for (int32_t i = 0; i < 2; i++)
	{
		Controller_t* this = &controllers[i];
		memset(this, 0, sizeof(Controller_t));
		this->txEmpty	= true;
		this->txTimer	= Alarm_Init(SYSCLOCK / 9600, (AlarmFunc_t)Controller_TxExpired, i);
		this->rxTimer	= Alarm_Init(SYSCLOCK / 9600, (AlarmFunc_t)Controller_RxExpired, i);
		this->rtsTimer	= Alarm_Init(SYSCLOCK, (AlarmFunc_t)Controller_RTSExpired, i);
		this->idleTimer = Alarm_Init(SYSCLOCK, (AlarmFunc_t)Controller_IdleExpired, i);
	}
	if (g_console == CONSOLE_VSMILEBABY)
		return (true);
	Controller_Connect(0, true);
	return (true);
}

void Controller_Cleanup()
{
	for (int32_t i = 0; i < 2; i++)
	{
		Controller_t* this = &controllers[i];
		Alarm_Cleanup(this->rxTimer);
		Alarm_Cleanup(this->txTimer);
		Alarm_Cleanup(this->rtsTimer);
		Alarm_Cleanup(this->idleTimer);
	}
}

void Controller_SaveState(SaveStateWriter write)
{
	for (int32_t i = 0; i < 2; i++)
	{
		write(&controllers[i], sizeof(Controller_t));
		Alarm_SaveState(controllers[i].txTimer, write);
		Alarm_SaveState(controllers[i].rxTimer, write);
		Alarm_SaveState(controllers[i].rtsTimer, write);
		Alarm_SaveState(controllers[i].idleTimer, write);
	}
	Baby_SaveState(write);
}

bool Controller_LoadState(SaveStateReader read)
{
	for (int32_t i = 0; i < 2; i++)
	{
		Alarm_t* txTimer   = controllers[i].txTimer;
		Alarm_t* rxTimer   = controllers[i].rxTimer;
		Alarm_t* rtsTimer  = controllers[i].rtsTimer;
		Alarm_t* idleTimer = controllers[i].idleTimer;
		if (!read(&controllers[i], sizeof(Controller_t)))
			return (false);
		controllers[i].txTimer	 = txTimer;
		controllers[i].rxTimer	 = rxTimer;
		controllers[i].rtsTimer	 = rtsTimer;
		controllers[i].idleTimer = idleTimer;
		if (!Alarm_LoadState(controllers[i].txTimer, read))
			return (false);
		if (!Alarm_LoadState(controllers[i].rxTimer, read))
			return (false);
		if (!Alarm_LoadState(controllers[i].rtsTimer, read))
			return (false);
		if (!Alarm_LoadState(controllers[i].idleTimer, read))
			return (false);
	}
	return (Baby_LoadState(read));
}

void Controller_Tick(int32_t cycles)
{
	if (g_console == CONSOLE_VSMILEBABY)
		return;
	for (int32_t i = 0; i < 2; i++)
	{
		Controller_t* this = &controllers[i];
		Alarm_Tick(this->txTimer, cycles);
		Alarm_Tick(this->rxTimer, cycles);
		Alarm_Tick(this->rtsTimer, cycles);
		Alarm_Tick(this->idleTimer, cycles);
	}
}

uint8_t Controller_SendByte()
{
	if (controllers[0].select && !controllers[1].select)
		return (controllers[0].txBuffer);
	if (!controllers[0].select && controllers[1].select)
		return (controllers[1].txBuffer);
	if (controllers[0].select && controllers[1].select)
		return (controllers[0].txBuffer | controllers[1].txBuffer);
	return (0x00);
}

void Controller_ReceiveByte(uint8_t data)
{
	if (controllers[0].select)
	{
		controllers[0].rxBuffer = data;
		Alarm_Reset(controllers[0].rxTimer);
	}
	if (controllers[1].select)
	{
		controllers[1].rxBuffer = data;
		Alarm_Reset(controllers[1].rxTimer);
	}
}

bool Controller_PushTx(uint8_t ctrlNum, uint8_t data)
{
	Controller_t* this = &controllers[ctrlNum];
	if (!this->txEmpty && (this->txHead == this->txTail))
		return (false);
	this->txFifo[this->txHead] = data;
	this->txHead			   = (this->txHead + 1) & 0xf;
	this->txEmpty			   = false;
	return (true);
}

uint8_t Controller_PopTx(uint8_t ctrlNum)
{
	Controller_t* this = &controllers[ctrlNum];
	if (this->txEmpty)
		return (0x00);
	uint8_t data  = this->txFifo[this->txTail];
	this->txTail  = (this->txTail + 1) & 0xf;
	this->txEmpty = (this->txHead == this->txTail);
	return (data);
}

uint16_t Controller_GetRequests()
{
	bool rts[2];
	rts[0] = !Controller_GetRequest(0);
	rts[1] = !Controller_GetRequest(1);
	return ((rts[0] << 10) | (rts[1] << 12) | ((rts[0] && rts[1]) << 13));
}

void Controller_SetSelects(uint16_t data)
{
	Controller_SetSelect(0, (data & 0x100) != 0);
	Controller_SetSelect(1, (data & 0x200) != 0);
}

void Controller_SetRequest(uint8_t ctrlNum, bool request)
{
	Controller_t* this = &controllers[ctrlNum];
	if (this->request == request)
		return;
	Misc_SetIRQFlags(0x3d22, ctrlNum == 0 ? 0x0200 : 0x1000);
	this->request = request;
}

bool Controller_GetRequest(uint8_t ctrlNum)
{
	return (controllers[ctrlNum].request);
}

void Controller_SetSelect(uint8_t ctrlNum, bool select)
{
	Controller_t* this = &controllers[ctrlNum];
	if (this->select == select)
		return;
	if (select && !this->txEmpty && !this->txActive)
	{
		Alarm_Reset(this->rtsTimer);
		this->txActive = true;
		Alarm_Adjust(this->txTimer, SYSCLOCK / 9600);
	}
	this->select = select;
}

bool Controller_GetSelect(uint8_t ctrlNum)
{
	return (controllers[ctrlNum].select);
}

bool Controller_QueueTx(uint8_t ctrlNum, uint8_t data)
{
	Controller_t* this = &controllers[ctrlNum];
	bool wasEmpty	   = this->txEmpty;
	Controller_PushTx(ctrlNum, data);
	if (wasEmpty)
	{
		Controller_SetRequest(ctrlNum, true);
		if (this->select)
		{
			this->txActive = true;
			Alarm_Adjust(this->txTimer, SYSCLOCK / 9600);
		}
		else
			Alarm_Adjust(this->rtsTimer, SYSCLOCK / 2);
	}
	return (true);
}

/* Reports the pad's whole state to the game. It runs whenever the transmit
 * queue drains, which is how a pad that just woke up (or lost contact) tells
 * the game where every button is. Only the groups flagged stale are sent. */
void Controller_TxComplete(uint8_t ctrlNum)
{
	Controller_t* this = &controllers[ctrlNum];
	uint32_t held	   = this->held;

	if (this->stale & (STALE_UPDOWN | STALE_LEFTRIGHT))
	{
		this->sent = (this->sent & ~INPUT_DIRECTIONS) | (held & INPUT_DIRECTIONS);
		if (this->stale & STALE_UPDOWN)
			Controller_QueueTx(ctrlNum, UpDownCode(held));
		if (this->stale & STALE_LEFTRIGHT)
			Controller_QueueTx(ctrlNum, LeftRightCode(held));
	}
	if (this->stale & STALE_COLORS)
	{
		this->sent = (this->sent & ~INPUT_COLORS) | (held & INPUT_COLORS);
		Controller_QueueTx(ctrlNum, ColorsCode(held));
	}
	if (this->stale & STALE_BUTTONS)
	{
		this->sent = (this->sent & ~INPUT_BUTTONS) | (held & INPUT_BUTTONS);
		if ((this->stale & STALE_ENTER) && (held & (1u << INPUT_ENTER)))
			Controller_QueueTx(ctrlNum, 0xa1);
		if ((this->stale & STALE_EXIT) && (held & (1u << INPUT_EXIT)))
			Controller_QueueTx(ctrlNum, 0xa2);
		if ((this->stale & STALE_HELP) && (held & (1u << INPUT_HELP)))
			Controller_QueueTx(ctrlNum, 0xa3);
		if ((this->stale & STALE_ABC) && (held & (1u << INPUT_ABC)))
			Controller_QueueTx(ctrlNum, 0xa4);
		if (!(held & INPUT_BUTTONS))
			Controller_QueueTx(ctrlNum, 0xa0);
	}
	this->active = true;
	this->stale	 = 0;
	Alarm_Reset(this->idleTimer);
}
static void Controller_RxComplete(uint8_t ctrlNum)
{
	Controller_t* this = &controllers[ctrlNum];
	uint8_t data	   = this->rxBuffer;
	if (((data & 0xf0) == 0x70) || ((data & 0xf0) == 0xb0))
	{
		this->pastBytes[0] = ((data & 0xf0) == 0x70) ? 0x00 : this->pastBytes[1];
		this->pastBytes[1] = data;
		uint8_t response   = ((this->pastBytes[0] + this->pastBytes[1] + 0x0f) & 0x0f) ^ 0xb5;
		Controller_QueueTx(ctrlNum, response);
		Alarm_Reset(this->idleTimer);
		Alarm_Reset(this->txTimer);
	}
	if ((data & 0xf0) == 0x60)
		this->ledStatus = data & 0xf;
}

void Controller_TxTimeout(uint8_t ctrlNum)
{
	Controller_t* this = &controllers[ctrlNum];
	if (this->active)
	{
		Alarm_Reset(this->idleTimer);
		this->active	   = false;
		this->pastBytes[0] = 0x00;
		this->pastBytes[1] = 0x00;
		this->stale		   = STALE_ALL;
	}
	Controller_QueueTx(ctrlNum, 0x55);
	Alarm_Reset(this->txTimer);
}

void Controller_TxExpired(uint8_t ctrlNum)
{
	Controller_t* this = &controllers[ctrlNum];
	uint8_t data	   = Controller_PopTx(ctrlNum);
	UART_PushRx(data);
	UART_RxTimerReset();
	if (this->txEmpty)
		Controller_TxComplete(ctrlNum);
	if (this->txEmpty)
	{
		this->txActive = false;
		Controller_SetRequest(ctrlNum, false);
	}
	else if (this->select)
		Alarm_Adjust(this->txTimer, SYSCLOCK / 960);
	else
		this->txActive = false;
}

void Controller_RxExpired(uint8_t ctrlNum)
{
	Controller_RxComplete(ctrlNum);
}

void Controller_RTSExpired(uint8_t ctrlNum)
{
	Controller_t* this = &controllers[ctrlNum];
	if (!this->txEmpty)
	{
		this->txHead  = 0;
		this->txTail  = 0;
		this->txEmpty = true;
		Controller_TxTimeout(ctrlNum);
		if (this->txEmpty)
			Controller_SetRequest(ctrlNum, false);
	}
}

void Controller_IdleExpired(uint8_t ctrlNum)
{
	if (g_console == CONSOLE_VSMILEBABY)
		return;
	Controller_QueueTx(ctrlNum, 0x55);
	Alarm_Reset(controllers[ctrlNum].idleTimer);
}

/* The host's view of the pad. Only a pad that is awake reports changes as
 * they happen; a sleeping one is deliberately left alone, because poking RTS
 * from here would swallow the interrupt edge the keep-alive needs to wake the
 * game. Everything is sent in full the moment the pad wakes (TxComplete). */
void Controller_SetButtons(uint8_t ctrlNum, uint32_t buttons)
{
	Controller_t* this = &controllers[ctrlNum];
	uint32_t changed   = this->held ^ buttons;
	uint16_t flags	   = 0;

	this->held = buttons;
	if (!changed || !this->connected || !this->active)
		return;

	if (changed & ((1u << INPUT_UP) | (1u << INPUT_DOWN)))
		flags |= STALE_UPDOWN;
	if (changed & ((1u << INPUT_LEFT) | (1u << INPUT_RIGHT)))
		flags |= STALE_LEFTRIGHT;
	if (changed & INPUT_COLORS)
		flags |= STALE_COLORS;
	if (changed & (1u << INPUT_ENTER))
		flags |= STALE_ENTER;
	if (changed & (1u << INPUT_EXIT))
		flags |= STALE_EXIT;
	if (changed & (1u << INPUT_HELP))
		flags |= STALE_HELP;
	if (changed & (1u << INPUT_ABC))
		flags |= STALE_ABC;

	/* Mid-transmission: let TxComplete send it with the rest. */
	if (!this->txEmpty)
	{
		this->stale |= flags;
		return;
	}

	if (flags & STALE_UPDOWN)
		Controller_QueueTx(ctrlNum, UpDownCode(buttons));
	if (flags & STALE_LEFTRIGHT)
		Controller_QueueTx(ctrlNum, LeftRightCode(buttons));
	if (flags & STALE_COLORS)
		Controller_QueueTx(ctrlNum, ColorsCode(buttons));
	if (flags & STALE_BUTTONS)
	{
		uint32_t pressed = (this->sent ^ buttons) & buttons;

		if (pressed & (1u << INPUT_ENTER))
			Controller_QueueTx(ctrlNum, 0xa1);
		if (pressed & (1u << INPUT_EXIT))
			Controller_QueueTx(ctrlNum, 0xa2);
		if (pressed & (1u << INPUT_HELP))
			Controller_QueueTx(ctrlNum, 0xa3);
		if (pressed & (1u << INPUT_ABC))
			Controller_QueueTx(ctrlNum, 0xa4);
		if (!(buttons & INPUT_BUTTONS))
			Controller_QueueTx(ctrlNum, 0xa0);
	}
	this->sent = (this->sent & ~(INPUT_DIRECTIONS | INPUT_COLORS | INPUT_BUTTONS)) |
				 (buttons & (INPUT_DIRECTIONS | INPUT_COLORS | INPUT_BUTTONS));
	Alarm_Reset(this->idleTimer);
}

/* Plugging a pad in starts its keep-alive; pulling it out silences it so the
 * game stops seeing it. */
void Controller_Connect(uint8_t ctrlNum, bool connected)
{
	Controller_t* this = &controllers[ctrlNum];

	if (this->connected == connected)
		return;
	this->connected = connected;
	if (connected)
	{
		this->stale = STALE_ALL;
		Alarm_Reset(this->idleTimer);
		return;
	}
	Alarm_Stop(this->idleTimer);
	Alarm_Stop(this->rtsTimer);
	Alarm_Stop(this->txTimer);
	this->active = false;
	this->txHead = this->txTail = 0;
	this->txEmpty				= true;
	this->txActive				= false;
	Controller_SetRequest(ctrlNum, false);
}
uint8_t Controller_GetTxValue(uint8_t index)
{
	return (controllers[0].txFifo[index]);
}
