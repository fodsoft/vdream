// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef UNSP_DISASM_H
#define UNSP_DISASM_H
#include <stddef.h>
#include <stdint.h>

/* Disassembles the unSP instruction at word address `addr` (CS:PC as one
 * 22-bit number). Returns its length in words, 1 or 2. */
int Unsp_Disassemble(uint32_t addr, char* out, size_t size);

/* Reads a word without side effects; 0 and a false return for the I/O window. */
int Unsp_PeekWord(uint32_t wordAddr, uint16_t* out);

#endif
