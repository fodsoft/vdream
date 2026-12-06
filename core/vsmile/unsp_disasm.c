// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "unsp_disasm.h"
#include "bus.h"
#include "cpu.h"
#include <stdio.h>
#include <string.h>

/* unSP disassembler. The decoding mirrors cpu.c exactly (same field names,
 * same table selection), so what is listed is what CPU_Tick would run.
 *
 *   word   : op0[15:12] opA[11:9] op1[8:6] opN[5:3] opB[2:0]    imm6 = [5:0]
 *   family : op1 == 2                  -> push / pop
 *            opA == 7 && op1 < 2       -> conditional jump, +/- imm6 words
 *            op0 == 15                 -> mul, call, jmpf, interrupt control
 *            anything else             -> ALU: rA = rA <op> operand
 */

static const char* const s_reg[8] = {"sp", "r1", "r2", "r3", "r4", "bp", "sr", "pc"};
static const char* const s_alu[16] = {"add", "adc", "sub", "sbc", "cmp", "???", "neg", "???",
									  "xor", "ld",	"or",  "and", "test", "st",  "???", "???"};
static const char* const s_jmp[16] = {"jcc", "jcs", "jsc", "jss", "jne", "jz", "jpl", "jmi",
									  "jbe", "ja",	"jle", "jg",  "jvc", "jvs", "jmp", "???"};

/* Reading must never poke a hardware register (a read of some of them
 * acknowledges an interrupt or pops a FIFO), so the I/O window reads as 0. */
static uint16_t Peek(uint32_t wordAddr)
{
	uint16_t low = (uint16_t)wordAddr;

	if ((wordAddr >> 16) == 0 && low >= 0x2800 && low < 0x4000)
		return 0;
	return Bus_Load(wordAddr);
}

int Unsp_PeekWord(uint32_t wordAddr, uint16_t* out)
{
	uint16_t low = (uint16_t)wordAddr;

	*out = Peek(wordAddr);
	return !((wordAddr >> 16) == 0 && low >= 0x2800 && low < 0x4000);
}

static int NeedsSecondWord(uint16_t w)
{
	unsigned op0 = w >> 12, opA = w >> 9 & 7, op1 = w >> 6 & 7, opN = w >> 3 & 7;

	if (op0 == 15)
		return op1 == 1 || op1 == 2; /* call / jmpf */
	if (op1 == 2 || (opA == 7 && op1 < 2))
		return 0;
	return op1 == 4 && (opN == 1 || opN == 2 || opN == 3);
}

static void Operand(char* o, size_t n, unsigned op0, unsigned op1, unsigned opN, unsigned opB, unsigned imm, uint16_t w2, unsigned opA,
					int* isMem, int* isStoreRev)
{
	static const char* const ind[8] = {"[%s]", "[%s--]", "[%s++]", "[++%s]", "ds:[%s]", "ds:[%s--]", "ds:[%s++]", "ds:[++%s]"};
	char					 tmp[32];

	*isMem		= 0;
	*isStoreRev = 0;
	switch (op1)
	{
		case 0:
			snprintf(o, n, "[bp+0x%02X]", imm);
			*isMem = 1;
			break;
		case 1:
			snprintf(o, n, "#0x%02X", imm);
			break;
		case 3:
			snprintf(tmp, sizeof tmp, ind[opN], s_reg[opB]);
			snprintf(o, n, "%s", tmp);
			*isMem = 1;
			break;
		case 4:
			switch (opN)
			{
				case 0:
					snprintf(o, n, "%s", s_reg[opB]);
					break;
				case 1: /* LD ignores rB: it is a plain load of the constant */
					if (op0 == 9)
						snprintf(o, n, "#0x%04X", w2);
					else
						snprintf(o, n, "%s, #0x%04X", s_reg[opB], w2);
					break;
				case 2:
					if (op0 == 9)
						snprintf(o, n, "[0x%04X]", w2);
					else
						snprintf(o, n, "%s, [0x%04X]", s_reg[opB], w2);
					*isMem = 1;
					break;
				case 3:
					if (op0 == 9)
						snprintf(o, n, "[0x%04X], %s", w2, s_reg[opA]);
					else
						snprintf(o, n, "[0x%04X], %s, %s", w2, s_reg[opA], s_reg[opB]);
					*isStoreRev = 1;
					break;
				default:
					snprintf(o, n, "%s asr %u", s_reg[opB], opN - 3);
					break;
			}
			break;
		case 5:
			if (opN & 4)
				snprintf(o, n, "%s lsr %u", s_reg[opB], opN - 3);
			else
				snprintf(o, n, "%s lsl %u", s_reg[opB], opN + 1);
			break;
		case 6:
			if (opN & 4)
				snprintf(o, n, "%s ror %u", s_reg[opB], opN - 3);
			else
				snprintf(o, n, "%s rol %u", s_reg[opB], opN + 1);
			break;
		case 7:
			snprintf(o, n, "[0x%02X]", imm);
			*isMem = 1;
			break;
		default:
			snprintf(o, n, "?");
			break;
	}
}

int Unsp_Disassemble(uint32_t addr, char* out, size_t size)
{
	uint16_t w = Peek(addr), w2 = 0;
	unsigned op0 = w >> 12, opA = w >> 9 & 7, op1 = w >> 6 & 7, opN = w >> 3 & 7, opB = w & 7, imm = w & 0x3f;
	int		 len = 1;
	char	 o[96];

	if (NeedsSecondWord(w))
	{
		w2	= Peek(addr + 1);
		len = 2;
	}
	if (w == 0x9a98)
	{
		snprintf(out, size, "reti");
		return 1;
	}
	if (op0 == 15) /* the special family, chosen by op1 */
	{
		switch (op1)
		{
			case 0:
				snprintf(out, size, "mul.uu %s, %s", s_reg[opA], s_reg[opB]);
				return 1;
			case 4:
				snprintf(out, size, "mul.us %s, %s", s_reg[opA], s_reg[opB]);
				return 1;
			case 1:
				snprintf(out, size, "call 0x%02X:%04X", imm, w2);
				return 2;
			case 2:
				snprintf(out, size, "jmpf 0x%02X:%04X", imm, w2);
				return 2;
			case 5:
				switch (imm)
				{
					case 0x00:
						snprintf(out, size, "int off");
						break;
					case 0x01:
						snprintf(out, size, "int irq");
						break;
					case 0x03:
						snprintf(out, size, "int irq,fiq");
						break;
					case 0x04:
						snprintf(out, size, "fir_mov on");
						break;
					case 0x05:
						snprintf(out, size, "fir_mov off");
						break;
					case 0x08:
						snprintf(out, size, "irq off");
						break;
					case 0x09:
						snprintf(out, size, "irq on");
						break;
					case 0x0c:
						snprintf(out, size, "fiq off");
						break;
					case 0x0e:
						snprintf(out, size, "fiq on");
						break;
					case 0x25:
						snprintf(out, size, "nop");
						break;
					default:
						snprintf(out, size, "misc 0x%02X", imm);
						break;
				}
				return 1;
			default:
				snprintf(out, size, "dw 0x%04X  ; invalid", w);
				return 1;
		}
	}
	if (op1 == 2) /* push / pop */
	{
		if (op0 == 13)
		{
			if (opN == 0)
				snprintf(out, size, "push [%s]", s_reg[opB]);
			else
				snprintf(out, size, "push %s-%s, [%s]", s_reg[(opA - (opN - 1)) & 7], s_reg[opA], s_reg[opB]);
			return 1;
		}
		if (op0 == 9)
		{
			if (opN == 0)
				snprintf(out, size, "pop [%s]", s_reg[opB]);
			else
				snprintf(out, size, "pop %s-%s, [%s]", s_reg[(opA + 1) & 7], s_reg[(opA + opN) & 7], s_reg[opB]);
			return 1;
		}
		snprintf(out, size, "dw 0x%04X  ; invalid", w);
		return 1;
	}
	if (opA == 7 && op1 < 2) /* conditional jumps, relative to the next word */
	{
		uint32_t target = op1 ? addr + 1 - imm : addr + 1 + imm;

		if (op0 == 15 || !strcmp(s_jmp[op0], "???"))
		{
			snprintf(out, size, "dw 0x%04X  ; invalid", w);
			return 1;
		}
		snprintf(out, size, "%s 0x%06X", s_jmp[op0], target & 0x3fffff);
		return 1;
	}
	if (!strcmp(s_alu[op0], "???"))
	{
		snprintf(out, size, "dw 0x%04X  ; invalid", w);
		return 1;
	}
	{
		int isMem, isRev;

		Operand(o, sizeof o, op0, op1, opN, opB, imm, w2, opA, &isMem, &isRev);
		if (op0 == 13 && isMem && !isRev)
			snprintf(out, size, "st %s, %s", s_reg[opA], o); /* operand is the destination */
		else if (isRev)
			snprintf(out, size, "%s %s", s_alu[op0], o);
		else
			snprintf(out, size, "%s %s, %s", s_alu[op0], s_reg[opA], o);
	}
	return len;
}
