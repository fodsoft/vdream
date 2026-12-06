// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "uart.h"

static UART_t this;

bool UART_Init()
{
	memset(&this, 0, sizeof(UART_t));
	return (true);
}

void UART_Cleanup()
{
}

void UART_SaveState(SaveStateWriter write)
{
	write(&this, sizeof(UART_t));
}

bool UART_LoadState(SaveStateReader read)
{
	return (read(&this, sizeof(UART_t)));
}

void UART_Reset()
{
	this.ctrl	 = 0x00ef;
	this.stat	 = 0x0003;
	this.baudLo	 = 0x00ff;
	this.baudHi	 = 0x00ff;
	this.tx		 = 0x00ff;
	this.rxHead	 = 0;
	this.rxTail	 = 0;
	this.rxEmpty = true;
}

void UART_Update(int32_t cycles)
{
	if (this.txTimer > 0)
	{
		this.txTimer -= cycles;
		if (this.txTimer <= 0)
			UART_TransmitTick();
	}
	if (this.rxTimer > 0)
	{
		this.rxTimer -= cycles;
		if (this.rxTimer <= 0)
			UART_ReceiveTick();
	}
}

uint16_t UART_Read(uint16_t addr)
{
	switch (addr)
	{
		case 0x3d30:
			return (this.ctrl);
		case 0x3d31:
			return (this.stat);
		case 0x3d33:
			return (this.baudLo);
		case 0x3d34:
			return (this.baudHi);
		case 0x3d35:
			return (this.txBuffer);
		case 0x3d36:
			return (UART_GetRxBuffer());
	}
	return (0x0000);
}

void UART_Write(uint16_t addr, uint16_t data)
{
	switch (addr)
	{
		case 0x3d30:
			UART_SetCtrl(data);
			return;
		case 0x3d31:
			UART_SetStat(data);
			return;
		case 0x3d32:
			if (data & 1)
				UART_Reset();
			return;
		case 0x3d33:
			this.baudLo = data & 0xff;
			UART_SetBaud();
			return;
		case 0x3d34:
			this.baudHi = data & 0xff;
			UART_SetBaud();
			return;
		case 0x3d35:
			UART_SetTxBuffer(data);
			return;
	}
}

void UART_SetCtrl(uint16_t data)
{
	if (!(data & 0x40))
	{
		this.rxAvailable = false;
		this.rxBuffer	 = 0;
	}
	if ((data ^ this.ctrl) & 0x80)
	{
		if (data & 0x80)
			this.stat |= 0x02;
		else
		{
			this.stat &= ~0x42;
			this.txTimer = 0;
		}
	}
	this.ctrl = data;
}

void UART_SetStat(uint16_t data)
{
	if (data & 0x01)
		this.stat &= ~0x01;
	if (data & 0x02)
		this.stat &= ~0x02;
	if (!(this.stat & 0x03))
		Misc_Write(0x3d22, 0x0100);
}

void UART_SetBaud()
{
	uint32_t baudRate = SYSCLOCK / (16 * (0x10000 - this.baud));
	if (baudRate != this.baudRate)
		this.baudRate = baudRate;
}

void UART_SetTxBuffer(uint16_t data)
{
	this.txBuffer = data;
	if (this.ctrl & 0x80)
	{
		this.stat &= ~0x02;
		this.stat |= 0x40;
		this.txTimer = this.baudRate;
	}
}

uint16_t UART_GetRxBuffer()
{
	if (this.rxAvailable)
	{
		this.stat &= ~0x81;
		if (!this.rxEmpty)
		{
			this.rxBuffer = UART_PopRx();
			if (!this.rxEmpty)
			{
				if (this.rxTimer <= 0)
					this.rxTimer = this.baudRate;
			}
			else
				this.rxAvailable = false;
		}
	}
	return (this.rxBuffer);
}

void UART_RxTimerReset()
{
	this.rxTimer = SYSCLOCK / 9600;
}

void UART_TransmitTick()
{
	Controller_ReceiveByte(this.txBuffer);
	this.stat |= 0x02;
	this.stat &= ~0x40;
	if (this.ctrl & 0x02)
		Misc_SetIRQFlags(0x3d22, 0x0100);
}

void UART_ReceiveTick()
{
	this.rxAvailable = true;
	this.stat |= 0x81;
	if (this.ctrl & 0x01)
		Misc_SetIRQFlags(0x3d22, 0x0100);
}

bool UART_PushRx(uint8_t data)
{
	if (!this.rxEmpty && (this.rxHead == this.rxTail))
		return (false);
	this.rxFifo[this.rxHead] = data;
	this.rxHead				 = (this.rxHead + 1) & 0xf;
	this.rxEmpty			 = false;
	this.rxTimer			 = this.baudRate;
	return (true);
}

uint8_t UART_PopRx()
{
	if (this.rxEmpty)
		return (0x00);
	uint8_t data = this.rxFifo[this.rxTail];
	this.rxTail	 = (this.rxTail + 1) & 0xf;
	this.rxEmpty = (this.rxHead == this.rxTail);
	return (data);
}
// FODSOFT(TM). Neo Fodere de Frutos.