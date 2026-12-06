// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "trace.h"
#include "cp15.h"
#include <string.h>
#include <stdio.h>

/* ARM926EJ-S CP15 implementation
 * Reference: ARM926EJ-S Technical Reference Manual (ARM DDI 0198E)
 */

/* ARM926EJ-S specific ID values */
#define ARM926_MAIN_ID 0x41069265	 /* ARM, v5TEJ, ARM926EJ-S */
#define ARM926_CACHE_TYPE 0x1D172172 /* 8KB I-cache, 8KB D-cache, write-back */

void Cp15_Reset(CP15* cp)
{
	uint32_t gen = cp->tlb_gen;
	memset(cp, 0, sizeof(CP15));
	cp->tlb_gen = gen + 1;

	/* c0 - ID registers */
	cp->id		   = ARM926_MAIN_ID;
	cp->cache_type = ARM926_CACHE_TYPE;
	cp->tcm_status = 0x00010001; /* 16KB DTCM, 16KB ITCM */

	/* c1 - Control: reset state has MMU/caches disabled */
	cp->control = 0x00000078; /* bits 3,4,5,6 are RAO (read as one) */

	cp->domain = 0;
	cp->ttb	   = 0;
	cp->pid	   = 0;

	cp->mmu_enabled	   = 0;
	cp->dcache_enabled = 0;
	cp->icache_enabled = 0;
	cp->write_buffer   = 0;
	cp->hivec		   = 0;

	TRACE(TRACE_MMU, "[CP15] Reset: ID=0x%08X\n", cp->id);
}

uint32_t Cp15_Read(CP15* cp, uint32_t crn, uint32_t crm, uint32_t op2)
{
	switch (crn)
	{
		case 0: /* ID registers */
			switch (op2)
			{
				case 0:
					return cp->id;
				case 1:
					return cp->cache_type;
				case 2:
					return cp->tcm_status;
				default:
					return 0;
			}
		case 1: /* Control */
			return cp->control;
		case 2: /* TTB */
			return cp->ttb;
		case 3: /* Domain */
			return cp->domain;
		case 5: /* Fault status */
			return (crm == 0) ? cp->dfsr : cp->ifsr;
		case 6: /* Fault address */
			return cp->dfar;
		case 9: /* TCM */
			return (op2 == 0) ? cp->dtcm_base : cp->itcm_base;
		case 13: /* PID / Context ID */
			return (op2 == 0) ? cp->pid : cp->context_id;
		default:
			TRACE(TRACE_MMU, "[CP15] Read unknown CRn=%u CRm=%u op2=%u\n", crn, crm, op2);
			return 0;
	}
}

void Cp15_Write(CP15* cp, uint32_t crn, uint32_t crm, uint32_t op2, uint32_t val)
{
	switch (crn)
	{
		case 1:
		{ /* Control register */
			int was_mmu		   = cp->mmu_enabled;
			cp->control		   = (val & ~0x00000078u) | 0x00000078u; /* bits 3-6 RAO */
			cp->mmu_enabled	   = (val & CP15_CTRL_MMU) ? 1 : 0;
			cp->dcache_enabled = (val & CP15_CTRL_DCACHE) ? 1 : 0;
			cp->icache_enabled = (val & CP15_CTRL_ICACHE) ? 1 : 0;
			cp->write_buffer   = (val & CP15_CTRL_WBUF) ? 1 : 0;
			cp->hivec		   = (val & CP15_CTRL_HIVEC) ? 1 : 0;
			if (was_mmu != cp->mmu_enabled)
				cp->tlb_gen++;
			/* Log MMU enable transition (not repeated context switch writes) */
			if (!was_mmu && cp->mmu_enabled)
			{
				TRACE(TRACE_MMU, "[CP15] MMU ENABLED! TTB=0x%08X HIVEC=%d\n", cp->ttb, cp->hivec);
				TRACE(TRACE_MMU, "[CP15] Control=0x%08X DC=%d IC=%d\n", cp->control, cp->dcache_enabled,
					  cp->icache_enabled);
				/* Page table dump removed */
			}
			break;
		}
		case 2: /* TTB */
			cp->ttb = val & ~0x3FFFu;
			cp->tlb_gen++;
			TRACE(TRACE_MMU, "[CP15] TTB=0x%08X\n", cp->ttb);
			break;
		case 3: /* Domain */
			cp->domain = val;
			break;
		case 5: /* Fault status */
			if (crm == 0)
				cp->dfsr = val;
			else
				cp->ifsr = val;
			break;
		case 6: /* Fault address */
			cp->dfar = val;
			break;
		case 7: /* Cache operations */
			switch ((crm << 4) | op2)
			{
				case 0x00:
					break; /* WFI */
				case 0x40:
					break; /* Invalidate I-cache */
				case 0x60:
					break; /* Invalidate D-cache */
				case 0x6A:
					break; /* Clean D-cache by MVA */
				case 0x6B:
					break; /* Invalidate D-cache by index */
				case 0xEA:
					break; /* Clean+invalidate D-cache by MVA */
				case 0x5A:
					break; /* Drain write buffer */
				default:
					break;
			}
			break;
		case 8: /* TLB operations — invalidate TLB */
			/* CRm=7: unified, CRm=5: I-TLB, CRm=6: D-TLB
			 * op2=0: invalidate all, op2=1: invalidate by MVA - hw.c's
			 * whole TLB goes either way */
			cp->tlb_gen++;
			break;
		case 9: /* TCM */
			if (op2 == 0)
			{
				cp->dtcm_base = val;
				TRACE(TRACE_MMU, "[CP15] DTCM base=0x%08X\n", val);
			}
			else
			{
				cp->itcm_base = val;
				TRACE(TRACE_MMU, "[CP15] ITCM base=0x%08X\n", val);
			}
			break;
		case 13: /* PID */
			if (op2 == 0)
				cp->pid = val;
			else
				cp->context_id = val;
			break;
		default:
			TRACE(TRACE_MMU, "[CP15] Write unknown CRn=%u CRm=%u op2=%u val=0x%08X\n", crn, crm, op2, val);
	}
}

/* Simple MMU translation — first-level descriptor lookup
 * V.Flash likely uses flat section mapping (1MB sections)
 * Full page table Walk not needed for basic operation */
uint32_t Cp15_Translate(CP15* cp, uint32_t vaddr, uint8_t* mem, uint32_t mem_base, uint32_t mem_size)
{
	if (!cp->mmu_enabled)
		return vaddr;

	/* Get first-level descriptor */
	uint32_t ttb	  = cp->ttb;
	uint32_t l1_index = vaddr >> 20;
	uint32_t l1_pa	  = ttb + (l1_index << 2);

	if (l1_pa < mem_base || l1_pa + 4 > mem_base + mem_size)
		return vaddr; /* Out of range — pass through */

	uint32_t desc = *(uint32_t*)(mem + (l1_pa - mem_base));
	uint32_t type = desc & 3;

	switch (type)
	{
		case 0: /* Fault */
			TRACE(TRACE_MMU, "[CP15] MMU fault: vaddr=0x%08X L1[%u]=0x%08X\n", vaddr, l1_index, desc);
			return vaddr;
		case 1: /* Coarse page table — not implemented, pass through */
			return vaddr;
		case 2: /* Section (1MB) */
			return (desc & 0xFFF00000u) | (vaddr & 0x000FFFFFu);
		case 3: /* Fine page table — not implemented, pass through */
			return vaddr;
	}
	return vaddr;
}
