// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "gpio.h"

static GPIO_t this;

bool GPIO_Init()
{
	memset(&this, 0, sizeof(GPIO_t));
	return (true);
}

void GPIO_Cleanup()
{
}

void GPIO_SaveState(SaveStateWriter write)
{
	write(&this, sizeof(GPIO_t));
}

bool GPIO_LoadState(SaveStateReader read)
{
	return read(&this, sizeof(GPIO_t));
}

void GPIO_Reset()
{
	this.config						  = 0x001f;
	this.ports[GPIO_PORTA].data		  = 0xffff;
	this.ports[GPIO_PORTA].buffer	  = 0xffff;
	this.ports[GPIO_PORTA].direction  = 0xffff;
	this.ports[GPIO_PORTA].attributes = 0xffff;
	this.ports[GPIO_PORTA].mask		  = 0xffff;
	this.ports[GPIO_PORTB].data		  = 0x00ff;
	this.ports[GPIO_PORTB].buffer	  = 0x00ff;
	this.ports[GPIO_PORTB].direction  = 0x00ff;
	this.ports[GPIO_PORTB].attributes = 0x00ff;
	this.ports[GPIO_PORTB].mask		  = 0x00ff;
	this.ports[GPIO_PORTC].data		  = 0xffff;
	this.ports[GPIO_PORTC].buffer	  = 0xffff;
	this.ports[GPIO_PORTC].direction  = 0xffff;
	this.ports[GPIO_PORTC].attributes = 0xffff;
	this.ports[GPIO_PORTC].mask		  = 0xffff;
}

uint16_t GPIO_Read(uint16_t addr)
{
	if (addr == 0x3d00)
		return (this.config);
	if (addr == 0x3d01 || addr == 0x3d06 || addr == 0x3d0b)
	{
		uint8_t port	 = (addr - 0x3d01) / 5;
		uint16_t buffer	 = this.regs[2 + port * 5];
		uint16_t dir	 = this.regs[3 + port * 5];
		uint16_t attr	 = this.regs[4 + port * 5];
		uint16_t special = this.regs[5 + port * 5];
		uint16_t push	 = dir;
		uint16_t pull	 = (~dir) & (~attr);
		uint16_t what	 = (buffer & (push | pull));
		what ^= (dir & ~attr);
		what &= ~special;
		what = (what & ~pull);
		switch (port)
		{
			case GPIO_PORTA:
				what |= GPIO_GetIOA(push & ~special) & pull;
				break;
			case GPIO_PORTB:
				what |= GPIO_GetIOB(push & ~special) & pull;
				break;
			case GPIO_PORTC:
				what |= GPIO_GetIOC(push & ~special) & pull;
				break;
		}
		this.regs[1 + port * 5] = what;
	}
	return (this.regs[addr - GPIO_START]);
}

void GPIO_Write(uint16_t addr, uint16_t data)
{
	if (addr == 0x3d00)
	{
		this.config = data;
		return;
	}
	if (addr == 0x3d01 || addr == 0x3d06 || addr == 0x3d0b)
		addr++;
	this.regs[addr - GPIO_START] = data;
	uint8_t port				 = (addr - 0x3d01) / 5;
	uint16_t buffer				 = this.regs[2 + port * 5];
	uint16_t dir				 = this.regs[3 + port * 5];
	uint16_t attr				 = this.regs[4 + port * 5];
	uint16_t special			 = this.regs[5 + port * 5];
	uint16_t push				 = dir;
	uint16_t pull				 = (~dir) & (~attr);
	uint16_t what				 = (buffer & (push | pull));
	what ^= (dir & ~attr);
	what &= ~special;
	switch (port)
	{
		case GPIO_PORTA:
			GPIO_SetIOA(what, push & ~special);
			break;
		case GPIO_PORTB:
			GPIO_SetIOB(what, push & ~special);
			break;
		case GPIO_PORTC:
			GPIO_SetIOC(what, push & ~special);
			break;
	}
	what					= (what & ~pull);
	this.regs[1 + port * 5] = what;
}

uint16_t GPIO_GetIOA(uint16_t mask)
{
	if (g_console == CONSOLE_VSMILEBABY)
	{
		uint16_t logo_bit = (this.region & 0x10) ? 0x0080 : 0x0000;
		return (0x0302 | logo_bit);
	}
	return (0x0000);
}

void GPIO_SetIOA(uint16_t data, uint16_t mask)
{
}

uint16_t GPIO_GetIOB(uint16_t mask)
{
	if (g_console == CONSOLE_VSMILEBABY)
		return (0x0080);
	return (0x00c8 | Bus_GetChipSelectMode());
}

void GPIO_SetIOB(uint16_t data, uint16_t mask)
{
	if (mask & 7)
		Bus_SetChipSelectMode((data & 7));
}

uint16_t GPIO_GetIOC(uint16_t mask)
{
	uint16_t data = this.region;
	data |= Controller_GetRequests();
	return (data);
}

void GPIO_SetIOC(uint16_t data, uint16_t mask)
{
	if ((mask >> 8) & 1)
		Controller_SetSelect(0, (data >> 8) & 1);
	if ((mask >> 9) & 1)
		Controller_SetSelect(1, (data >> 9) & 1);
}

void GPIO_SetRegion(uint8_t region)
{
	/* Only the four language bits: the intro and test-point straps above
	 * them are not the region's to touch (this used to wipe them). */
	this.region = (uint16_t)((this.region & ~0xf) | (region & 0xf));
}

void GPIO_SetIntroEnable(bool shouldShowIntro)
{
	this.region &= 0xffcf;
	this.region |= shouldShowIntro ? 0x30 : 0x20;
}
