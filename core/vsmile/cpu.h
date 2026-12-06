// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef CPU_H
#	define CPU_H
#	include "vsmile.h"
#	include "defs.h"

typedef void (*Func_t)();

enum
{
	FIQSRC_PPU = 0,
	FIQSRC_SPU,
	FIQSRC_TIMERA,
	FIQSRC_TIMERB,
	FIQSRC_UART,
	FIQSRC_EXT,
	FIQSRC_ADC,
	FIQSRC_NONE
};

typedef union
{
	uint16_t raw;
	struct
	{
		uint16_t cs : 6;
		uint16_t c : 1;
		uint16_t s : 1;
		uint16_t n : 1;
		uint16_t z : 1;
		uint16_t ds : 6;
	};
} SR_t;

typedef union
{
	uint16_t raw;
	uint8_t imm : 6;
	struct
	{
		uint16_t opB : 3;
		uint16_t opN : 3;
		uint16_t op1 : 3;
		uint16_t opA : 3;
		uint16_t op0 : 4;
	};
} Ins_t;

typedef struct CPU_t
{
	union
	{
		uint16_t r[8];
		struct
		{
			uint16_t sp;
			uint16_t r1, r2, r3, r4;
			uint16_t bp;
			SR_t sr;
			uint16_t pc;
		};
	};
	Ins_t ins;
	uint16_t opr1, opr2;
	uint32_t result;
	uint32_t aluAddr;
	uint8_t sb;
	uint8_t sbBanked[3];
	bool irqEnabled, fiqEnabled;
	bool irqActive, fiqActive;
	bool irqPending;
	bool fiq;
	uint8_t fiqSource;
	bool firMov;
	int32_t cycles;
} CPU_t;

bool CPU_Init();
void CPU_Cleanup();
void CPU_SaveState(SaveStateWriter write);
bool CPU_LoadState(SaveStateReader read);
void CPU_Reset();
int32_t CPU_Tick();
void CPU_OpADD();
void CPU_OpADC();
void CPU_OpSUB();
void CPU_OpSBC();
void CPU_OpCMP();
void CPU_OpNEG();
void CPU_OpXOR();
void CPU_OpLD();
void CPU_OpOR();
void CPU_OpAND();
void CPU_OpTST();
void CPU_OpSTR();
void CPU_OpSPC();
void CPU_OpMULU();
void CPU_OpMULS();
void CPU_OpCALL();
void CPU_OpJMPF();
void CPU_OpMISC();
void CPU_OpJCC();
void CPU_OpJCS();
void CPU_OpJSC();
void CPU_OpJSS();
void CPU_OpJNE();
void CPU_OpJE();
void CPU_OpJPL();
void CPU_OpJMI();
void CPU_OpJBE();
void CPU_OpJA();
void CPU_OpJLE();
void CPU_OpJG();
void CPU_OpJVC();
void CPU_OpJVS();
void CPU_OpJMP();
void CPU_OpPOP();
void CPU_OpPSH();
void CPU_OpBAD();
void CPU_AddrBPImm6();
void CPU_AddrImm6();
void CPU_AddrUnknown();
void CPU_AddrIndirect();
void CPU_AddrExtended();
void CPU_AddrShift();
void CPU_AddrRotate();
void CPU_AddrImm6Addr();
void CPU_AddrExRb();
void CPU_AddrExImm16();
void CPU_AddrExImm16Addr();
void CPU_AddrExImm16AddrReverse();
void CPU_AddrExASR();
uint32_t CPU_GetCSPC();
void CPU_SetCSPC(uint32_t newPC);
void CPU_IncCSPC(int8_t offset);
uint32_t CPU_GetDS(uint8_t index);
void CPU_SetDS(uint8_t index, uint32_t data);
void CPU_IncDS(uint8_t index, int16_t offset);
uint32_t CPU_GetDataSegment();
void CPU_SetDataSegment(uint32_t data);
uint16_t CPU_FetchNext();
void CPU_Branch();
void CPU_Push(uint16_t data, uint8_t index);
uint16_t CPU_Pop(uint8_t index);
void CPU_ActivatePendingIRQs();
void CPU_TestIRQ();
void CPU_DoIRQ(uint8_t irqNum);
void CPU_DoFIQ();
void CPU_SetFIQSource(uint16_t fiqSource);
void CPU_TriggerFIQ(uint16_t fiqSource);
void CPU_PrintCPUState();
CPU_t CPU_GetCpu();
CPU_t* CPU_GetCpuPtr();

#endif
// FODSOFT(TM). Neo Fodere de Frutos.