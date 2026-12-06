// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "baby.h"
#include "uart.h"

#define MODE_PLAY 0x0400
#define MODE_WATCH 0x0800
#define MODE_EXPLORE 0x0c00
/* Sent for "nothing pressed": released button, or a switch change. */
#define CODE_IDLE 0x0080

static uint16_t s_mode = MODE_PLAY;
static uint32_t s_held;

/* Same codes MAME's vsmileb driver sends. The three mode keys carry none:
 * they only move the switch. */
static const uint16_t s_codes[NUM_BABY_INPUTS] = {
	[INPUT_BABY_YELLOW] = 0x01fe, [INPUT_BABY_BLUE] = 0x03ee, [INPUT_BABY_ORANGE] = 0x03de,
	[INPUT_BABY_GREEN] = 0x03be,  [INPUT_BABY_RED] = 0x02fe,  [INPUT_BABY_CLOUD] = 0x03f6,
	[INPUT_BABY_BALL] = 0x03fa,	  [INPUT_BABY_EXIT] = 0x03fc};

static const uint16_t s_modes[3] = {MODE_PLAY, MODE_WATCH, MODE_EXPLORE};

static void Send(uint16_t packet)
{
	UART_PushRx((uint8_t)(packet >> 8));
	UART_RxTimerReset();
	UART_PushRx((uint8_t)(packet & 0xff));
	UART_RxTimerReset();
}

void Baby_Reset(void)
{
	s_mode = MODE_PLAY;
	s_held = 0;
	Send(s_mode | CODE_IDLE);
}

void Baby_SetButtons(uint32_t mask)
{
	uint32_t changed = mask ^ s_held;

	s_held = mask;
	for (int i = 0; i < NUM_BABY_INPUTS; i++)
	{
		bool pressed;

		if (!(changed & (1u << i)))
			continue;
		pressed = (mask & (1u << i)) != 0;
		if (i >= INPUT_BABY_MODE1)
		{
			/* The switch takes effect when its key is let go. */
			if (!pressed)
			{
				s_mode = s_modes[i - INPUT_BABY_MODE1];
				Send(s_mode | CODE_IDLE);
			}
		}
		else
			Send(pressed ? (uint16_t)(s_mode | s_codes[i]) : (uint16_t)(s_mode | CODE_IDLE));
	}
}

void Baby_SaveState(SaveStateWriter write)
{
	write(&s_mode, sizeof(s_mode));
	write(&s_held, sizeof(s_held));
}

bool Baby_LoadState(SaveStateReader read)
{
	return (read(&s_mode, sizeof(s_mode)) && read(&s_held, sizeof(s_held)));
}
