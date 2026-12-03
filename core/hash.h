// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* SHA-1 and CRC-32, the two checksums MAME's software lists use, so the
 * values in tools/data/ can be copied straight from them. */

typedef struct
{
	uint32_t state[5];
	uint64_t length; /* bytes hashed so far */
	uint8_t	 block[64];
	uint32_t used;
} Sha1;

void Sha1_Init(Sha1* ctx);
void Sha1_Update(Sha1* ctx, const void* data, size_t size);
void Sha1_Final(Sha1* ctx, uint8_t out[20]);

uint32_t Crc32_Update(uint32_t crc, const void* data, size_t size);

/* 40 lowercase hex characters + NUL. */
void Hash_ToHex(const uint8_t* bytes, size_t count, char* out);

/* Hashes a whole file. crc may be NULL. */
bool Hash_File(const char* path, char sha1Hex[41], uint32_t* crc, uint64_t* size);

/* Long jobs (hashing a disc, loading it into memory) call Hash_Busy() now and
 * then so a host that runs them on its UI thread can keep its window alive. */
typedef void (*HashBusyHook)(void* user);
void Hash_SetBusyHook(HashBusyHook hook, void* user);
void Hash_Busy(void);
