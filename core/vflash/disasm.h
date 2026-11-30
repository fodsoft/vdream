#pragma once
#include <stdint.h>

/* Simple ARM/Thumb disassembler for V.Flash debugging */

int ArmDisasm(uint32_t addr, uint32_t insn, char* buf, int buflen);
int ThumbDisasm(uint32_t addr, uint16_t insn, char* buf, int buflen);
void Arm9_DumpRegs(const uint32_t r[16], uint32_t cpsr);
