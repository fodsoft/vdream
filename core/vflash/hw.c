// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

/* Accurate-mode machine: see hw.h.
 *
 * The V.Flash SoC (LSI ZEVIO 1020) is the chip in the TI-Nspire Classic, so
 * the devices the boot ROM and µMORE touch follow Firebird's "classic" models
 * (github.com/nspire-emus/firebird, core/misc.c and core/interrupt.c). Every
 * access to an address nothing here models is logged once as [HW?]. */
#include "trace.h"
#include "platform.h"
#include "hw.h"
#include "envcache.h"
#include "machine.h"
#include "cdrom.h"
#include "cdsp.h"
#include "ge.h"
#include "jit.h"
#include "dynarec.h"
#include "zevio_dsp.h"
#include "midi.h"
#include "cdda_dma.h"
#include "threads.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>

#define RAM_BASE 0x10000000u
#define RAM_SIZE (16u * 1024 * 1024)
/* 0xB8000000 is the video engine: registers at 0x000-0x7FF, 0x1000-0x1FFF
 * and 0x2000+. 0x800-0xFFF is its palette RAM (256 x BGR555 at 0x800, bit 15
 * = transparent); the boot ROM borrows it to Run code before video is up. */
#define VE_BASE 0xB8000000u
#define SRAM_BASE 0xB8000800u
#define SRAM_SIZE 0x800u
#define MBOX_BASE 0xF8000000u /* 8 KB the kernel clears and flags at the top of */
#define MBOX_SIZE 0x2000u

/* Interrupt lines (Firebird interrupt.h). */
#define INT_VIDEO 21
#define INT_WATCHDOG 3
#define INT_POWER 15
/* Timer lines on the V.Flash: the kernel's timer ISR tests bits 5 and 6 of
 * the controller's masked status (0xDC000000), where the Nspire has 17-19. */
static const int timer_line[3] = {5, 6, 19};

#define TLB_SIZE 4096
/* Slice starts remembered by the idle detector, and how many slices in a row
 * it may pass over before one is run for real (devices that only change
 * memory, like DMA, are noticed at the next real slice). */
#define IDLE_HISTORY 8
#define IDLE_MAX_SKIP 31

/* One counter of a timer pair (see HW.tp). */
struct TimerPair
{
	uint16_t ticks, start, value, divider, control;
};

struct HW
{
	ARM9* cpu;
	const uint8_t* rom;
	uint32_t rom_size;
	uint8_t* ram;
	struct CDROM* cd;
	uint32_t* fb;
	uint32_t input;
	uint32_t pad_prev; /* controller buttons last frame (Edge events) */
	uint64_t frame;

	/* On-chip SRAM at 0xB8000000: the boot ROM copies code here and runs it. */
	uint8_t sram[SRAM_SIZE];
	uint8_t mbox[MBOX_SIZE];
	uint32_t ve[0x800 / 4];		 /* video engine 0xB8000000-0x7FF */
	uint32_t ve_mid[0x1000 / 4]; /* video engine 0xB8001000-0x1FFF */
	uint32_t ve_hi[0x1000 / 4];	 /* video engine 0xB8002000-0x2FFF */
	int ve_log;
	uint64_t vblanks;
	int scr_w, scr_h;

	/* Timer pairs at 0x90010000 (fast), 0x900C0000, 0x900D0000: count on a
	 * 32 kHz clock through a divider, reload on a completion value, raise an
	 * interrupt when timer 0 reaches one. */
	struct
	{
		struct TimerPair t[2];
		uint16_t compl [6];
		uint8_t int_mask, int_status;
	} tp[3];

	struct
	{
		uint32_t clocks_load, wake_mask, disable, disable2, clocks, done;
	} pmu;
	uint32_t boot_status; /* 0x900A000C: 0 = cold boot */
	time_t rtc_offset;
	time_t rtc_boot;	   /* RTC seconds at power-on (VFLASH_RTC, else host time) */
	uint32_t rtc_regs[64]; /* 0x90090000-0xFF: survive a soft reset */

	/* Interrupt controller at 0xDC000000. */
	struct
	{
		uint32_t active, raw, sticky_status, status, mask[2];
		uint8_t prev_limit[2], limit[2];
		uint32_t noninverted, sticky;
		uint8_t prio[32];
		int line[2];
	} ic;

	/* 16550-style UARTs at 0x90020000 and 0x90030000. */
	struct Uart
	{
		uint8_t ier, lcr, dll, dlm, pending;
		char line[256];
		int len;
		uint8_t rx[128];
		int rx_h, rx_n; /* bytes from the controller */
		uint8_t pk[64];
		int pk_len;
	} uart[2]; /* packet being sent to it */

	/* GPIO banks at 0x90000000 (A) and 0x900D0000 (B): four 8-bit ports each
	 * at stride 0x40; +0x10 direction, +0x14 output, +0x18 input. Bank B
	 * port 0 carries the power-on source the kernel checks at boot. */
	struct Gpio
	{
		uint8_t dir[4], out[4], in[4], regs[4][16];
	} gpio[2];

	uint32_t ssp[16]; /* 0x90080000: registers only */
	uint32_t ser[64]; /* 0xC4000000: serial shifter */
	CDSP dsp;		  /* servo DSP on the serial Bus */
	ZevioDSP zsp;	  /* separate programmable SoC DSP */
	Midi midi;
	uint64_t audio_acc;
	void* audio_ctx;
	void (*audio_push)(void*, const int16_t*, uint32_t);
	unsigned midi_trace_count;
	uint64_t cd_next_us;			/* next sector under the pickup */
	uint64_t cd_tick_us, cd_tmo_us; /* +0x60 timers: next expiry */
	int cd_xfer;					/* target found: sectors stream in */
	uint32_t spi[16];				/* 0xA1000000: SPI master */
	/* The memory card (an 8 MB DataFlash) lives on the host's heap and is not part of a state:
	 * like a real card it keeps what was last written to it. The system flash is. */
	uint8_t* mc;					/* the card's contents, NULL: no card */
	uint8_t mc_buf[2][1024];		/* the DataFlash's two SRAM buffers */
	int mc_dirty;					/* written since it was last saved */
	uint8_t sf[0x10000];			/* the system flash, 64 KB */
	uint8_t sf_status;				/* its status register */
	int sf_aai;						/* auto address increment programming is running */
	uint32_t sf_aai_addr;
	int sf_dirty;
	uint32_t dma[0x200 / 4];		/* 0xBC000000: DMA controller */
	uint32_t mathu[16];				/* 0xA4000000: math unit */
	int dma_log;
	uint32_t lcd[0x400]; /* 0xA8000000: display controller */
	int lcd_log;
	uint32_t cd_sectors, cd_last_lba; /* sectors delivered (report) */
	int lcd_busy;					  /* a command list is running */
	uint64_t lcd_done_us;			  /* ... until then */
	GE ge;							  /* the graphics engine behind 0xA8000000 */
	int spi_log;
	int ser_log;
	uint32_t misc_hi[12]; /* 0x900A0010-0x3C */

	uint32_t cpu_hz;
	uint32_t timer_hz;	/* timer Pair input clock */
	uint64_t timer_acc; /* CPU cycles not yet turned into timer ticks, x timer_hz */
	uint64_t irqs, acks, ic24;
	uint32_t irq_by_line[32]; /* IRQs taken per line since the last report */

	/* Unmodelled accesses, logged once per address. */
	uint32_t seen[8192]; /* open-addressed set of (addr|w)+1 */
	int fault_log;

	/* VFLASH_IOHIST=<from>,<to>: MMIO accesses by (address, PC) over a frame
	 * window, to see what an idle kernel is still polling. */
	int hist_on;
	uint32_t trace_pc[16]; /* VFLASH_TRACEPC=a[:b...][,n] */
	int ntrace;
	uint32_t puts_pc; /* VFLASH_PUTS=<addr>[,reg]: print the C string in R0 (or Rreg) there */
	int puts_reg;
	uint64_t trace_from;		  /* VFLASH_TRACEFROM=<frame>: tracing starts there */
	uint32_t watch_lo, watch_len; /* VFLASH_WATCH=<addr>,<len> */
	int prof_on;
	struct
	{
		uint32_t pc, n;
	} prof[4096]; /* VFLASH_PROFILE samples */
	uint32_t bp[16];
	int nbp, bp_hit;
	int trace_left;
	uint64_t hist_from, hist_to;
	uint32_t hist_page; /* optional third field: only this pa >> 16 */
	struct
	{
		uint32_t addr, pc, n;
	} hist[4096];

	/* Software TLB: 4 KB virtual pages -> physical page, plus host pointers
	 * for pages wholly in RAM/ROM/mailbox (NULL: take the slow path). */
	struct
	{
		uint32_t tag, pa;
		uint8_t *rd, *wr;
	} tlb[TLB_SIZE];
	uint32_t tlb_gen;				 /* CP15 tlb_gen the entries belong to */
	uint8_t pt_page[RAM_SIZE >> 12]; /* RAM pages a table Walk has read */
	uint32_t ge_started;			 /* command lists Run since power-on */
	uint32_t idle_slices;			 /* 256-cycle slices of idle loop passed over (report) */

	/* Idle fast path: the CPU is considered to be spinning when, at the start
	 * of a slice, its registers equal those seen at a recent slice start and
	 * nothing has stored to memory or touched a device since. */
	int fastpath;	/* generic idle detection enabled */
	uint64_t touch; /* stores and device reads so far */
	unsigned idle_head, idle_run;
	int idle_prev_valid;
	struct IdleSnap
	{
		uint32_t pc, cpsr, r[15];
		uint64_t touch;
		int valid;
	} idle_hist[IDLE_HISTORY];
};

void Hw_SetInput(HW* hw, uint32_t b)
{
	hw->input = b;
}
void Hw_SetAudioSink(HW* hw, void* ctx, void (*push)(void*, const int16_t*, uint32_t))
{
	hw->audio_ctx  = ctx;
	hw->audio_push = push;
}
static int Midi_Sample(void* ctx, uint32_t a, int16_t* sample)
{
	HW* hw	   = ctx;
	uint32_t o = a - RAM_BASE;
	if (o >= RAM_SIZE - 1)
		return 0;
	*sample = (int16_t)(hw->ram[o] | hw->ram[o + 1] << 8);
	return 1;
}
static void Midi_Trace(void* ctx, unsigned voice, const uint32_t* r, uint32_t pc, int on)
{
	HW* hw = ctx;
	if (!r[0] && !r[1])
		return;
	if (hw->midi_trace_count++ >= 256)
		return;
	TRACE(TRACE_HW, "[MIDI] %s voice=%u PC=%08x active=%d regs", on ? "on" : "off", voice, pc,
		  (int)((hw->midi.active >> voice) & 1));
	for (int i = 0; i < 16; ++i)
		TRACE(TRACE_HW, " %08x", r[i]);
	TRACE(TRACE_HW, " samples");
	for (int i = 0; i < 8; ++i)
	{
		int16_t s;
		if (!Midi_Sample(hw, r[0] + 2 * i, &s))
			break;
		TRACE(TRACE_HW, " %04x", (uint16_t)s);
	}
	TRACE(TRACE_HW, "\n");
}

/* ---------------------------------------------------------------- logging */

static void Unmodelled(HW* hw, uint32_t pa, int w, int size, uint32_t v)
{
	uint32_t key = ((pa & ~3u) | (w ? 1 : 0)) + 1, n = 8192;
	uint32_t h = (key * 2654435761u) >> 19;
	uint32_t k;
	for (k = 0; k < n / 2; k++, h = (h + 1) & (n - 1))
	{
		if (hw->seen[h] == key)
			return;
		if (hw->seen[h] == 0)
		{
			hw->seen[h] = key;
			break;
		}
	}
	if (k == n / 2)
		return; /* table full: stop logging rather than flood */
	if (w)
		TRACE(TRACE_HW, "[HW?] write%d %08X = %08X  PC=%08X\n", size, pa, v, hw->cpu->r[15]);
	else
		TRACE(TRACE_HW, "[HW?] read%d  %08X        PC=%08X\n", size, pa, hw->cpu->r[15]);
}

/* ---------------------------------------------------------------- interrupts */

static int IcCurrent(HW* hw, int fiq)
{
	uint32_t m = hw->ic.status & hw->ic.mask[fiq];
	int limit = hw->ic.limit[fiq], cur = -1;
	/* Lowest line number wins a tie, so the set bits are visited in order. */
	while (m)
	{
		int i = CountTrailingZeros(m);
		m &= m - 1;
		if (hw->ic.prio[i] < limit)
		{
			cur	  = i;
			limit = hw->ic.prio[i];
		}
	}
	return cur;
}

/* The IRQ/FIQ outputs only change when the controller's state does, so they
 * are worked out then rather than on every instruction. */
static void IcRecalc(HW* hw)
{
	hw->ic.line[0] = IcCurrent(hw, 0) >= 0;
	hw->ic.line[1] = IcCurrent(hw, 1) >= 0;
}

static void IcUpdate(HW* hw)
{
	uint32_t prev = hw->ic.raw;
	hw->ic.raw	  = hw->ic.active ^ ~hw->ic.noninverted;
	hw->ic.sticky_status |= hw->ic.raw & ~prev;
	hw->ic.status = (hw->ic.raw & ~hw->ic.sticky) | (hw->ic.sticky_status & hw->ic.sticky);
	IcRecalc(hw);
}

static void IntSet(HW* hw, int n, int on)
{
	if (on)
		hw->ic.active |= 1u << n;
	else
		hw->ic.active &= ~(1u << n);
	IcUpdate(hw);
}

static uint32_t IcRead(HW* hw, uint32_t pa)
{
	int group = pa >> 8 & 3;
	if (group < 2)
	{
		int cur;
		switch (pa & 0xFF)
		{
			case 0x00:
				return hw->ic.status & hw->ic.mask[group];
			case 0x04:
				return hw->ic.status;
			case 0x08:
			case 0x0C:
				return hw->ic.mask[group];
			case 0x20:
				cur = IcCurrent(hw, group);
				return cur < 0 ? 0 : cur;
			case 0x24:
				hw->ic24++;
				cur = IcCurrent(hw, group);
				if (cur < 0)
					cur = 0;
				hw->ic.prev_limit[group] = hw->ic.limit[group];
				hw->ic.limit[group]		 = hw->ic.prio[cur];
				IcRecalc(hw);
				return cur;
			case 0x28:
				return hw->ic.prev_limit[group];
			case 0x2C:
				return hw->ic.limit[group];
		}
	}
	else if (group == 2)
	{
		switch (pa & 0xFF)
		{
			case 0x00:
				return hw->ic.noninverted;
			case 0x04:
				return hw->ic.sticky;
			case 0x08:
				return 0;
		}
	}
	else if (!(pa & 0x80))
	{
		return hw->ic.prio[pa >> 2 & 0x1F];
	}
	Unmodelled(hw, pa, 0, 32, 0);
	return 0;
}

static void IcWrite(HW* hw, uint32_t pa, uint32_t v)
{
	int group = pa >> 8 & 3;
	if (group < 2)
	{
		switch (pa & 0xFF)
		{
			case 0x04:
				hw->ic.sticky_status &= ~v;
				IcUpdate(hw);
				return;
			case 0x08:
				hw->ic.mask[group] |= v;
				IcRecalc(hw);
				return;
			case 0x0C:
				hw->ic.mask[group] &= ~v;
				IcRecalc(hw);
				return;
			case 0x2C:
				hw->ic.limit[group] = v & 0x0F;
				IcRecalc(hw);
				return;
		}
	}
	else if (group == 2)
	{
		switch (pa & 0xFF)
		{
			case 0x00:
				hw->ic.noninverted = v;
				IcUpdate(hw);
				return;
			case 0x04:
				hw->ic.sticky = v;
				IcUpdate(hw);
				return;
			case 0x08:
				return;
		}
	}
	else if (!(pa & 0x80))
	{
		hw->ic.prio[pa >> 2 & 0x1F] = v & 7;
		IcRecalc(hw);
		return;
	}
	Unmodelled(hw, pa, 1, 32, v);
}

/* ---------------------------------------------------------------- timers */

static void TimerIntCheck(HW* hw, int i)
{
	IntSet(hw, timer_line[i], (hw->tp[i].int_status & hw->tp[i].int_mask) != 0);
}

static void TimerAdvance(HW* hw, int i, int ticks)
{
	for (int k = 0; k < 2; k++)
	{
		struct TimerPair* t = &hw->tp[i].t[k];
		if (t->control & 0x10)
			continue;
		int nt;
		for (nt = t->ticks + ticks; nt > t->divider; nt -= t->divider + 1)
		{
			int c	 = t->control & 7;
			t->ticks = 0;
			if (c == 0 && t->value == 0)
				;
			else if (c != 0 && c != 7 && t->value == hw->tp[i].compl [c - 1])
				t->value = t->start;
			else
				t->value += (t->control & 8) ? 1 : -1;
			/* Completion interrupt c belongs to the second timer when that
			 * timer reloads from compl[c], else to the first. (Game kernels
			 * Run a 1 ms Tick on timer 0 via compl[0] and count wraps of the
			 * free-running timer 1, reloading at compl[1], on bit 1 - with
			 * both compl values 0, so the owner matters.) */
			int own1 = (hw->tp[i].t[1].control & 7) - 1;
			for (c = 0; c < 6; c++)
				if ((k == 1) == (c == own1) && t->value == hw->tp[i].compl [c])
				{
					hw->tp[i].int_status |= 1 << c;
					TimerIntCheck(hw, i);
				}
		}
		t->ticks = nt;
	}
}

static int TimerIndex(uint32_t pa)
{
	switch (pa >> 16)
	{
		case 0x9001:
			return 0;
		case 0x900C:
			return 1;
		default:
			return 2; /* no third Pair: 0x900D0000 is GPIO on the V.Flash */
	}
}

static uint32_t TimerRead(HW* hw, uint32_t pa)
{
	int i = TimerIndex(pa);
	switch (pa & 0x3F)
	{
		case 0x00:
			return hw->tp[i].t[0].value;
		case 0x04:
			return hw->tp[i].t[0].divider;
		case 0x08:
			return hw->tp[i].t[0].control;
		case 0x0C:
			return hw->tp[i].t[1].value;
		case 0x10:
			return hw->tp[i].t[1].divider;
		case 0x14:
			return hw->tp[i].t[1].control;
		case 0x18:
		case 0x1C:
		case 0x20:
		case 0x24:
		case 0x28:
		case 0x2C:
			return hw->tp[i].compl [((pa & 0x3F) - 0x18) >> 2];
	}
	Unmodelled(hw, pa, 0, 32, 0);
	return 0;
}

static void TimerWrite(HW* hw, uint32_t pa, uint32_t v)
{
	int i = TimerIndex(pa);
	switch (pa & 0x3F)
	{
		case 0x00:
			hw->tp[i].t[0].start = hw->tp[i].t[0].value = v;
			return;
		case 0x04:
			hw->tp[i].t[0].divider = v;
			return;
		case 0x08:
			hw->tp[i].t[0].control = v & 0x1F;
			return;
		case 0x0C:
			hw->tp[i].t[1].start = hw->tp[i].t[1].value = v;
			return;
		case 0x10:
			hw->tp[i].t[1].divider = v;
			return;
		case 0x14:
			hw->tp[i].t[1].control = v & 0x1F;
			return;
		case 0x18:
		case 0x1C:
		case 0x20:
		case 0x24:
		case 0x28:
		case 0x2C:
			hw->tp[i].compl [((pa & 0x3F) - 0x18) >> 2] = v;
			return;
		case 0x30:
			return;
	}
	Unmodelled(hw, pa, 1, 32, v);
}

/* ---------------------------------------------------------------- keys */

/* 0x900A0018 is the key state the kernel's input driver (0x1009711C) samples,
 * active high; its menus react to bits 0, 1, 8, 16 and 24; bit 25 is power. Which physical
 * button owns which bit is not known yet, so the mapping below is provisional
 * and VFLASH_KEYS=<hex>@<from>-<to> forces raw bits over a frame range. */
static uint32_t Hw_Keys(HW* hw)
{
	uint32_t k = 0, in = hw->input;
	if (in & VFLASH_BTN_UP)
		k |= 1u << 0;
	if (in & VFLASH_BTN_DOWN)
		k |= 1u << 1;
	if (in & VFLASH_BTN_ENTER)
		k |= 1u << 8;
	if (in & VFLASH_BTN_RED)
		k |= 1u << 16;
	if (in & VFLASH_BTN_YELLOW)
		k |= 1u << 24;
	/* bit 25 is the power button: pressing it switches the machine off */
	const char* f = ENVC("VFLASH_KEYS");
	if (f)
	{
		unsigned long bits = 0, a = 0, b = 0;
		if (sscanf(f, "%lx@%lu-%lu", &bits, &a, &b) == 3 && hw->frame >= a && hw->frame < b)
			k |= (uint32_t)bits;
	}
	return k;
}

/* ---------------------------------------------------------------- reset */

/* Device state a reset puts back. SDRAM, SRAM, the RTC scratch registers and
 * the PMU clock setting survive. */
static void DevicesReset(HW* hw)
{
	memset(hw->tp, 0, sizeof hw->tp);
	for (int i = 0; i < 3; i++)
		hw->tp[i].t[0].control = hw->tp[i].t[1].control = 0x10;
	memset(&hw->ic, 0, sizeof hw->ic);
	hw->ic.noninverted = 0xFFFFFFFFu;
	hw->ic.limit[0] = hw->ic.limit[1] = 8;
	IcUpdate(hw);
	memset(hw->uart, 0, sizeof hw->uart);
	memset(hw->gpio, 0, sizeof hw->gpio);
	hw->sf_status = 0x0C; /* protected at power-up, as the SST25VF512 is */
	hw->sf_aai	  = 0;
	/* B0 holds the wake sources the kernel checks at power-on (0x100113FC):
	 * bit 0 the power key, which boots to the system menu, bit 2 the disc
	 * wake, which mounts the disc and starts its BOOT.BIN (task 9,
	 * 0x100115F0). Both are momentary: the ROM only jumps into a loaded
	 * BOOT.BIN once bit 2 has dropped (0x100126B8). With a disc in, the
	 * emulator wakes by the disc for the first 120 frames. */
	hw->gpio[1].in[0] = 0x01; /* see GpioRead for the disc wake */
	/* VFLASH_GPIOA / VFLASH_GPIOB=<hex>: raw input pins, port 0 in the low byte. */
	for (int b = 0; b < 2; b++)
	{
		const char* e = getenv(b ? "VFLASH_GPIOB" : "VFLASH_GPIOA");
		if (!e)
			continue;
		uint32_t v = (uint32_t)strtoul(e, NULL, 16);
		for (int p = 0; p < 4; p++)
			hw->gpio[b].in[p] = (uint8_t)(v >> (8 * p));
	}
	Cdsp_Reset(&hw->dsp, hw->cd);
	ZevioDsp_Reset(&hw->zsp);
	Midi_Reset(&hw->midi);
	Midi_SetMemory(&hw->midi, hw, Midi_Sample);
	if (ENVC("VFLASH_MIDITRACE"))
		Midi_SetTrace(&hw->midi, hw, Midi_Trace);
	hw->audio_acc = 0;
}

static time_t RtcNow(HW* hw);

static void Hw_SoftReset(HW* hw)
{
	/* The clock keeps counting through a reset, as the real one does: a counter
	 * that dropped to zero would leave the frame loop, which waits for it to
	 * reach its target, running for as long as the old count took. */
	uint64_t cycles = hw->cpu->cycles;

	DevicesReset(hw);
	hw->boot_status = 2;
	Arm9_Reset(hw->cpu);
	hw->cpu->cycles = cycles;
}

/* ---------------------------------------------------------------- misc, PMU, RTC */

/* 0x900A0010-0x3C. The µMORE Tick ISR reads the Tick Pair's (0x900C0000)
 * interrupt mask at +0x38 and status at +0x30, and acknowledges by writing
 * the handled bits back to +0x30 - not Firebird's Nspire layout (+0x18/+0x1C).
 * The rest are held as plain registers and logged until something says what
 * they are. */
static uint32_t* MiscReg(HW* hw, uint32_t pa)
{
	return &hw->misc_hi[((pa & 0xFFF) - 0x10) >> 2];
}

static uint32_t MiscRead(HW* hw, uint32_t pa)
{
	uint32_t r = pa & 0xFFF;
	if ((r >= 0x20 && r <= 0x28) || (r >= 0x100 && r <= 0x118))
		return ZevioDsp_ControlRead(&hw->zsp, r);
	switch (r)
	{
		case 0x00:
			return 0x01000010;
		case 0x04:
			return 0;
		case 0x0C:
			return hw->boot_status;
		case 0x2C:
			return hw->tp[0].int_status;
		case 0x34:
			return hw->tp[0].int_mask;
		case 0x18:
			return Hw_Keys(hw);
		case 0x30:
			return hw->tp[1].int_status;
		case 0x38:
			return hw->tp[1].int_mask;
	}
	if (r >= 0x10 && r < 0x40)
	{
		static int n;
		uint32_t v = *MiscReg(hw, pa);
		if (n++ < 40)
			TRACE(TRACE_HW, "[HW] misc read  %08X -> %08X PC=%08X\n", pa, v, hw->cpu->r[15]);
		return v;
	}
	Unmodelled(hw, pa, 0, 32, 0);
	return 0;
}

static void MiscWrite(HW* hw, uint32_t pa, uint32_t v)
{
	uint32_t r = pa & 0xFFF;
	if ((r >= 0x20 && r <= 0x28) || (r >= 0x100 && r <= 0x118))
	{
		ZevioDsp_ControlWrite(&hw->zsp, r, v);
		IntSet(hw, 17, (hw->zsp.control[0x118 / 4] & 1) && (hw->zsp.control[0x104 / 4] & 1));
		IntSet(hw, 18, (hw->zsp.control[0x118 / 4] & 2) && (hw->zsp.control[0x110 / 4] & 1));
		return;
	}
	switch (r)
	{
		case 0x04:
			return;
		case 0x08:
			/* Software reset. The ROM's first check is bit 1 of 0x900A000C, which
			 * sends it down the warm-boot path instead of recalibrating SDRAM. */
			TRACE(TRACE_HW, "[HW] soft reset via 0x900A0008 (RTC[0x88]=%08X)\n", hw->rtc_regs[0x88 >> 2]);
			Hw_SoftReset(hw);
			return;
		case 0x0C:
			hw->boot_status = v;
			return;
		/* +0x2C is the fast Pair's status (the ISR acknowledges it by writing
		 * back what it read); +0x34 as its mask is inferred from the kernel
		 * clearing it beside +0x38 at init. */
		case 0x2C:
			hw->tp[0].int_status &= ~v;
			TimerIntCheck(hw, 0);
			return;
		case 0x34:
			hw->tp[0].int_mask = v & 0x3F;
			TimerIntCheck(hw, 0);
			return;
		case 0x30:
			hw->tp[1].int_status &= ~v;
			TimerIntCheck(hw, 1);
			hw->acks++;
			return;
		case 0x38:
			hw->tp[1].int_mask = v & 0x3F;
			TimerIntCheck(hw, 1);
			return;
		case 0xF04:
			return; /* boot progress code */
	}
	if (r >= 0x10 && r < 0x40)
	{
		static int n;
		*MiscReg(hw, pa) = v;
		if (n++ < 40)
			TRACE(TRACE_HW, "[HW] misc write %08X = %08X PC=%08X\n", pa, v, hw->cpu->r[15]);
		return;
	}
	Unmodelled(hw, pa, 1, 32, v);
}

/* The V.Flash clock tree, as the kernel computes it from 0x900B0000 (its
 * clock query at 0x1009770C): base = 300 MHz - 6 MHz * bits[16:12], CPU =
 * base / {2,4,8,16,32,32,32,32}[bits 2:0], APB = CPU / (bits[10:8] + 1), and
 * the timer pairs count at APB / 2. The kernel derives its 1 kHz Tick from
 * that last one, so it has to be what the timers really Run at. */
static void PmuSetClocks(HW* hw)
{
	static const uint32_t tbl[8] = {2, 4, 8, 16, 32, 32, 32, 32};
	uint32_t c					 = hw->pmu.clocks;
	uint32_t base				 = 300000000u - 6000000u * (c >> 12 & 0x1F);
	hw->cpu_hz					 = base / tbl[c & 7];
	hw->timer_hz				 = hw->cpu_hz / ((c >> 8 & 7) + 1) / 2;
}

static uint32_t PmuRead(HW* hw, uint32_t pa)
{
	switch (pa & 0x3F)
	{
		case 0x00:
			return hw->pmu.clocks_load;
		case 0x04:
			return hw->pmu.wake_mask;
		case 0x08:
			return 0x2000;
		case 0x0C:
			return 0;
		case 0x14:
			return hw->pmu.done;
		case 0x18:
			return hw->pmu.disable;
		case 0x20:
			return hw->pmu.disable2;
		case 0x24:
			return hw->pmu.clocks;
		case 0x28:
			return 0x114;
	}
	Unmodelled(hw, pa, 0, 32, 0);
	return 0;
}

static void PmuWrite(HW* hw, uint32_t pa, uint32_t v)
{
	switch (pa & 0x3F)
	{
		case 0x00:
			hw->pmu.clocks_load = v;
			return;
		case 0x04:
			/* The V.Flash ROM applies a clock change by writing 1 here and then
			 * polls +0x14 bit 0 for completion (the Nspire uses +0x0C bit 2). */
			hw->pmu.wake_mask = v & 0x1FFFFFF;
			if (v & 1)
			{
				hw->pmu.clocks = hw->pmu.clocks_load;
				PmuSetClocks(hw);
				hw->pmu.done |= 1;
				TRACE(TRACE_HW, "[HW] PMU clocks %08X -> CPU %u Hz\n", hw->pmu.clocks, hw->cpu_hz);
			}
			return;
		case 0x08:
			return;
		case 0x0C:
			if (v & 4)
			{
				hw->pmu.clocks = hw->pmu.clocks_load;
				PmuSetClocks(hw);
				TRACE(TRACE_HW, "[HW] PMU clocks %08X -> CPU %u Hz\n", hw->pmu.clocks, hw->cpu_hz);
				IntSet(hw, INT_POWER, 1);
			}
			return;
		case 0x10:
			return;
		case 0x14:
			hw->pmu.done &= ~v;
			IntSet(hw, INT_POWER, 0);
			return;
		case 0x18:
			hw->pmu.disable = v;
			return;
		case 0x20:
			hw->pmu.disable2 = v;
			return;
	}
	Unmodelled(hw, pa, 1, 32, v);
}

/* The RTC counts emulated seconds from the power-on time, not host time: games
 * time things by it (SpongeBob's loading screen), so a host-clock RTC made runs
 * depend on how fast the host emulates (a faster rasteriser hung SpongeBob at
 * frame ~6760 in the 2026-09-27 speed test). */
static uint64_t Hw_Us(HW* hw);
static time_t RtcNow(HW* hw)
{
	return hw->rtc_boot + (time_t)(Hw_Us(hw) / 1000000);
}

static uint32_t RtcRead(HW* hw, uint32_t pa)
{
	switch (pa & 0xFFFF)
	{
		case 0x00:
			return (uint32_t)(RtcNow(hw) - hw->rtc_offset);
		case 0x14:
			return 0;
	}
	/* The upper registers are scratch the ROM and kernel leave for the next
	 * boot (SDRAM calibration at 0xF0-0xFC, the 0xC01DB007 cold-boot magic
	 * at 0x88); they keep their contents across a soft reset. */
	if ((pa & 0xFFFF) >= 0x80 && (pa & 0xFFFF) < 0x100)
		return hw->rtc_regs[(pa & 0xFF) >> 2];
	Unmodelled(hw, pa, 0, 32, 0);
	return 0;
}

static void RtcWrite(HW* hw, uint32_t pa, uint32_t v)
{
	switch (pa & 0xFFFF)
	{
		case 0x08:
			hw->rtc_offset = RtcNow(hw) - v;
			return;
		case 0x04:
		case 0x0C:
		case 0x10:
		case 0x1C:
			return;
	}
	if ((pa & 0xFFFF) >= 0x80 && (pa & 0xFFFF) < 0x100)
	{
		hw->rtc_regs[(pa & 0xFF) >> 2] = v;
		return;
	}
	Unmodelled(hw, pa, 1, 32, v);
}

/* ---------------------------------------------------------------- UARTs */

#define INT_SERIAL 1 /* UART0; UART1 is line 2 */

/* The controllers sit on the UARTs (one per port) and talk in packets:
 *   FF, type (01), n, then n payload bytes and a 16-bit checksum packed two
 *   bytes to three: g0 = 0x40 | b0[3:0], g1 = 0x40 | b0[7:4] | b1[1:0] << 4,
 *   g2 = 0x40 | b1[7:2]. The checksum is the sum of every byte after the FF
 *   (type, n, payload), low byte first. (Parser: 0x10A6D72C in Dingo
 *   Rallye's kernel.) The console keeps sending n = 2 [40 03]; a controller
 *   answers with n = 4 reports - 12-bit stick X and Y and a button bit:
 *   [Y & FF, Y >> 8 | (X & F) << 4, X >> 4, buttons]. */
static void UartRxPush(HW* hw, int u, uint8_t b)
{
	struct Uart* s = &hw->uart[u];
	if (s->rx_n < (int)sizeof s->rx)
		s->rx[(s->rx_h + s->rx_n++) % sizeof s->rx] = b;
}

static void PadSend(HW* hw, int u, const uint8_t* p, int n)
{
	uint8_t pk[64];
	int k		 = 0;
	unsigned sum = 1 + (unsigned)n;
	uint8_t body[34];
	for (int i = 0; i < n; i++)
	{
		body[i] = p[i];
		sum += p[i];
	}
	body[n]		= (uint8_t)sum;
	body[n + 1] = (uint8_t)(sum >> 8);
	int m		= n + 2;
	pk[k++]		= 0xFF;
	pk[k++]		= 0x01;
	pk[k++]		= (uint8_t)n;
	for (int i = 0; i < m; i += 2)
	{
		uint8_t b0 = body[i], b1 = i + 1 < m ? body[i + 1] : 0;
		pk[k++] = 0x40 | (b0 & 15);
		pk[k++] = 0x40 | (b0 >> 4) | (b1 & 3) << 4;
		pk[k++] = 0x40 | (b1 >> 2);
	}
	for (int i = 0; i < k; i++)
		UartRxPush(hw, u, pk[i]);
}

/* The buttons the controller sees: the frontend's, plus VFLASH_INPUT=
 * <hex VFLASH_BTN mask>@<from>-<to>[;...] for scripted headless runs. */
static uint32_t PadButtons(HW* hw)
{
	uint32_t in	  = hw->input;
	const char* e = ENVC("VFLASH_INPUT");
	while (e && *e)
	{
		unsigned long m = 0, a = 0, b = 0;
		if (sscanf(e, "%lx@%lu-%lu", &m, &a, &b) == 3 && hw->frame >= a && hw->frame < b)
			in |= (uint32_t)m;
		e = strchr(e, ';');
		if (e)
			e++;
	}
	return in;
}

/* A stick report: the stick is digital here (full deflection per
 * direction), Enter is the report's button bit. The stick's Y axis sense is
 * a guess (up = high). */
static void PadReport(HW* hw, int u)
{
	uint32_t in = PadButtons(hw), x = 0x800, y = 0x800;
	if (in & VFLASH_BTN_LEFT)
		x = 0x100;
	if (in & VFLASH_BTN_RIGHT)
		x = 0xF00;
	if (in & VFLASH_BTN_UP)
		y = 0xF00;
	if (in & VFLASH_BTN_DOWN)
		y = 0x100;
	uint8_t btn	 = (in & VFLASH_BTN_ENTER) ? 1 : 0;
	uint8_t p[4] = {(uint8_t)y, (uint8_t)((y >> 8 & 15) | (x & 15) << 4), (uint8_t)(x >> 4), btn};
	PadSend(hw, u, p, 4);
}

/* The joystick controller's n = 6 report (decoded at 0x10A6B694 for port 0,
 * 0x10A6BF2C for port 1): 8-bit stick field 1 (x here: vertical) in byte 0
 * bits 7-4 / byte 1 bits 3-0, field 2 (y: horizontal) in byte 1 bits 7-5 /
 * byte 2 bits 4-0, and 16 button bits: byte 2 bits 7-6, byte 3, byte 4
 * bits 5-0. VFLASH_PADBITS=<hex>@<from>-<to> forces raw button bits. */
static void PadReport6(HW* hw, int u)
{
	/* The axes are signed, centred on 0 (the game kernel doubles the
	 * magnitude and compares it with a threshold, 0x10B49194): the first
	 * field (struct +6) is vertical, up positive, the second (+5)
	 * horizontal. Down = -127 steps Dingo Rallye's menu down; the
	 * horizontal sign is a guess. */
	uint32_t in = PadButtons(hw), x = 0, y = 0, b = 0;
	if (in & VFLASH_BTN_UP)
		x = 0x7F;
	if (in & VFLASH_BTN_DOWN)
		x = 0x81;
	if (in & VFLASH_BTN_RIGHT)
		y = 0x7F;
	if (in & VFLASH_BTN_LEFT)
		y = 0x81;
	if (in & VFLASH_BTN_ENTER)
		b |= 1u << 2; /* OK (starts the game from the title) */
	/* Colour buttons also appear here: Multisports' event briefing takes green
	 * (bit 12, "Start") and yellow (bit 11, "Anleitung") from this report, not from
	 * the n = 2 events - found by trying each bit (2026-09-27). Red 10 / blue 13
	 * follow the buttons' order on the pad and are unconfirmed. */
	if (in & VFLASH_BTN_RED)
		b |= 1u << 10;
	if (in & VFLASH_BTN_YELLOW)
		b |= 1u << 11;
	if (in & VFLASH_BTN_GREEN)
		b |= 1u << 12;
	if (in & VFLASH_BTN_BLUE)
		b |= 1u << 13;
	const char* e	= ENVC("VFLASH_PADBITS");
	unsigned long m = 0, a = 0, z = 0;
	if (e && sscanf(e, "%lx@%lu-%lu", &m, &a, &z) == 3 && hw->frame >= a && hw->frame < z)
		b |= (uint32_t)m;
	unsigned long Sx, sy; /* VFLASH_STICK=<hex x>,<hex y>@<from>-<to>: raw stick values */
	e = ENVC("VFLASH_STICK");
	if (e && sscanf(e, "%lx,%lx@%lu-%lu", &Sx, &sy, &a, &z) == 4 && hw->frame >= a && hw->frame < z)
	{
		x = (uint32_t)Sx;
		y = (uint32_t)sy;
	}
	uint8_t p[6] = {(uint8_t)((x & 15) << 4),
					(uint8_t)((x >> 4 & 15) | (y & 7) << 5),
					(uint8_t)((y >> 3 & 31) | (b & 3) << 6),
					(uint8_t)(b >> 2),
					(uint8_t)(b >> 10 & 63),
					0};
	PadSend(hw, u, p, 6);
}

/* A packet from the console has arrived: answer with a stick report. */
static void PadReply(HW* hw, int u)
{
	PadReport(hw, u);
}

/* Once a frame: the controller on port 0 sends the four colour buttons as
 * n = 2 events when pressed (codes 1-4 set the game's last-button byte,
 * 0x10A6DD18), and a stick report every other frame. Only once the kernel
 * has opened the port (receive interrupt enabled). */
static void UartIntCheck(HW* hw, int u);
static void PadFrame(HW* hw)
{
	int u = 0;
	if (!(hw->uart[u].ier & 1))
		return;
	uint32_t in = PadButtons(hw), down = in & ~hw->pad_prev;
	hw->pad_prev				 = in;
	static const uint32_t col[4] = {VFLASH_BTN_RED, VFLASH_BTN_YELLOW, VFLASH_BTN_GREEN, VFLASH_BTN_BLUE};
	for (int i = 0; i < 4; i++)
		if (down & col[i])
		{
			uint8_t ev[2] = {(uint8_t)(i + 1), 0};
			PadSend(hw, u, ev, 2);
		}
	if (!(hw->frame & 1) || (down & 0x10F))
		PadReport(hw, u);
	if (hw->frame & 1)
		PadReport6(hw, u);
	UartIntCheck(hw, u);
}

static void UartIntCheck(HW* hw, int u)
{
	struct Uart* s = &hw->uart[u];
	int on		   = ((s->ier & 1) && s->rx_n) || (s->pending & s->ier & 2);
	IntSet(hw, u ? 2 : INT_SERIAL, on);
}

static void UartOut(HW* hw, int u, uint8_t ch)
{
	struct Uart* s = &hw->uart[u];
	{
		static int n[2];
		if (n[u]++ < 96)
			TRACE(TRACE_HW, "[UART%d] tx %02X PC=%08X\n", u, ch, hw->cpu->r[15]);
	}
	/* controller packets */
	if (ch == 0xFF)
		s->pk_len = 0;
	if (s->pk_len < (int)sizeof s->pk)
		s->pk[s->pk_len++] = ch;
	if (s->pk_len >= 3 && s->pk[0] == 0xFF && s->pk_len == (s->pk[2] + 1) / 2 * 3 + 6)
	{
		s->pk_len = 0;
		if (!ENVC("VFLASH_NOPAD"))
			PadReply(hw, u);
	}
	if (ch == '\n' || s->len == (int)sizeof(s->line) - 1)
	{
		s->line[s->len] = 0;
		TRACE(TRACE_HW, "[UART%d] %s\n", u, s->line);
		s->len = 0;
	}
	else if (ch != '\r')
	{
		s->line[s->len++] = (ch >= 0x20 && ch < 0x7F) ? (char)ch : '.';
	}
}

static uint32_t UartRead(HW* hw, uint32_t pa)
{
	int u		   = (pa >> 16) == 0x9003;
	struct Uart* s = &hw->uart[u];
	switch (pa & 0x3F)
	{
		case 0x00:
		{
			if (s->lcr & 0x80)
				return s->dll;
			if (!s->rx_n)
				return 0;
			uint8_t b = s->rx[s->rx_h];
			s->rx_h	  = (s->rx_h + 1) % sizeof s->rx;
			s->rx_n--;
			UartIntCheck(hw, u);
			return b;
		}
		case 0x04:
			return (s->lcr & 0x80) ? s->dlm : s->ier;
		case 0x08: /* IIR, FIFOs enabled: C4 data, C2 transmitter empty, C1 none */
			if ((s->ier & 1) && s->rx_n)
				return 0xC4;
			if (s->pending & s->ier & 2)
			{
				s->pending &= ~2;
				UartIntCheck(hw, u);
				return 0xC2;
			}
			return 0xC1;
		case 0x0C:
			return s->lcr;
		case 0x10:
			return 0;
		case 0x14:
			return 0x60 | (s->rx_n ? 1 : 0);
		case 0x18:
			return 0;
	}
	Unmodelled(hw, pa, 0, 32, 0);
	return 0;
}
static void UartWrite(HW* hw, uint32_t pa, uint32_t v)
{
	int u		   = (pa >> 16) == 0x9003;
	struct Uart* s = &hw->uart[u];
	switch (pa & 0x3F)
	{
		case 0x00:
			if (s->lcr & 0x80)
			{
				s->dll = v;
				return;
			}
			UartOut(hw, u, (uint8_t)v);
			s->pending |= 2;
			UartIntCheck(hw, u);
			return;
		case 0x04:
			if (s->lcr & 0x80)
				s->dlm = v;
			else
			{
				s->ier = v & 0x0F;
				UartIntCheck(hw, u);
			}
			return;
		case 0x0C:
			s->lcr = v;
			return;
		case 0x08:
		case 0x10:
		case 0x20:
			return;
	}
	Unmodelled(hw, pa, 1, 32, v);
}

/* ---------------------------------------------------------------- GPIO */

static uint32_t GpioRead(HW* hw, uint32_t pa)
{
	int b = (pa >> 16) == 0x900D, port = pa >> 6 & 3, r = pa & 0x3F;
	struct Gpio* g = &hw->gpio[b];
	switch (r)
	{
		case 0x10:
			return g->dir[port];
		case 0x14:
			return g->out[port];
		case 0x18:
		{
			static int n;
			/* A pin set as an output (+0x10 bit set) reads back its latch; the
			 * others read the input. The kernel writes B0 bit 2 while it is an
			 * input, and must still see it drop before starting a BOOT.BIN. */
			uint32_t v = (g->in[port] & ~g->dir[port]) | (g->out[port] & g->dir[port]);
			if (ENVC("VFLASH_GPIOOR"))
				v = g->in[port] | g->out[port];
			if (b && port == 0 && ENVC("VFLASH_B0SET") && hw->frame >= strtoull(ENVC("VFLASH_B0SET"), NULL, 0))
				v |= 1;
			else if (b && port == 0 && hw->cd && hw->cd->is_open && !ENVC("VFLASH_GPIOB"))
				v &= ~1u;
			if (b && port == 0 && hw->cd && hw->cd->is_open && hw->frame < 120 && !ENVC("VFLASH_GPIOB"))
				v = (v & ~1u) | 4;
			if (b && port == 0 && ENVC("VFLASH_PWRHOLD") && hw->frame >= strtoull(ENVC("VFLASH_PWRHOLD"), NULL, 0))
				v &= ~5u; /* VFLASH_PWRHOLD=<frame>: wake inputs (B0 bits 0, 2) released */
			/* A1 bit 6 (pin 14) is the disc lid switch, high while the lid is
			 * open; the kernel debounces it (0x10053828). VFLASH_LID=<from>-<to>
			 * holds the lid open over a frame range. */
			if (!b && port == 1)
			{
				const char* l	 = ENVC("VFLASH_LID");
				unsigned long a0 = 0, a1 = 0;
				if (l && sscanf(l, "%lu-%lu", &a0, &a1) == 2 && hw->frame >= a0 && hw->frame < a1)
					v |= 0x40;
			}
			static int n2;
			if (n++ < 60 || (b && port == 0 && n < 400) || (hw->frame >= 2300 && n2++ < 80))
				TRACE(TRACE_HW, "[GPIO] read %c%d in -> %02X (in %02X out %02X dir %02X) PC=%08X\n", 'A' + b, port, v,
					  g->in[port], g->out[port], g->dir[port], hw->cpu->r[15]);
			return v;
		}
	}
	if (!(pa & 0xF00))
		return g->regs[port][r >> 2];
	Unmodelled(hw, pa, 0, 32, 0);
	return 0;
}

static void GpioWrite(HW* hw, uint32_t pa, uint32_t v)
{
	int b = (pa >> 16) == 0x900D, port = pa >> 6 & 3, r = pa & 0x3F;
	struct Gpio* g = &hw->gpio[b];
	switch (r)
	{
		case 0x10:
			g->dir[port] = v;
			return;
		case 0x14:
			g->out[port] = v;
			return;
	}
	if (!(pa & 0xF00))
	{
		g->regs[port][r >> 2] = v;
		return;
	}
	Unmodelled(hw, pa, 1, 32, v);
}

/* ---------------------------------------------------------------- serial shifter */

/* 0xC4000000: serial Bus to the CD servo/decoder chip. A Transfer shifts
 * +0x00 bits of +0x08/+0x0C out; bit 0 of +0x14 starts it and bit 0 of +0x64
 * reports it done (write 1 to clear). A read also sets bit 1 of +0x14, asks
 * for +0x04 bits back, waits for bit 1 of +0x64 and takes them from +0x10.
 * The chip itself is modelled in cdsp.c. */
static uint64_t Hw_Us(HW* hw)
{
	return hw->cpu->cycles * 1000000ull / hw->cpu_hz;
}

static uint32_t SerRead(HW* hw, uint32_t pa)
{
	uint32_t r = pa & 0xFF;
	if (r == 0x18) /* bit 1: the DSP's SENS output */
		return Cdsp_Sens(&hw->dsp, Hw_Us(hw)) ? 2 : 0;
	if (r < 0x100)
		return hw->ser[r >> 2];
	Unmodelled(hw, pa, 0, 32, 0);
	return 0;
}

static void CdIntCheck(HW* hw);
#define CD_FOUND 0x04 /* decoder interrupt bits, see "CD decoder" */
#define CD_END 0x10
static uint64_t CdTimerUnitUs(HW* hw);
static void CdRelease(HW* hw, uint32_t v);
static void CdKick(HW* hw);

static void SerWrite(HW* hw, uint32_t pa, uint32_t v)
{
	uint32_t r = pa & 0xFF;
	switch (r)
	{
		case 0x64:
			hw->ser[0x64 >> 2] &= ~v;
			CdIntCheck(hw);
			return;
		case 0x68:
			hw->ser[0x68 >> 2] = v;
			CdIntCheck(hw);
			return;
		case 0x74:
			CdRelease(hw, v);
			return;
		case 0x40:
			if ((v & 4) && !(hw->ser[0x40 >> 2] & 4))
			{
				hw->cd_xfer = 0;
				CdKick(hw);
			}
			if (!(v & 4) && (hw->ser[0x40 >> 2] & 4))
			{ /* stopped by the CPU */
				hw->cd_xfer = 0;
				hw->ser[0x64 >> 2] |= CD_END;
				hw->ser[0x40 >> 2] = v;
				CdIntCheck(hw);
			}
			if ((v & 4) && !(hw->ser[0x40 >> 2] & 4) && cdsp_log)
				TRACE(TRACE_HW, "[CD] %llu ms search armed: target %08X len %08X slots %02X, pickup at lba %d\n",
					  (unsigned long long)(Hw_Us(hw) / 1000), hw->ser[0x1C >> 2], hw->ser[0x20 >> 2],
					  hw->ser[0x70 >> 2], Cdsp_Lba(&hw->dsp));
			break;
		case 0x1C:
			hw->cd_xfer = 0;
			break;
		case 0x60:
		{
			uint32_t old	   = hw->ser[0x60 >> 2];
			hw->ser[0x60 >> 2] = v;
			if (v != old && cdsp_log)
			{
				static int n;
				if (n++ < 20000)
					TRACE(TRACE_HW, "[CD] %llu ms timers +60 = %08X\n", (unsigned long long)(Hw_Us(hw) / 1000), v);
			}
			if (!(v >> 24))
				hw->cd_tmo_us = 0;
			else if (v >> 24 != old >> 24)
				hw->cd_tmo_us = Hw_Us(hw) + (v >> 24) * CdTimerUnitUs(hw);
			if ((v >> 20 & 15) != (old >> 20 & 15))
				hw->cd_tick_us = 0;
			return;
		}
		case 0x14:
			if (v & 1)
			{
				int rd		   = (v & 2) != 0;
				uint32_t rbits = hw->ser[1];
				uint64_t data  = (uint64_t)hw->ser[3] << 32 | hw->ser[2];
				Cdsp_Command(&hw->dsp, Hw_Us(hw), hw->ser[0], data);
				uint32_t reply = rd ? Cdsp_Readback(&hw->dsp, Hw_Us(hw), hw->ser[0], data, rbits) : 0;
				static int rdlog;
				if (cdsp_log && (rd ? rdlog++ < 30000 : hw->ser_log++ < 400000))
					TRACE(TRACE_HW, "[SER] %s %2u bits %08X%08X%s ctl=%08X -> %08X PC=%08X\n", rd ? "RD" : "WR",
						  hw->ser[0], hw->ser[3], hw->ser[2], rd ? "" : "", v, reply, hw->cpu->r[15]);
				/* VFLASH_CDSTACK: with each auto-sequence command, the words on the
				 * stack that point into kernel code - a rough call chain. */
				if (ENVC("VFLASH_CDSTACK") && hw->ser[0] >= 8 && (data >> (hw->ser[0] - 4) & 15) == 4)
				{
					uint32_t sp = hw->cpu->r[13];
					TRACE(TRACE_HW, "[CDSTACK] %llu ms cmd %llX:", (unsigned long long)(Hw_Us(hw) / 1000),
						  (unsigned long long)data);
					for (int i = 0, n = 0; i < 128 && n < 10; i++)
					{
						uint32_t w = Hw_Read32(hw, sp + 4 * i);
						if (w >= 0x10010000 && w < 0x100A0000 && !(w & 3))
						{
							TRACE(TRACE_HW, " %08X", w);
							n++;
						}
					}
					TRACE(TRACE_HW, "\n");
				}
				if (rd)
				{
					hw->ser[0x10 >> 2] = reply;
					hw->ser[0x64 >> 2] |= 3;
				}
				else
				{
					hw->ser[0x64 >> 2] |= 1;
				}
				v &= ~3u; /* go and read bits clear themselves */
			}
			hw->ser[r >> 2] = v;
			return;
	}
	if (r >= 0x1C && cdsp_log && hw->ser[r >> 2] != v)
	{
		static int n;
		if (n++ < 200000)
			TRACE(TRACE_HW, "[CDREG] +%02X = %08X (was %08X) PC=%08X LR=%08X\n", r, v, hw->ser[r >> 2], hw->cpu->r[15],
				  hw->cpu->r[14]);
	}
	hw->ser[r >> 2] = v;
}

/* ---------------------------------------------------------------- CD decoder */

/* The decoder half of the 0xC4000000 block, as the ROM kernel's HAL
 * (0x10061768-0x10063240) drives it. Interrupt line 14; +0x64 status (write
 * 1 to clear; bits 0-1 are the serial Bus's done flags) and +0x68 enable:
 *   bit 5   subcode Q frame latched in +0x54 (bit 16 valid, 15-8 control/ADR,
 *           7-0 track), +0x58 (index, M, S, F) and +0x5C (0, AM, AS, AF), BCD
 * +0x40 control: bit 0 subcode/header monitor on, bit 2 decoder running.
 * +0x4C: BCD M:S:F of the last sector header, bit 31 valid.
 * Everything else is still a register file. */
#define INT_CD 14
#define CD_SUBQ 0x20

static void CdIntCheck(HW* hw)
{
	uint32_t p = hw->ser[0x64 >> 2] & hw->ser[0x68 >> 2] & ~3u;
	if (cdsp_log && ENVC("VFLASH_CDINT"))
	{
		static uint32_t last;
		if (p != last)
			TRACE(TRACE_HW, "[CD] %llu us int pending %05X\n", (unsigned long long)Hw_Us(hw), p);
		last = p;
	}
	IntSet(hw, INT_CD, p != 0);
}

static uint32_t Bcd8(uint32_t v)
{
	return (v / 10) << 4 | (v % 10);
}

static uint8_t* CdRam(HW* hw, uint32_t pa, uint32_t len)
{
	return (pa - RAM_BASE < RAM_SIZE && pa - RAM_BASE + len <= RAM_SIZE) ? hw->ram + (pa - RAM_BASE) : NULL;
}

static void Put32(uint8_t* p, uint32_t v)
{
	memcpy(p, &v, 4);
}

/* Sector data path, as far as the HAL shows it:
 *   +0x1C  target header M:S:F (BCD); bit 24 = take whatever comes
 *   +0x20  Transfer length (bit 24 = unlimited); the header probe
 *          (0x10062BE0) sets 4 with +0x40 mode 01 and waits for bits 4+12
 *   +0x24  header-mode destination
 *   +0x28/+0x2C  data ring start / last word (mode 10/11 reads, 0x1006241C)
 *   +0x3C  descriptor ring: 4 slots of 1 KB. A slot holds status (word 0,
 *          1 = good), the sector data's address (word 1) and the header at
 *          +0x14 (the probe reads its mode byte at +0x17)
 *   +0x40  bits 3-4 data mode, bit5 split CDDA, bit2 Run: search for the target, then
 *          Transfer while every header follows on from the last
 *   +0x70  bits 1-0 oldest unread slot, bits 4-2 slots filled
 *   +0x74  bit 0 releases the oldest slot, bit 1 releases them all
 * Interrupts: bit 12 a slot is filled; bit 2 the target was found (read
 * state 0 -> 2, 0x10061768); bit 4 the Transfer ended - the length ran out
 * or the CPU cleared bit 2. Bit 4 sets read state 3 and posts event 8,
 * whose handler (0x100640B8) restarts a request that arrived while a read
 * was running and was parked (0x100637A0) behind a stop. */
#define CD_SLOT 0x1000

static void CdDeliver(HW* hw, int32_t lba)
{
	uint32_t* s	 = hw->ser;
	uint32_t ctl = s[0x40 >> 2], mode = ctl >> 3 & 3;
	int cdda	 = (ctl & 0x78) == 0x60;
	uint32_t a	 = (uint32_t)lba + 150;
	uint32_t Msf = Bcd8(a / 4500) << 16 | Bcd8(a / 75 % 60) << 8 | Bcd8(a % 75);
	/* Every sector must carry the header the target register expects - it
	 * advances with each one taken, so a Transfer only continues in order
	 * and resumes by itself when the pickup comes round again after a
	 * pause. Bit 4 only marks the first match after the search is armed. */
	if (!(s[0x1C >> 2] & 0x1000000) && (s[0x1C >> 2] & 0xFFFFFF) != Msf)
		return;
	if (!hw->cd_xfer)
	{
		hw->cd_xfer = 1;
		s[0x64 >> 2] |= CD_FOUND;
	}
	uint32_t s70 = s[0x70 >> 2], rd = s70 & 3, cnt = s70 >> 2 & 7;
	if (cnt >= 4)
	{ /* overrun */
		if (!(s[0x70 >> 2] & 0x20) && cdsp_log)
			TRACE(TRACE_HW, "[CD] slot overrun at lba %d\n", lba);
		s[0x70 >> 2] |= 0x20;
		return;
	}
	uint8_t* desc = CdRam(hw, s[0x3C >> 2] + ((rd + cnt) & 3) * 0x400, 0x400);
	if (!desc)
		return;
	uint8_t hdr[4] = {(uint8_t)(Msf >> 16), (uint8_t)(Msf >> 8), (uint8_t)Msf, 1};
	uint32_t ptr;
	if (cdda)
	{
		uint8_t raw[2352];
		if (!Cdrom_ReadRaw(hw->cd, (uint32_t)lba, raw))
			return;
		ptr		   = s[0x24 / 4];
		int result = CddaDma_Sector(s, raw, hw->ram, RAM_SIZE, RAM_BASE);
		if (!(result & CDDA_DMA_DONE))
			return;
		if (result & CDDA_DMA_MARK)
			s[0x64 / 4] |= 0x10000;
	}
	else if (mode == 1)
	{
		ptr		   = s[0x24 >> 2];
		uint8_t* p = CdRam(hw, ptr, 4);
		if (p)
			memcpy(p, hdr, 4);
	}
	else
	{
		uint32_t start = s[0x28 >> 2], end = s[0x2C >> 2] + 4;
		uint32_t dma = s[0x24 >> 2];
		if (dma < start || dma + 2048 > end)
			dma = start;
		ptr		   = dma;
		uint8_t* p = CdRam(hw, ptr, 2048);
		if (p && !Cdrom_ReadSector(hw->cd, (uint32_t)lba, p))
			memset(p, 0, 2048);
		dma += 2048;
		if (dma + 2048 > end)
			dma = start;
		s[0x24 >> 2] = dma;
		/* +0x80: interrupt bit 16 when the DMA write address passes it
		 * (0x10062750 arms it a few sectors into the ring) - including
		 * a mark at the ring's start, reached when the address wraps.
		 * +0x84 bit 0 also ends the Transfer at this boundary. Cars'
		 * streaming HAL (0x109F54B4) disables IRQ16 in this mode and uses
		 * the normal Transfer-end IRQ to pause before unread ring data.
		 * Its producer sets the guard one sector behind the read pointer. */
		if ((s[0x80 >> 2] > ptr && s[0x80 >> 2] <= ptr + 2048) || s[0x80 >> 2] == dma)
		{
			s[0x64 >> 2] |= 0x10000;
			if (s[0x84 >> 2] & 1)
			{
				hw->cd_xfer = 0;
				s[0x40 >> 2] &= ~4u;
				s[0x64 >> 2] |= CD_END;
			}
		}
	}
	/* The slot carries the rest of the raw sector for the kernel's software
	 * ECC (0x10072128), which sees one sector as header = slot+0x14, data =
	 * the 2 KB in the ring, then slot+0x18.. for raw bytes 0x810-0x92F (EDC,
	 * zeros, P and Q parity); slot+0x138 holds 294 bytes of C2 error flags,
	 * one bit per raw byte, all clear. */
	memset(desc, 0, 0x138 + 294);
	Put32(desc, 1);
	Put32(desc + 4, ptr);
	memcpy(desc + 0x14, hdr, 4);
	{
		static uint8_t raw[2352];
		if (!cdda && Cdrom_ReadRaw(hw->cd, (uint32_t)lba, raw))
		{
			memcpy(desc + 0x14, raw + 12, 4);
			memcpy(desc + 0x18, raw + 0x810, 0x120);
		}
	}
	/* The target follows the Transfer, so a read that is paused and re-armed
	 * (the driver backs off two tracks between bursts) picks up where it
	 * left off. */
	{
		uint32_t n	 = a + 1;
		s[0x1C >> 2] = (s[0x1C >> 2] & 0xFF000000u) | Bcd8(n / 4500) << 16 | Bcd8(n / 75 % 60) << 8 | Bcd8(n % 75);
	}
	s[0x70 >> 2] = (s70 & ~0x1Cu) | (cnt + 1) << 2;
	s[0x64 >> 2] |= CD_SLOT;
	CdKick(hw);
	hw->cd_sectors++;
	hw->cd_last_lba = (uint32_t)lba;
	if (!(s[0x20 >> 2] & 0x1000000))
	{
		uint32_t left = s[0x20 >> 2] & 0xFFFFFF;
		left		  = mode == 1 ? 0 : left ? left - 1 : 0;
		s[0x20 >> 2]  = (s[0x20 >> 2] & 0xFF000000u) | left;
		if (!left)
		{
			hw->cd_xfer = 0;
			s[0x40 >> 2] &= ~4u;
			s[0x64 >> 2] |= CD_END;
		}
	}
	if (cdsp_log)
	{
		static int n;
		if (n++ < 200000)
			TRACE(TRACE_HW, "[CD] %llu ms deliver lba %d mode %u -> %08X slot %u left %06X\n",
				  (unsigned long long)(Hw_Us(hw) / 1000), lba, mode, ptr, (rd + cnt) & 3, s[0x20 >> 2] & 0xFFFFFF);
	}
}

static void CdRelease(HW* hw, uint32_t v)
{
	uint32_t s70 = hw->ser[0x70 >> 2], rd = s70 & 3, cnt = s70 >> 2 & 7;
	if (v & 2)
		cnt = 0;
	else if ((v & 1) && cnt)
	{
		cnt--;
		rd = (rd + 1) & 3;
	}
	hw->ser[0x70 >> 2] = (s70 & ~0x3Fu) | cnt << 2 | rd;
	if (cnt)
		hw->ser[0x64 >> 2] |= CD_SLOT;
	CdIntCheck(hw);
}

/* One sector's worth of disc passing under the pickup. */
static void CdSector(HW* hw)
{
	CDSP* d		= &hw->dsp;
	uint32_t* s = hw->ser;
	if (!cdsp_reading(d))
		return;
	int32_t lba = Cdsp_Lba(d);
	uint8_t q[10];
	Cdsp_Subq(d, lba, q);
	s[0x54 >> 2] = 1u << 16 | q[0] << 8 | q[1];
	s[0x58 >> 2] = (uint32_t)q[2] << 24 | q[3] << 16 | q[4] << 8 | q[5];
	s[0x5C >> 2] = (uint32_t)q[6] << 24 | q[7] << 16 | q[8] << 8 | q[9];
	/* data sectors, including the 2 s pregap before track 1 (headers from 00:00:00) */
	if (lba >= -150 && hw->cd && lba < (int32_t)hw->cd->sector_count)
	{
		uint32_t a	 = (uint32_t)lba + 150;
		s[0x4C >> 2] = 0x80000000u | Bcd8(a / 4500) << 16 | Bcd8(a / 75 % 60) << 8 | Bcd8(a % 75);
	}
	if ((s[0x40 >> 2] & 4) && ((s[0x40 >> 2] & 0x18) || (s[0x40 >> 2] & 0x78) == 0x60) && lba >= 0 && hw->cd &&
		lba < (int32_t)hw->cd->sector_count)
		CdDeliver(hw, lba);
	s[0x64 >> 2] |= CD_SUBQ;
	CdIntCheck(hw);
	if (cdsp_log)
	{
		static int n;
		static int32_t prev = -99999;
		int Jump			= lba != prev + 1;
		prev				= lba;
		if (Jump && n++ < 300000)
			TRACE(
				TRACE_HW,
				"[CD] lba %d Q %02X %02X %02X %02X:%02X:%02X %02X %02X:%02X:%02X ctl=%08X en=%08X s70=%02X tgt=%06X\n",
				lba, q[0], q[1], q[2], q[3], q[4], q[5], q[6], q[7], q[8], q[9], s[0x40 >> 2], s[0x68 >> 2],
				s[0x70 >> 2], s[0x1C >> 2] & 0xFFFFFF);
	}
}

/* +0x60: two timers counting in units of (bits 19-0) APB clocks - the ROM
 * sets 0xB8600, 10 ms at 75 MHz. Bits 23-20 are a lost-signal watchdog
 * (interrupt bit 14): the driver arms it once focus locks (0x1005E50C) and
 * refocuses when it fires, so it only runs out while no frames come off the
 * disc. Bits 31-24 are a one-shot timeout (bit 15). Both restart
 * whenever the field is written. */
static uint64_t CdTimerUnitUs(HW* hw)
{
	uint64_t apb = hw->cpu_hz / ((hw->pmu.clocks >> 8 & 7) + 1);
	uint64_t u	 = (uint64_t)(hw->ser[0x60 >> 2] & 0xFFFFF) * 1000000u / (apb ? apb : 1);
	return u ? u : 1;
}

/* Once a data Transfer is under way (+0x40 bit 2, mode bits 4-3, first
 * sector found) only sectors actually taken keep the watchdog quiet: the
 * game kernel's driver can pause the pickup ahead of an unfinished stream
 * and relies on bit 14 to notice (0x10A0BAF8 stops the decoder and the
 * request is re-issued). The search before the first sector is not timed -
 * the ROM arms reads eight sectors early at single speed (107 ms). */
static int CdDecoding(HW* hw)
{
	uint32_t ctl = hw->ser[0x40 / 4];
	return (ctl & 4) && ((ctl & 0x18) || (ctl & 0x78) == 0x60) && hw->cd_xfer;
}

/* A sector taken restarts both timers: the timeout (bits 31-24) too, as the
 * game kernel's driver leaves its 2 s read timeout armed across a whole
 * stream and only expects it when data stops coming. */
static void CdKick(HW* hw)
{
	uint32_t Tick = hw->ser[0x60 >> 2] >> 20 & 15, tmo = hw->ser[0x60 >> 2] >> 24;
	if (Tick && hw->cd_tick_us)
		hw->cd_tick_us = Hw_Us(hw) + Tick * CdTimerUnitUs(hw);
	if (tmo && hw->cd_tmo_us)
		hw->cd_tmo_us = Hw_Us(hw) + tmo * CdTimerUnitUs(hw);
}

static void CdTimers(HW* hw, uint64_t now)
{
	uint32_t t	  = hw->ser[0x60 >> 2];
	uint32_t Tick = t >> 20 & 15, tmo = t >> 24;
	if (Tick && cdsp_reading(&hw->dsp) && !CdDecoding(hw) && hw->cd_tick_us)
		hw->cd_tick_us = now + Tick * CdTimerUnitUs(hw);
	if (Tick && now >= hw->cd_tick_us)
	{
		if (hw->cd_tick_us)
		{
			hw->ser[0x64 >> 2] |= 0x4000;
			CdIntCheck(hw);
		}
		hw->cd_tick_us = now + Tick * CdTimerUnitUs(hw);
	}
	if (!Tick)
		hw->cd_tick_us = 0;
	if (tmo && hw->cd_tmo_us && now >= hw->cd_tmo_us)
	{
		hw->ser[0x64 >> 2] |= 0x8000;
		CdIntCheck(hw);
		hw->cd_tmo_us = 0;
	}
}

static void CdTick(HW* hw)
{
	uint64_t now = Hw_Us(hw);
	Cdsp_Advance(&hw->dsp, now);
	CdTimers(hw, now);
	if (now < hw->cd_next_us)
		return;
	hw->cd_next_us = now + (uint64_t)(1000000.0 / (75.0 * cdsp_speed(&hw->dsp)));
	CdSector(hw);
}

/* ---------------------------------------------------------------- DMA controller */

/* 0xBC000000: the "Maiko DMAC" (kernel driver 0x100960E0-0x10096D80), IRQ 12.
 * Eight channels of four registers at +0x100 + 16n: +0 count (bits 9-0,
 * elements) | config (byte 2 bits 1-0 = element size 1/2/4), +4 source,
 * +8 destination. Global: +0x08 a 3-bit request line per channel, +0x0C
 * busy channels, +0x10 start (1 << n), +0x18 interrupt enable, +0x1C
 * end-of-Transfer status (write 1 to clear). Transfers here are memory to
 * memory and finish at once. */
#define INT_DMAC 12

static void DmacIntCheck(HW* hw)
{
	IntSet(hw, INT_DMAC, (hw->dma[0x1C >> 2] & hw->dma[0x18 >> 2]) != 0);
}

static void DmacRun(HW* hw, int ch)
{
	uint32_t* c					   = &hw->dma[(0x100 >> 2) + ch * 4];
	static const uint32_t esize[4] = {1, 2, 4, 4};
	uint32_t len				   = (c[0] & 0x3FF) * esize[c[0] >> 16 & 3];
	uint32_t src = c[1], dst = c[2];
	uint8_t *s = CdRam(hw, src, len), *d = CdRam(hw, dst, len);
	if (s && d)
		memmove(d, s, len);
	else
	{
		/* A device on one side: move it a word at a time over the Bus. */
		for (uint32_t i = 0; i < len; i += 4)
			Hw_Write32(hw, dst + i, Hw_Read32(hw, src + i));
	}
	if (hw->watch_len && dst < hw->watch_lo + hw->watch_len && hw->watch_lo < dst + len)
		TRACE(TRACE_HW, "[WATCH] DMAC ch%d %08X -> %08X, %u bytes frame %lu\n", ch, src, dst, len,
			  (unsigned long)hw->frame);
	if (hw->dma_log++ < 50 || ENVC("VFLASH_DMALOG"))
		TRACE(TRACE_HW, "[DMAC] ch%d %08X -> %08X, %u bytes (cfg %08X)\n", ch, src, dst, len, c[0]);
	hw->dma[0x1C >> 2] |= 1u << ch;
	hw->dma[0x0C >> 2] &= ~(1u << ch);
}

static uint32_t DmacRead(HW* hw, uint32_t pa)
{
	uint32_t r = pa & 0xFFF;
	if (r < 0x200)
		return hw->dma[r >> 2];
	Unmodelled(hw, pa, 0, 32, 0);
	return 0;
}

static void DmacWrite(HW* hw, uint32_t pa, uint32_t v)
{
	uint32_t r = pa & 0xFFF;
	if (r >= 0x200)
	{
		Unmodelled(hw, pa, 1, 32, v);
		return;
	}
	switch (r)
	{
		case 0x10:
			for (int ch = 0; ch < 8; ch++)
				if (v >> ch & 1)
					DmacRun(hw, ch);
			DmacIntCheck(hw);
			return;
		case 0x1C:
			hw->dma[r >> 2] &= ~v;
			DmacIntCheck(hw);
			return;
		case 0x18:
			hw->dma[r >> 2] = v;
			DmacIntCheck(hw);
			return;
	}
	hw->dma[r >> 2] = v;
}

/* ---------------------------------------------------------------- 0xA0000000, 0xA4000000 */

#define MC_SIZE (8u << 20)
#define MC_PAGES 8192u
#define SF_SIZE 0x10000u

/* 0xA0000000: the SPI master's mirror of the memory card, read as words of
 * four bytes, the first byte the most significant ("everything must be stored
 * in big endian u32 words, since the content is read via the SPI Mirror",
 * vtech-tools/memcard/bootcard.c). Both kernels look for a "New_Flash_Driver"
 * image there (magic at 0x100A0648, stored with each word byte-swapped) and
 * for a "VFLASHQA" test image at +0xC0, after writing 2 to the SPI master at
 * 0xA1000000: that is how a card made with bootcard boots. Without a card the
 * window reads as erased. */
static uint32_t XflashRead(HW* hw, uint32_t pa)
{
	uint32_t o = pa & (MC_SIZE - 4) & ~3u;

	if (!hw->mc)
		return 0xFFFFFFFFu;
	return (uint32_t)hw->mc[o] << 24 | hw->mc[o + 1] << 16 | hw->mc[o + 2] << 8 | hw->mc[o + 3];
}

/* 0xA4000000: a format converter the game kernels use: write an operand to
 * a register and read the result back at once.
 *   +0x00  IEEE single -> half (the graphics engine's float format: model
 *          vertices are halves; the projection scales 0x78/0x79 are made
 *          here from 120/tan and 256/tan of half the field of view,
 *          0x10A7B8E8)
 *   +0x18  20.12 fixed -> 16 bits, read as 4.12 (matrices), kept as written
 * The other registers keep what was written. */
static uint16_t F32ToHalf(uint32_t f)
{
	uint32_t s = f >> 16 & 0x8000, e = f >> 23 & 0xFF, m = f & 0x7FFFFF;
	if (e == 0xFF)
		return (uint16_t)(s | 0x7C00 | (m ? 0x200 : 0));
	int he = (int)e - 127 + 15;
	if (he >= 31)
		return (uint16_t)(s | 0x7C00);
	if (he <= 0)
	{ /* subnormal or zero */
		if (he < -10)
			return (uint16_t)s;
		m |= 0x800000;
		uint32_t sh = (uint32_t)(14 - he), hm = m >> sh;
		if ((m >> (sh - 1)) & 1)
			hm++;
		return (uint16_t)(s | hm);
	}
	uint32_t h = s | (uint32_t)he << 10 | m >> 13;
	if (m & 0x1000)
		h++; /* round half up */
	return (uint16_t)h;
}

/* The converters produce/consume the engine's 16-bit float (Ge_F16To):
 * +0x00 IEEE single -> f16, +0x04 f16 -> single, +0x18 20.12 -> f16,
 * +0x1C f16 -> 20.12 (0x10A6E6B0 and its software inverse 0x10A6E658 in
 * Disney Princess). VFLASH_HALF=1 restores the old half / echo model. */
static uint32_t MathuRead(HW* hw, uint32_t pa)
{
	static int old = -1;
	if (old < 0)
		old = ENVC("VFLASH_HALF") && atoi(ENVC("VFLASH_HALF"));
	uint32_t v = hw->mathu[(pa & 0x3F) >> 2];
	if (old)
		return (pa & 0x3F) == 0 ? F32ToHalf(v) : v;
	union
	{
		uint32_t u;
		float f;
	} c;
	switch (pa & 0x3F)
	{
		case 0x00:
			c.u = v;
			return Ge_F16From(c.f);
		case 0x04:
			c.f = (float)Ge_F16To((uint16_t)v);
			return c.u;
		case 0x18:
			return Ge_F16From((int32_t)v / 4096.0);
		case 0x1C:
			return (uint32_t)(int32_t)lround(Ge_F16To((uint16_t)v) * 4096.0);
	}
	return v;
}

static void MathuWrite(HW* hw, uint32_t pa, uint32_t v)
{
	if (ENVC("VFLASH_MATHLOG"))
	{
		static int n;
		if (n++ < 3000 && (pa & 0x3F) == 0)
			TRACE(TRACE_HW, "[MATH] +%02X <- %08X PC=%08X LR=%08X\n", pa & 0x3F, v, hw->cpu->r[15], hw->cpu->r[14]);
	}
	hw->mathu[(pa & 0x3F) >> 2] = v;
}

/* ---------------------------------------------------------------- SPI master */

/* 0xA1000000: SPI master. +0x04 starts a transfer: bits 16+ are its length
 * in bits less one, bit 0 the start. The bits go out of +0x1C and then +0x20,
 * most significant first, and come in at the bottom: a transfer of up to 32
 * bits shifts +0x1C alone, a longer one +0x1C and +0x20 as one 64-bit
 * register (vtech-lib reads a status byte from +0x1C after 24 bits, a data
 * byte from the bottom of +0x20 after 40 bits and from its top after 64).
 * +0x10 bit 0 is "done"; a transfer here is done at once.
 *
 * One transfer is one command to the selected device, chip select framing it.
 * On the SPI are the memory card and the system flash; GPIO A2 bit 3 picks
 * the system flash (vtech-lib's SF_initall, MC_initall). The models and the
 * register layout follow FlashEm by WizzardSK (MIT), who worked them out from
 * vtech-lib / vtech-tools and the games' own drivers.
 *
 * The card is an Atmel AT45DB642 DataFlash: ID 1F 28 (vtech-tools'
 * spidump), 8 MB in 8192 pages of 1024 bytes - addressed as page << 10 |
 * byte, the "power of two" page size - with two 1024-byte SRAM buffers. */
static uint8_t McStatus(void)
{
	return 0x80 | 0x3C | 1; /* ready, density 64 Mbit, 1024-byte pages */
}

static void McCommand(HW* hw, const uint8_t* tx, uint8_t* rx, int n)
{
	uint8_t* m	  = hw->mc;
	uint32_t a	  = (uint32_t)tx[1] << 16 | tx[2] << 8 | tx[3];
	uint32_t page = a >> 10 & (MC_PAGES - 1), off = a & 0x3FF;

	memset(rx, 0xFF, (size_t)n);
	switch (tx[0])
	{
		case 0x9F: /* manufacturer and device ID */
		{
			static const uint8_t id[] = {0x1F, 0x28, 0x00, 0x01, 0x00};

			for (int i = 1; i < n; i++)
				rx[i] = i - 1 < 5 ? id[i - 1] : 0;
			return;
		}
		case 0xD7:
		case 0x57: /* status register, repeated while selected */
			for (int i = 1; i < n; i++)
				rx[i] = McStatus();
			return;
		case 0x03:
		case 0x0B:
		case 0xE8:
		case 0x68:
		case 0xD2:
		case 0x52:
		{
			/* continuous array read (low and high frequency), main memory page
			 * read: the bytes follow the address and the command's dummy bytes,
			 * a page read wrapping at the end of its page */
			int skip = tx[0] == 0x03 ? 4 : tx[0] == 0x0B ? 5 : 8;

			for (int i = skip; i < n; i++)
			{
				uint32_t p = tx[0] == 0xD2 || tx[0] == 0x52 ? (page << 10 | ((off + (uint32_t)(i - skip)) & 0x3FF))
															: (a + (uint32_t)(i - skip)) & (MC_SIZE - 1);

				rx[i] = m[p];
			}
			return;
		}
		case 0xD4:
		case 0xD6:
		case 0x54:
		case 0x56: /* buffer read */
			for (int i = (tx[0] & 0x80) ? 5 : 4; i < n; i++)
				rx[i] = hw->mc_buf[(tx[0] & 2) != 0][(off + (uint32_t)i - ((tx[0] & 0x80) ? 5u : 4u)) & 0x3FF];
			return;
		case 0x84:
		case 0x87: /* buffer write */
			for (int i = 4; i < n; i++)
				hw->mc_buf[tx[0] == 0x87][(off + (uint32_t)i - 4) & 0x3FF] = tx[i];
			return;
		case 0x53:
		case 0x55: /* main memory page to buffer */
			memcpy(hw->mc_buf[tx[0] == 0x55], m + (page << 10), 1024);
			return;
		case 0x83:
		case 0x86:
		case 0x88:
		case 0x89:
		{
			/* buffer to main memory page, with or without a built-in erase;
			 * without one, programming can only clear bits */
			const uint8_t* b = hw->mc_buf[tx[0] == 0x86 || tx[0] == 0x89];
			uint8_t* p		 = m + (page << 10);

			for (int i = 0; i < 1024; i++)
				p[i] = tx[0] <= 0x86 ? b[i] : p[i] & b[i];
			hw->mc_dirty = 1;
			return;
		}
		case 0x82:
		case 0x85: /* main memory program through a buffer */
		{
			uint8_t* b = hw->mc_buf[tx[0] == 0x85];

			for (int i = 4; i < n; i++)
				b[(off + (uint32_t)i - 4) & 0x3FF] = tx[i];
			memcpy(m + (page << 10), b, 1024);
			hw->mc_dirty = 1;
			return;
		}
		case 0x81: /* page erase */
			memset(m + (page << 10), 0xFF, 1024);
			hw->mc_dirty = 1;
			return;
		case 0x50: /* block erase: 8 pages */
			memset(m + ((page & ~7u) << 10), 0xFF, 8 * 1024);
			hw->mc_dirty = 1;
			return;
		case 0x7C: /* sector erase */
			memset(m + ((page & ~255u) << 10), 0xFF, 256 * 1024);
			hw->mc_dirty = 1;
			return;
		case 0xC7: /* chip erase: C7 94 80 9A */
			if (n >= 4 && tx[1] == 0x94 && tx[2] == 0x80 && tx[3] == 0x9A)
			{
				memset(m, 0xFF, MC_SIZE);
				hw->mc_dirty = 1;
			}
			return;
	}
	/* 0xAB release from deep power-down, 0xB9 deep power-down and the rest
	 * answer nothing */
}

/* The system flash: an SST25VF512, 64 KB, on the SPI with GPIO A2 bit 3
 * high (MAME's French V.Smile Pro set dumps it as sst25vf512.u5). The ROM's
 * driver (0x10007E70) knows it by the ID that RES (0xAB) returns, BF 48. At
 * 0xE000 (else 0xF000) it keeps the console's settings (language, logos).
 * Games keep records there too, through the ROM's API at 0x10007000:
 * Bratz Fashion Pixiez makes the player's profile at a new game and reads it
 * back when the cinema or the park loads; with no chip the read failed and
 * the game jumped through a garbage pointer. So the chip is always fitted,
 * and kept in a file like the card.
 *
 * The chip drives its output only while it answers; for the bytes clocked
 * while it takes a command and its address the ROM's driver reads 0 (its
 * programming loop at 0x10007B34 polls with a 16-bit "03 00" and waits for
 * bit 0 to clear: with 0xFF there it spent 0x100000 polls on every byte). */
static void SfCommand(HW* hw, const uint8_t* tx, uint8_t* rx, int n)
{
	uint8_t* f = hw->sf;
	uint32_t a = ((uint32_t)tx[1] << 16 | tx[2] << 8 | tx[3]) & (SF_SIZE - 1);

	memset(rx, 0x00, (size_t)n);
	switch (tx[0])
	{
		case 0xAB:
		case 0x90: /* read ID: manufacturer and device alternate */
			for (int i = 4; i < n; i++)
				rx[i] = ((a + (uint32_t)i - 4) & 1) ? 0x48 : 0xBF;
			return;
		case 0x05: /* read status */
			for (int i = 1; i < n; i++)
				rx[i] = hw->sf_status;
			return;
		case 0x03:
		case 0x0B: /* read, fast read (a dummy byte) */
		{
			int skip = tx[0] == 0x03 ? 4 : 5;

			for (int i = skip; i < n; i++)
				rx[i] = f[(a + (uint32_t)(i - skip)) & (SF_SIZE - 1)];
			return;
		}
		case 0x06: /* WREN */
			hw->sf_status |= 0x02;
			return;
		case 0x04: /* WRDI */
			hw->sf_status &= (uint8_t)~0x02;
			hw->sf_aai = 0;
			return;
		case 0x50: /* EWSR */
			return;
		case 0x01:
			if (n > 1)
				hw->sf_status = (uint8_t)((hw->sf_status & 0x02) | (tx[1] & 0x0C));
			return;
	}
	if (!(hw->sf_status & 0x02))
		return; /* the rest need write enable */
	switch (tx[0])
	{
		case 0x02: /* byte program: only clears bits */
			if (n > 4)
				f[a] &= tx[4];
			break;
		case 0xAF: /* auto address increment: address once, then bytes */
			if (!hw->sf_aai)
			{
				if (n > 4)
					f[a] &= tx[4];
				hw->sf_aai		= 1;
				hw->sf_aai_addr = (a + 1) & (SF_SIZE - 1);
			}
			else if (n > 1)
			{
				f[hw->sf_aai_addr] &= tx[1];
				hw->sf_aai_addr = (hw->sf_aai_addr + 1) & (SF_SIZE - 1);
			}
			hw->sf_dirty = 1;
			return; /* WEL stays set until WRDI */
		case 0x20: /* 4 KB */
			memset(f + (a & ~0xFFFu), 0xFF, 0x1000);
			break;
		case 0x52: /* 32 KB */
			memset(f + (a & ~0x7FFFu), 0xFF, 0x8000);
			break;
		case 0x60:
		case 0xC7: /* chip */
			memset(f, 0xFF, SF_SIZE);
			break;
		default:
			return;
	}
	hw->sf_dirty = 1;
	hw->sf_status &= (uint8_t)~0x02;
}

static void SpiTransfer(HW* hw, uint32_t ctrl)
{
	int bits	 = (int)(ctrl >> 16 & 0x3F) + 1, n = bits / 8;
	uint64_t reg = (uint64_t)hw->spi[0x1C >> 2] << 32 | hw->spi[0x20 >> 2];
	uint8_t tx[8], rx[8];
	uint64_t in = 0;

	if (bits <= 32)
		reg = (uint64_t)hw->spi[0x1C >> 2] << 32;
	for (int i = 0; i < 8; i++)
		tx[i] = (uint8_t)(reg >> (56 - 8 * i));
	memset(rx, 0xFF, sizeof(rx));
	/* GPIO A2 bit 3 low: the card, if one is in; high: the system flash */
	if (hw->mc && n && !(hw->gpio[0].out[2] & 0x08))
		McCommand(hw, tx, rx, n);
	else if (n && (hw->gpio[0].out[2] & 0x08))
		SfCommand(hw, tx, rx, n);
	for (int i = 0; i < n; i++)
		in = in << 8 | rx[i];
	if (bits % 8)
		in = in << (bits % 8) | ((1u << (bits % 8)) - 1);
	if (bits <= 32)
	{
		uint32_t d = hw->spi[0x1C >> 2];

		hw->spi[0x1C >> 2] = (bits == 32 ? 0 : d << bits) | (uint32_t)in;
	}
	else
	{
		/* +0x20 ends with the last 32 bits received; +0x1C keeps the first
		 * 32. The game kernel sends the card's ID command (9F) as 40 bits
		 * and wants 1F 28 00 in the low bytes of +0x1C. */
		reg				   = (bits == 64 ? 0 : reg << bits) | in;
		hw->spi[0x1C >> 2] = (uint32_t)(in >> (bits - 32));
		hw->spi[0x20 >> 2] = (uint32_t)reg;
	}
}

static uint32_t SpiRead(HW* hw, uint32_t pa)
{
	if ((pa & 0xFF) == 0x10)
		return 1;
	return hw->spi[(pa & 0x3F) >> 2];
}

static void SpiWrite(HW* hw, uint32_t pa, uint32_t v)
{
	if ((pa & 0xFF) == 0x04 && (v & 1) && !hw->mc && hw->spi_log++ < 40)
		TRACE(TRACE_HW, "[SPI] tx %08X len=%u PC=%08X\n", hw->spi[0x1C >> 2], v >> 16, hw->cpu->r[15]);
	hw->spi[(pa & 0x3F) >> 2] = v;
	if ((pa & 0xFF) == 0x04 && (v & 1))
		SpiTransfer(hw, v);
}

/* A card comes formatted: the game kernels' card file system wants its
 * header, "VFLASH_EXT_FLAG" and a state byte, in two copies, at byte 0 and at
 * 0x4000. With the state 0xFF in both (a card not used yet) the game marks
 * the first copy valid, takes the 16 KB table area as it is and mounts the
 * card. A card with no header is "not formatted" there and the game cannot
 * format one: Save fails. So a card that is erased at the start - new, or
 * written blank - gets the two headers. */
static void McFormatIfBlank(uint8_t* mc)
{
	static const char flag[15] = {'V', 'F', 'L', 'A', 'S', 'H', '_', 'E', 'X', 'T', '_', 'F', 'L', 'A', 'G'};

	for (uint32_t i = 0; i < 0x8000; i++)
		if (mc[i] != 0xFF)
			return;
	memcpy(mc, flag, sizeof flag);
	memcpy(mc + 0x4000, flag, sizeof flag);
}

int Hw_CardInsert(HW* hw, const uint8_t* data, uint32_t len)
{
	if (!hw->mc && !(hw->mc = (uint8_t*)malloc(MC_SIZE)))
		return 0;
	memset(hw->mc, 0xFF, MC_SIZE);
	if (data)
		memcpy(hw->mc, data, len < MC_SIZE ? len : MC_SIZE);
	McFormatIfBlank(hw->mc);
	hw->mc_dirty = 0;
	return 1;
}

uint8_t* Hw_Card(HW* hw, uint32_t* len)
{
	if (len)
		*len = hw->mc ? MC_SIZE : 0;
	return hw->mc;
}

int Hw_CardDirty(HW* hw, int clear)
{
	int d = hw->mc_dirty;

	if (clear)
		hw->mc_dirty = 0;
	return d;
}

int Hw_SysFlashInsert(HW* hw, const uint8_t* data, uint32_t len)
{
	memset(hw->sf, 0xFF, SF_SIZE);
	if (data)
		memcpy(hw->sf, data, len < SF_SIZE ? len : SF_SIZE);
	hw->sf_dirty = 0;
	return 1;
}

uint8_t* Hw_SysFlash(HW* hw, uint32_t* len)
{
	if (len)
		*len = SF_SIZE;
	return hw->sf;
}

int Hw_SysFlashDirty(HW* hw, int clear)
{
	int d = hw->sf_dirty;

	if (clear)
		hw->sf_dirty = 0;
	return d;
}

/* ---------------------------------------------------------------- display */

/* 0xA8000000: the display controller. The kernel clears 0xCD registers, then
 * sets +0x90/+0x94 = 240 << 16 | 512 and +0x98 = 0x10800000, a framebuffer in
 * SDRAM. Held as a register file and logged while its layout is worked out. */
static uint32_t LcdRead(HW* hw, uint32_t pa)
{
	return hw->lcd[(pa & 0xFFF) >> 2];
}

/* The block is also a command-list engine, as the game kernels drive it
 * (0x10A36B7C in a BOOT.BIN kernel): +0x28 takes a list's address, writing
 * 1 to +0x00 runs it, and the end is reported on IRQ 8 with status +0x14 =
 * 0xFD08 (list end opcode in bits 15-8, bit 3 done) - here at the next
 * vblank, as the lists are not timed yet; the handler clears it
 * by writing 0x3F. The list itself is not executed yet - it is logged. */
#define INT_LCD 8

static void LcdIntCheck(HW* hw)
{
	IntSet(hw, INT_LCD, (hw->lcd[0x14 >> 2] & 0x3F) != 0);
}

/* VFLASH_GECAP=<file>,<frame>[,<frames>]: record the graphics engine's
 * input for gereplay (tools/gereplay.c) - the GE state and all of RAM before
 * the first list from <frame> on, then before each later list only the 4 KB
 * pages the CPU changed (what the GE itself drew is left out, so a replay
 * shows what the current ge.c draws), with the list address and surface.
 * Records:
 *   "GECAP2" u32 sizeof(GE), GE
 *   'P' u32 addr, 4096 bytes       a RAM page
 *   'L' u32 list, u32 surface (row 0, as GE.surface), u32 top, u32 frame
 *   'E'                            end */
static uint8_t* ge_cap_shadow;
static int ge_cap_on;

/* after a list has Run: take what the GE drew into the shadow */
static void Ge_CaptureDone(HW* hw)
{
	if (ge_cap_on)
		memcpy(ge_cap_shadow, hw->ram, RAM_SIZE);
}

static void Ge_Capture(HW* hw, uint32_t list)
{
	static FILE* f;
	uint8_t* shadow = ge_cap_shadow;
	static uint64_t from, to;
	static int state; /* 0 unparsed, 1 waiting, 2 recording, 3 done */
	if (state == 0)
	{
		const char* e = ENVC("VFLASH_GECAP");
		char path[512];
		unsigned long fr = 0, n = 1;
		state = 3;
		if (!e || sscanf(e, "%511[^,],%lu,%lu", path, &fr, &n) < 2)
			return;
		if (!(f = fopen(path, "wb")) || !(shadow = ge_cap_shadow = calloc(1, RAM_SIZE)))
			return;
		from  = fr;
		to	  = fr + n;
		state = 1;
	}
	if (state == 1 && hw->frame >= from)
	{
		uint32_t sz = sizeof(GE);
		fwrite("GECAP2", 1, 6, f);
		fwrite(&sz, 4, 1, f);
		fwrite(&hw->ge, sizeof(GE), 1, f);
		memset(shadow, 0xA5, RAM_SIZE); /* forces every page out first */
		state	  = 2;
		ge_cap_on = 1;
	}
	if (state != 2)
		return;
	if (hw->frame >= to)
	{
		fputc('E', f);
		fclose(f);
		f		  = NULL;
		state	  = 3;
		ge_cap_on = 0;
		TRACE(TRACE_HW, "[GECAP] done\n");
		return;
	}
	for (uint32_t o = 0; o < RAM_SIZE; o += 4096)
		if (memcmp(shadow + o, hw->ram + o, 4096))
		{
			uint32_t a = 0x10000000u + o;
			memcpy(shadow + o, hw->ram + o, 4096);
			fputc('P', f);
			fwrite(&a, 4, 1, f);
			fwrite(hw->ram + o, 1, 4096, f);
		}
	uint32_t rec[4] = {list, hw->ge.surface, (uint32_t)hw->ge.top, (uint32_t)hw->frame};
	fputc('L', f);
	fwrite(rec, 4, 4, f);
}

static void LcdRunList(HW* hw)
{
	uint32_t a = hw->lcd[0x28 >> 2];
	if (ENVC("VFLASH_LCDLOG"))
	{
		static int n;
		if (n++ < 200)
		{
			TRACE(TRACE_HW, "[LCD] run list at %08X:", a);
			for (int k = 0; k < 64; k++)
			{
				uint32_t w = Hw_Read32(hw, a + 4 * k);
				TRACE(TRACE_HW, " %08X", w);
				if ((w & 0xFFFF0000u) == 0x14000000u && (w & 0xFF00) == 0xFD00)
					break;
			}
			TRACE(TRACE_HW, "\n");
		}
	}
	hw->ge.ram		= hw->ram;
	hw->ge.ram_size = RAM_SIZE;
	hw->ge.top		= (int)(hw->lcd[0x90 >> 2] >> 16 & 0xFFF);
	hw->ge.surface	= hw->lcd[0x98 >> 2] - (uint32_t)(hw->ge.top >> 3) * 16384;
	hw->ge.log		= ENVC("VFLASH_GELOG") != NULL;
	hw->ge.nodepth	= ENVC("VFLASH_NODEPTH") != NULL;
	hw->ge.no3d		= ENVC("VFLASH_NO3D") != NULL;
	/* VFLASH_GETRACE=<frame> traces 3 frames, <a>-<b> the frames a to b */
	hw->ge.trace = 0;
	if (ENVC("VFLASH_GETRACE"))
	{
		char* e;
		unsigned long long a0 = strtoull(ENVC("VFLASH_GETRACE"), &e, 10);
		unsigned long long b0 = *e == '-' ? strtoull(e + 1, NULL, 10) : a0 + 2;
		hw->ge.trace		  = hw->frame >= a0 && hw->frame <= b0;
	}
	if (hw->ge.trace)
		TRACE(TRACE_HW, "[GET] list %08X surface %08X (row 0)\n", a, hw->ge.surface);
	if (ENVC("VFLASH_SURFLOG"))
	{
		static uint32_t l90, l94, l98;
		if (hw->lcd[0x90 >> 2] != l90 || hw->lcd[0x94 >> 2] != l94 || hw->lcd[0x98 >> 2] != l98)
			TRACE(TRACE_HW, "[SURF] frame %lu list %08X: +90 %08X +94 %08X +98 %08X\n", (unsigned long)hw->frame, a,
				  l90 = hw->lcd[0x90 >> 2], l94 = hw->lcd[0x94 >> 2], l98 = hw->lcd[0x98 >> 2]);
	}
	Ge_Capture(hw, a);
	uint32_t px0 = hw->ge.pixels;
	{
		uint64_t t0 = PROF_BEGIN();
		Ge_Run(&hw->ge, a);
		PROF_END(PROF_GE, t0);
	}
	Ge_CaptureDone(hw);
	if (hw->ge.log && hw->frame % 60 == 0)
		TRACE(TRACE_HW, "[GE] frame %lu: %u sprites, %u pixels so far; tex (%d,%d) %d bpp pal (%d,%d)\n",
			  (unsigned long)hw->frame, hw->ge.sprites, hw->ge.pixels, hw->ge.tex_x, hw->ge.tex_y, hw->ge.tex_bpp,
			  hw->ge.pal_x, hw->ge.pal_y);
	/* The engine fills about a pixel every 10 ns; a list ends that long
	 * after it starts (the kernel waits for it before its next frame). */
	hw->lcd_busy	= 1;
	hw->lcd_done_us = Hw_Us(hw) + 20 + (hw->ge.pixels - px0) / 100;
}

static void LcdWrite(HW* hw, uint32_t pa, uint32_t v)
{
	uint32_t i = (pa & 0xFFF) >> 2;
	if (i == 0x14 >> 2)
	{
		hw->lcd[i] &= ~(v & 0x3F);
		LcdIntCheck(hw);
		return;
	}
	if (hw->lcd[i] != v && i != 0x28 >> 2 && hw->lcd_log++ < 400)
		TRACE(TRACE_HW, "[LCD] %08X = %08X (was %08X) PC=%08X\n", pa, v, hw->lcd[i], hw->cpu->r[15]);
	hw->lcd[i] = v;
	if (i == 0 && (v & 1))
	{
		hw->ge_started++;
		LcdRunList(hw);
	}
}

/* ---------------------------------------------------------------- MMIO histogram */

static void HistNote(HW* hw, uint32_t pa, int w)
{
	uint32_t key = (pa & ~3u) | (w ? 1 : 0), pc = hw->cpu->r[15];
	uint32_t h = ((key * 2654435761u) ^ (pc * 40503u)) & 4095;
	for (int k = 0; k < 4096; k++, h = (h + 1) & 4095)
	{
		if (hw->hist[h].n && hw->hist[h].addr == key && hw->hist[h].pc == pc)
		{
			hw->hist[h].n++;
			return;
		}
		if (!hw->hist[h].n)
		{
			hw->hist[h].addr = key;
			hw->hist[h].pc	 = pc;
			hw->hist[h].n	 = 1;
			return;
		}
	}
}

static int HistCmp(const void* a, const void* b)
{
	const uint32_t *x = a, *y = b;
	return x[2] < y[2] ? 1 : x[2] > y[2] ? -1 : 0;
}

static void HistPrint(HW* hw)
{
	qsort(hw->hist, 4096, sizeof hw->hist[0], HistCmp);
	TRACE(TRACE_HW, "[IOHIST] frames %lu-%lu:\n", (unsigned long)hw->hist_from, (unsigned long)hw->hist_to);
	for (int i = 0; i < 400 && hw->hist[i].n; i++)
		TRACE(TRACE_HW, "[IOHIST] %8u %s %08X PC=%08X\n", hw->hist[i].n, (hw->hist[i].addr & 1) ? "W" : "R",
			  hw->hist[i].addr & ~1u, hw->hist[i].pc);
}

/* ---------------------------------------------------------------- video engine */

/* +0x00 is interrupt status (write 1 to clear), +0x04 its mask; the kernel's
 * handler (0x10090E3C) takes line 21 and treats bit 1 as the field/vblank
 * event, from which it resumes the task that asked to be woken on the next
 * frame. Everything else is a logged register file for now. */
static void VeIntCheck(HW* hw)
{
	IntSet(hw, INT_VIDEO, (hw->ve[0] & hw->ve[1]) != 0);
}

static uint32_t VeRead(HW* hw, uint32_t pa)
{
	uint32_t off = pa - VE_BASE;
	if (off < 0x800)
		return hw->ve[off >> 2];
	if (off >= 0x1000 && off < 0x2000)
		return hw->ve_mid[(off - 0x1000) >> 2];
	if (off >= 0x2000 && off < 0x3000)
		return hw->ve_hi[(off - 0x2000) >> 2];
	Unmodelled(hw, pa, 0, 32, 0);
	return 0;
}

static void VeWrite(HW* hw, uint32_t pa, uint32_t v)
{
	uint32_t off = pa - VE_BASE, *r;
	if (off == 0x00)
	{
		hw->ve[0] &= ~v;
		VeIntCheck(hw);
		return;
	}
	if (off < 0x800)
		r = &hw->ve[off >> 2];
	else if (off >= 0x1000 && off < 0x2000)
		r = &hw->ve_mid[(off - 0x1000) >> 2];
	else if (off >= 0x2000 && off < 0x3000)
		r = &hw->ve_hi[(off - 0x2000) >> 2];
	else
	{
		Unmodelled(hw, pa, 1, 32, v);
		return;
	}
	if ((off == 0x160 || off == 0x164) && *r != v && ENVC("VFLASH_VELOG"))
		TRACE(TRACE_HW, "[VE] f%lu layer %u address %08X (was %08X) PC=%08X\n", (unsigned long)hw->frame,
			  (off - 0x160) / 4, v, *r, hw->cpu->r[15]);
	if (*r != v && (hw->ve_log++ < 300 || (ENVC("VFLASH_VELOG") && hw->ve_log < 3000)))
		TRACE(TRACE_HW, "[VE] %08X = %08X (was %08X) PC=%08X\n", pa, v, *r, hw->cpu->r[15]);
	*r = v;
	if (off == 0x04)
		VeIntCheck(hw);
}

/* Scan-out, as the kernel's video driver (0x1008EF00-0x10091200) programs it:
 *   +0x0C          screen size: (w-1) | (h-1) << 16
 *   +0x100         layer enables (bits 0-3 tile layers, 4-5 colour layers)
 *   +0x104         per tile layer, byte i bits 0-1: map width = 16 << n tiles
 *   +0x140 + 4i    tile layer i's map: 16-bit entries, one per 8x8 tile
 *   +0x150 + 4i    tile layer i's tiles: 64 bytes each, 8-bit palette indices
 *   +0x10C         background colour (BGR555), where every layer is clear
 *   +0x160         colour layer 0: 16-bit BGR555, bit 15 = transparent
 *   +0x164/168/16C colour layer 1: linear Y/U/V 4:2:0 planes
 *   +0x130/+0x138  windows of colour layers 0/1: start, end = x | y << 16
 * All tile layers share the palette at 0xB8000800, whose bit 15 is also
 * transparent. Drawn back to front over the background:
 * movie colour layer 1, RGB colour layer 0, then tile layers 0-3. The tile entries' upper
 * bits and the per-layer position registers (+0x110 + 4i) are not worked out
 * yet; entries are taken as plain tile numbers and positions as zero. */
/* Colours are xBGR1555 - red in the low bits. The kernel's BMP loader
 * (0x1001318C) builds them that way from 24-bit palette entries. */
static inline uint32_t Rgb555(uint16_t c)
{
	uint32_t r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
	return 0xFF000000u | (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2);
}

static unsigned VeClip8(int v)
{
	return v < 0 ? 0u : v > 255 ? 255u : (unsigned)v;
}

/* Full-range JPEG YCbCr from the native DSP. Chroma is shared by each2x2
 * luma block. Exact analogue conversion/filtering awaits a hardware capture. */
static uint32_t VeYuv(unsigned y, unsigned u, unsigned v)
{
	int cb = (int)u - 128, cr = (int)v - 128;
	unsigned r = VeClip8((int)y + ((91881 * cr + 32768) >> 16));
	unsigned g = VeClip8((int)y - ((22554 * cb + 46802 * cr + 32768) >> 16));
	unsigned b = VeClip8((int)y + ((116130 * cb + 32768) >> 16));
	return 0xff000000u | r << 16 | g << 8 | b;
}

static const uint8_t* RamAt(HW* hw, uint32_t pa, uint32_t len)
{
	return (pa - RAM_BASE < RAM_SIZE && pa - RAM_BASE + len <= RAM_SIZE) ? hw->ram + (pa - RAM_BASE) : NULL;
}

void Hw_ScreenSize(HW* hw, int* w, int* h)
{
	*w = hw->scr_w;
	*h = hw->scr_h;
}

/* The ROM is still getting a disc's game going: from power-on until the game
 * kernel starts using the graphics engine (Dingo Rallye: frame ~790; the
 * ROM runs one list while it sets the engine up, a game dozens a second), capped
 * at 30 s in case a game never does. Only the ROM's splash and the loading
 * of BOOT.BIN happen in this time, so frontends may Run it unthrottled. */
int Hw_Booting(HW* hw)
{
	return hw->cd && hw->cd->is_open && hw->ge_started < 16 && hw->frame < 1800;
}

/* With no disc there is no game to wait for: the animation is over for
 * certain well before the BIOS menu has been up for ten seconds. */
#define EMPTY_DRIVE_INTRO_FRAMES 600

int Hw_IntroActive(HW* hw)
{
	if (hw->cd && hw->cd->is_open)
		return Hw_Booting(hw);
	return hw->frame < EMPTY_DRIVE_INTRO_FRAMES;
}

/* ---- output stage: internal resolution and FMV stretch ------------------- */

/* The picture is composed at native size first (everything in VeRender was
 * always so), then brought to the output scale. Kept outside HW because HW is
 * what save states copy wholesale. */
static uint32_t s_nat[VFLASH_FB_MAX_W * VFLASH_FB_MAX_H];
static int		s_scale = 1;
static int		s_stretch;
static struct
{
	int x0, y0, w, h;		/* the movie window the box was measured in */
	int bx0, by0, bx1, by1; /* union of the non-black areas seen so far */
	int valid;
} s_fmv;

void Hw_SetScale(int k)
{
	s_scale = k < 1 ? 1 : k > 4 ? 4 : k;
	Ge_SetScale(s_scale);
}

void Hw_SetStretch(int on)
{
	s_stretch	= on;
	s_fmv.valid = 0;
}

static int NotBlack(uint32_t px)
{
	/* #000 is the background; a little compression noise is not content. */
	return (int)(px >> 16 & 255) > 12 || (int)(px >> 8 & 255) > 12 || (int)(px & 255) > 12;
}

/* Full-motion video usually arrives as a small picture inside a black
 * frame. Finds the part of the movie window that is not black (the union of
 * every frame since the window last changed, so a dark scene cannot make the
 * picture breathe) and redraws it, enlarged to fit the whole screen with its
 * proportions kept, over a black background. */
static void VeStretchMovie(uint32_t* fb, int W, int H, int x0, int y0, int w, int h, uint32_t bg)
{
	int bx0 = w, by0 = h, bx1 = -1, by1 = -1;

	if (x0 < 0 || y0 < 0 || x0 + w > W || y0 + h > H)
		return;
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++)
			if (NotBlack(fb[(y0 + y) * W + x0 + x]))
			{
				if (x < bx0)
					bx0 = x;
				if (x > bx1)
					bx1 = x;
				if (y < by0)
					by0 = y;
				if (y > by1)
					by1 = y;
			}
	if (!s_fmv.valid || s_fmv.x0 != x0 || s_fmv.y0 != y0 || s_fmv.w != w || s_fmv.h != h)
	{
		s_fmv.valid = 0;
		s_fmv.x0 = x0, s_fmv.y0 = y0, s_fmv.w = w, s_fmv.h = h;
	}
	if (bx1 >= 0)
	{
		if (!s_fmv.valid)
		{
			s_fmv.bx0 = bx0, s_fmv.by0 = by0, s_fmv.bx1 = bx1, s_fmv.by1 = by1;
			s_fmv.valid = 1;
		}
		else
		{
			if (bx0 < s_fmv.bx0)
				s_fmv.bx0 = bx0;
			if (by0 < s_fmv.by0)
				s_fmv.by0 = by0;
			if (bx1 > s_fmv.bx1)
				s_fmv.bx1 = bx1;
			if (by1 > s_fmv.by1)
				s_fmv.by1 = by1;
		}
	}
	if (!s_fmv.valid)
		return;
	{
		int		  sw = s_fmv.bx1 - s_fmv.bx0 + 1, sh = s_fmv.by1 - s_fmv.by0 + 1;
		float	  scale = (float)W / (float)sw < (float)H / (float)sh ? (float)W / (float)sw : (float)H / (float)sh;
		int		  dw, dh, dx, dy;
		uint32_t* src;

		if (sw < 16 || sh < 16 || scale < 1.03f)
			return; /* already fills the screen (or is not a picture) */
		dw	= (int)((float)sw * scale + 0.5f);
		dh	= (int)((float)sh * scale + 0.5f);
		dw	= dw > W ? W : dw;
		dh	= dh > H ? H : dh;
		dx	= (W - dw) / 2;
		dy	= (H - dh) / 2;
		src = (uint32_t*)malloc((size_t)sw * (size_t)sh * sizeof(uint32_t));
		if (!src)
			return;
		for (int y = 0; y < sh; y++)
			memcpy(src + (size_t)y * sw, fb + (size_t)(y0 + s_fmv.by0 + y) * W + x0 + s_fmv.bx0,
				   (size_t)sw * sizeof(uint32_t));
		for (int i = 0; i < W * H; i++)
			fb[i] = bg;
		/* The horizontal taps and weights are the same on every row. */
		{
			int*   cx0 = (int*)malloc((size_t)dw * 2 * sizeof(int));
			float* cwx = (float*)malloc((size_t)dw * sizeof(float));

			if (!cx0 || !cwx)
			{
				free(cx0);
				free(cwx);
				free(src);
				return;
			}
			for (int x = 0; x < dw; x++)
			{
				float fx  = ((float)x + 0.5f) * (float)sw / (float)dw - 0.5f;
				int	  xa  = (int)floorf(fx), xb = xa + 1;

				cwx[x]		 = fx - (float)xa;
				xa			 = xa < 0 ? 0 : xa;
				xb			 = xb >= sw ? sw - 1 : xb;
				cx0[2 * x]	 = xa;
				cx0[2 * x + 1] = xb;
			}
			for (int y = 0; y < dh; y++)
			{
				float fy  = ((float)y + 0.5f) * (float)sh / (float)dh - 0.5f;
				int	  y0i = (int)floorf(fy), y1i = y0i + 1;
				float wy  = fy - (float)y0i;
				const uint32_t *r0, *r1;

				y0i = y0i < 0 ? 0 : y0i;
				y1i = y1i >= sh ? sh - 1 : y1i;
				r0	= src + (size_t)y0i * sw;
				r1	= src + (size_t)y1i * sw;
				for (int x = 0; x < dw; x++)
				{
					float	 wx	 = cwx[x];
					int		 x0i = cx0[2 * x], x1i = cx0[2 * x + 1];
					uint32_t out = 0xff000000u;

					for (int sft = 0; sft <= 16; sft += 8)
					{
						float a = (float)(r0[x0i] >> sft & 255), b = (float)(r0[x1i] >> sft & 255);
						float c = (float)(r1[x0i] >> sft & 255), d = (float)(r1[x1i] >> sft & 255);
						float v = (a + (b - a) * wx) * (1.0f - wy) + (c + (d - c) * wx) * wy;

						out |= (uint32_t)(v + 0.5f) << sft;
					}
					fb[(dy + y) * W + dx + x] = out;
				}
			}
			free(cx0);
			free(cwx);
		}
		free(src);
	}
}

typedef struct
{
	uint32_t* fb;
	int W, k;
} VeRepeatJob;

/* Rows are independent: each native row owns its own k output rows. */
static void VeRepeatRows(uint32_t begin, uint32_t end, void* user)
{
	const VeRepeatJob* job = user;
	int k = job->k, OW = job->W * k;

	for (uint32_t y = begin; y < end; y++)
	{
		uint32_t* row = job->fb + (size_t)y * k * OW;

		for (int x = 0; x < job->W; x++)
			for (int i = 0; i < k; i++)
				row[x * k + i] = s_nat[y * job->W + x];
		for (int i = 1; i < k; i++)
			memcpy(row + (size_t)i * OW, row, (size_t)OW * sizeof(uint32_t));
	}
}

/* Native picture -> output. The picture is repeated k x k first. Then, for
 * every pixel of the graphics engine's RGB surface that is still exactly what
 * the engine drew there (the surface word equals the value stamped by the
 * native pass) and that the picture still shows (nothing from a tile layer on
 * top), the k x k block takes the pixels the engine drew on the finer grid:
 * triangles, sprites and fills with their vertices scaled in the pipeline.
 * Subpixels the fine pass did not touch keep the repeated native pixel. */
/* BGR555 to the output's 8-bit channels, as a table: the finer grid converts a lot of pixels. */
static uint32_t s_rgb555[32768];
static int		s_rgb555Ready;

static const uint32_t* Rgb555Table(void)
{
	if (!s_rgb555Ready)
	{
		for (uint32_t c = 0; c < 32768; c++)
			s_rgb555[c] = Rgb555((uint16_t)c);
		s_rgb555Ready = 1;
	}
	return s_rgb555;
}

typedef struct
{
	uint32_t*			 fb;
	const GeShadowView*	 view;
	const uint8_t*		 src;
	int					 x0, y0, w, h, W, H, k, OW, side;
} VeFineJob;

/* Rows of the engine's surface, each owning its own k rows of output. */
static void VeFineRows(uint32_t begin, uint32_t end, void* user)
{
	const VeFineJob* j	 = user;
	const uint32_t* lut	 = Rgb555Table();
	const int		k	 = j->k;

	for (int y = (int)begin; y < (int)end && j->y0 + y < j->H; y++)
	{
		if (j->view->y + y >= 1024)
			break;
		const uint16_t* nat = j->view->nat + (size_t)(j->view->y + y) * 1024;

		for (int x = 0; x < j->w && j->x0 + x < j->W; x++)
		{
			uint32_t o = (uint32_t)((y >> 3) * 16384 + (x >> 5) * 512 + (y & 7) * 64 + (x & 31) * 2);
			uint16_t c = (uint16_t)(j->src[o] | j->src[o + 1] << 8);
			int		 sx = (j->view->x + x) * k, sy = (j->view->y + y) * k;

			if ((c & 0x8000) || j->view->x + x >= 1024 || sx + k > j->side || sy + k > j->side)
				continue;
			if (nat[j->view->x + x] != (c | 0x8000))
				continue; /* replaced since the engine drew it */
			if (s_nat[(j->y0 + y) * j->W + j->x0 + x] != lut[c & 0x7FFF])
				continue; /* covered by a tile layer */
			for (int b = 0; b < k; b++)
			{
				const uint16_t* f = j->view->px + (size_t)(sy + b) * (size_t)j->side + (size_t)sx;
				uint32_t* d		  = j->fb + (size_t)((j->y0 + y) * k + b) * (size_t)j->OW + (size_t)(j->x0 + x) * (size_t)k;

				for (int i = 0; i < k; i++)
					if (!(f[i] & 0x8000))
						d[i] = lut[f[i]];
			}
		}
	}
}

static void VeFinerGrid(HW* hw, int W, int H, int k, int OW);

static void VeOutput(HW* hw, int W, int H)
{
	int k = s_scale;
	int OW;
	uint64_t t0;

	if (k <= 1)
	{
		memcpy(hw->fb, s_nat, (size_t)W * H * sizeof(uint32_t));
		hw->scr_w = W;
		hw->scr_h = H;
		return;
	}
	OW = W * k;
	t0 = PROF_BEGIN();
	{
		VeRepeatJob job = {hw->fb, W, k};

		Threads_ParallelFor((uint32_t)H, 16, VeRepeatRows, &job);
	}
	hw->scr_w = OW;
	hw->scr_h = H * k;
	if ((hw->ve[0x100 >> 2] >> 4 & 1) && (hw->ve[0x108 >> 2] >> 2 & 1))
		VeFinerGrid(hw, W, H, k, OW);
	PROF_END(PROF_VE_OUT, t0);
}

/* The engine's surface is on screen and in its layout: what it drew on the finer grid goes in. */
static void VeFinerGrid(HW* hw, int W, int H, int k, int OW)
{
	{
		uint32_t st = hw->ve[0x130 >> 2], end = hw->ve[0x134 >> 2];
		int		 x0 = st & 0x3FF, y0 = st >> 16 & 0x3FF;
		int		 w = (end & 0x3FF) - x0 + 1, h = (end >> 16 & 0x3FF) - y0 + 1;
		GeShadowView views[3];
		int			 n = Ge_ShadowViews(hw->ve[0x160 >> 2], views), best = -1, bestHits = 0;
		size_t		 side = 1024u * (size_t)k;
		const uint8_t* src;

		if (w <= 0 || h <= 0 || n == 0)
			return;
		src = RamAt(hw, hw->ve[0x160 >> 2], (uint32_t)(((h + 7) >> 3) * 16384));
		if (!src)
			return;
		/* the displayed shadow is the one whose stamps agree with the surface */
		for (int v = 0; v < n; v++)
		{
			int hits = 0;

			for (int y = 0; y < h; y += 3)
				for (int x = 0; x < w; x += 3)
				{
					uint32_t o = (uint32_t)((y >> 3) * 16384 + (x >> 5) * 512 + (y & 7) * 64 + (x & 31) * 2);
					uint16_t c = (uint16_t)(src[o] | src[o + 1] << 8);

					if (views[v].x + x < 1024 && views[v].y + y < 1024 && !(c & 0x8000) &&
						views[v].nat[(size_t)(views[v].y + y) * 1024 + (size_t)(views[v].x + x)] == (c | 0x8000))
						hits++;
				}
			if (hits > bestHits)
			{
				bestHits = hits;
				best	 = v;
			}
		}
		if (best < 0)
			return;
		{
			VeFineJob job = {hw->fb, &views[best], src, x0, y0, w, h, W, H, k, OW, (int)side};

			Threads_ParallelFor((uint32_t)h, 8, VeFineRows, &job);
		}
	}
}

typedef struct
{
	HW* hw;
	uint32_t* fb;
	const uint8_t *yp, *up, *vp, *src, *map, *pal;
	uint32_t tbase;
	int W, H, x0, y0, w, h, cw, tiled, mapw, sx, sy, lw, lh;
} VeLayerJob;

static void VeYuvRows(uint32_t begin, uint32_t end, void* user)
{
	const VeLayerJob* j = user;

	for (int y = (int)begin; y < (int)end; y++)
		for (int x = 0; x < j->w && j->x0 + x < j->W; x++)
		{
			unsigned c = (unsigned)((y / 2) * j->cw + x / 2);

			j->fb[(j->y0 + y) * j->W + j->x0 + x] = VeYuv(j->yp[y * j->w + x], j->up[c], j->vp[c]);
		}
}

static void VeRgbRows(uint32_t begin, uint32_t end, void* user)
{
	const VeLayerJob* j = user;

	for (int y = (int)begin; y < (int)end; y++)
		for (int x = 0; x < j->w && j->x0 + x < j->W; x++)
		{
			uint32_t o = j->tiled ? (uint32_t)((y >> 3) * 16384 + (x >> 5) * 512 + (y & 7) * 64 + (x & 31) * 2)
								  : (uint32_t)(y * j->w + x) * 2;
			uint16_t c = (uint16_t)(j->src[o] | j->src[o + 1] << 8);

			if (!(c & 0x8000))
				j->fb[(j->y0 + y) * j->W + j->x0 + x] = Rgb555(c);
		}
}

/* The layer sizes are powers of two, so the wrap is a mask (also for negative
 * scroll values), and the tile fetched for a run of eight pixels is looked up once. */
static void VeTileRows(uint32_t begin, uint32_t end, void* user)
{
	const VeLayerJob* j = user;

	for (int y = (int)begin; y < (int)end; y++)
	{
		int ly			 = (int)((uint32_t)(y + j->sy) & (uint32_t)(j->lh - 1)), cached = -1;
		const uint8_t* t = NULL;

		for (int x = 0; x < j->W; x++)
		{
			int lx = (int)((uint32_t)(x + j->sx) & (uint32_t)(j->lw - 1));

			if ((lx >> 3) != cached)
			{
				const uint8_t* e8 = j->map + ((ly >> 3) * j->mapw + (lx >> 3)) * 2;
				uint32_t e		  = e8[0] | e8[1] << 8;

				cached = lx >> 3;
				t	   = RamAt(j->hw, j->tbase + e * 64, 64);
			}
			if (!t)
				continue;
			uint8_t v = t[(ly & 7) * 8 + (lx & 7)];
			if (!v)
				continue; /* palette index 0 is transparent */
			uint16_t c = (uint16_t)(j->pal[v * 2] | j->pal[v * 2 + 1] << 8);
			if (!(c & 0x8000))
				j->fb[y * j->W + x] = Rgb555(c);
		}
	}
}

static void VeRender(HW* hw)
{
	uint32_t sz = hw->ve[0x0C >> 2];
	int W = (sz & 0x3FF) + 1, H = (sz >> 16 & 0x3FF) + 1;
	if (!sz || W > VFLASH_FB_MAX_W || H > VFLASH_FB_MAX_H)
	{
		W = 320;
		H = 240;
	}
	hw->scr_w	 = W;
	hw->scr_h	 = H;
	uint32_t en	 = hw->ve[0x100 >> 2];
	uint32_t* fb = s_nat;
	uint32_t bg	 = Rgb555((uint16_t)hw->ve[0x10C >> 2]);
	for (int i = 0; i < W * H; i++)
		fb[i] = bg;

	/* The RGB surface masks the movie through its bit-15 transparency.
	 * Spider-Man keeps layer 1 enabled after movie stop and paints Opaque
	 * menus over it; active movie windows in Multisports/Scooby are clear
	 * in RGB. Drawing video last exposes stale planes over those menus. */
	for (int j = 1; j >= 0; j--)
	{
		if (!(en >> (4 + j) & 1))
			continue;
		uint32_t st = hw->ve[(0x130 + 8 * j) >> 2], end = hw->ve[(0x134 + 8 * j) >> 2];
		int x0 = st & 0x3FF, y0 = st >> 16 & 0x3FF;
		int w = (end & 0x3FF) - x0 + 1, h = (end >> 16 & 0x3FF) - y0 + 1;
		if (w <= 0 || h <= 0)
			continue;
		/* Multisports ARM109F6114 sets all three plane addresses together;
		 * the DSP DMA fills them with independently verified planar4:2:0.
		 * This layer was previously misread as packed RGB, doubling pixels. */
		if (j == 1 && !(en & 0x4000))
		{
			int cw = (w + 1) / 2, ch = (h + 1) / 2;
			const uint8_t* yp = RamAt(hw, hw->ve[0x164 >> 2], (uint32_t)(w * h));
			const uint8_t* up = RamAt(hw, hw->ve[0x168 >> 2], (uint32_t)(cw * ch));
			const uint8_t* vp = RamAt(hw, hw->ve[0x16c >> 2], (uint32_t)(cw * ch));
			if (!yp || !up || !vp)
				continue;
			{
				VeLayerJob job = {.hw = hw, .fb = fb, .yp = yp, .up = up, .vp = vp, .W = W, .x0 = x0, .y0 = y0, .w = w, .cw = cw};
				int rows	   = y0 < H ? (h < H - y0 ? h : H - y0) : 0;

				if (rows > 0)
					Threads_ParallelFor((uint32_t)rows, 16, VeYuvRows, &job);
			}
			if (s_stretch)
				VeStretchMovie(fb, W, H, x0, y0, w, h, bg);
			continue;
		}
		/* +0x108 bit 2 + j: the layer is in the graphics engine's layout, 8x8
		 * tiles on a 1024-pixel-wide surface (see ge.c), not a linear w x h. */
		int tiled = hw->ve[0x108 >> 2] >> (2 + j) & 1;
		const uint8_t* src =
			RamAt(hw, hw->ve[(0x160 >> 2) + j], tiled ? (uint32_t)(((h + 7) >> 3) * 16384) : (uint32_t)(w * h * 2));
		if (!src || w <= 0 || h <= 0)
			continue;
		{
			VeLayerJob job = {.hw = hw, .fb = fb, .src = src, .W = W, .x0 = x0, .y0 = y0, .w = w, .tiled = tiled};
			int rows	   = y0 < H ? (h < H - y0 ? h : H - y0) : 0;

			if (rows > 0)
				Threads_ParallelFor((uint32_t)rows, 16, VeRgbRows, &job);
		}
	}

	const uint8_t* pal = hw->sram; /* 0xB8000800 */
	uint32_t fmt	   = hw->ve[0x104 >> 2];
	for (int i = 0; i < 4; i++)
	{
		if (!(en >> i & 1))
			continue;
		int mapw = 16 << (fmt >> (8 * i) & 3), maph = 64;
		uint32_t mbase = hw->ve[(0x140 >> 2) + i], tbase = hw->ve[(0x150 >> 2) + i];
		const uint8_t* map = RamAt(hw, mbase, (uint32_t)(mapw * maph * 2));
		if (!map || tbase - RAM_BASE >= RAM_SIZE)
			continue;
		/* +0x110 + 4i: the layer's scroll, signed x | y << 16 - the screen
		 * shows the layer from (x, y). The menu cursor moves with it. */
		uint32_t sc = hw->ve[(0x110 >> 2) + i];
		int Sx = (int16_t)(sc & 0xFFFF), sy = (int16_t)(sc >> 16);
		int lw = mapw * 8, lh = maph * 8;
		VeLayerJob job = {.hw = hw, .fb = fb, .map = map, .pal = pal, .tbase = tbase, .W = W, .mapw = mapw,
						  .sx = Sx, .sy = sy, .lw = lw, .lh = lh};

		Threads_ParallelFor((uint32_t)H, 16, VeTileRows, &job);
	}
	VeOutput(hw, W, H);
}

static void LcdIntCheck(HW* hw);

static void LcdPoll(HW* hw)
{
	if (hw->lcd_busy && Hw_Us(hw) >= hw->lcd_done_us)
	{
		hw->lcd_busy	   = 0;
		hw->lcd[0x14 >> 2] = 0xFD08;
		hw->touch++; /* a register the CPU may be polling changed */
		LcdIntCheck(hw);
	}
}

static void VeVblank(HW* hw)
{
	{
		uint64_t t0 = PROF_BEGIN();
		VeRender(hw);
		PROF_END(PROF_VE, t0);
	}
	hw->vblanks++;
	hw->ve[0] |= 2;
	hw->touch++; /* a register the CPU may be polling changed */
	VeIntCheck(hw);
}

/* ---------------------------------------------------------------- physical Bus */

static uint32_t MmioRd(HW* hw, uint32_t pa, int size)
{
	/* Reading the video engine's or the display block's registers changes nothing, and what they
	 * hold changes only on a store or at the events that bump touch themselves (VeVblank,
	 * LcdPoll). So a loop that only polls them (wait for the vertical blank, wait for the list to
	 * end) is still seen as idle by FastIdle and its slices are passed over. Every other device
	 * read counts as a device access. */
	if (pa >> 16 != 0xB800 && pa >> 16 != 0xA800)
		hw->touch++;
	if (hw->hist_on && (!hw->hist_page || pa >> 16 == hw->hist_page))
		HistNote(hw, pa, 0);
	if (pa >> 23 == 0x140) /* 0xA0000000, 8 MB */
		return XflashRead(hw, pa);
	switch (pa >> 16)
	{
		case 0x9000:
		case 0x900D:
			return GpioRead(hw, pa);
		case 0x9002:
		case 0x9003:
			return UartRead(hw, pa);
		case 0x9008:
			return hw->ssp[(pa & 0x3F) >> 2];
		case 0x9001:
		case 0x900C:
			return TimerRead(hw, pa);
		case 0x9009:
			return RtcRead(hw, pa);
		case 0x900A:
			return MiscRead(hw, pa);
		case 0x900B:
			return PmuRead(hw, pa);
		case 0xDC00:
			return IcRead(hw, pa);
		case 0xC400:
			return SerRead(hw, pa);
		case 0xA100:
			return SpiRead(hw, pa);
		case 0xA800:
			return LcdRead(hw, pa);
		case 0xB800:
			return VeRead(hw, pa);
		case 0xA400:
			return MathuRead(hw, pa);
		case 0xBC00:
			return DmacRead(hw, pa);
		case 0xC000:
			return ZevioDsp_DmaRead(&hw->zsp, pa & 0xFFFF);
		case 0xB000:
			return Midi_Read(&hw->midi, pa & 0xFFFF);
	}
	Unmodelled(hw, pa, 0, size, 0);
	return 0;
}

static void MmioWr(HW* hw, uint32_t pa, uint32_t v, int size)
{
	if (hw->hist_on && (!hw->hist_page || pa >> 16 == hw->hist_page))
		HistNote(hw, pa, 1);
	switch (pa >> 16)
	{
		case 0x8FFF:
			return; /* SDRAM controller: timings, nothing to model */
		case 0x9002:
		case 0x9003:
			UartWrite(hw, pa, v);
			return;
		case 0x9008:
			hw->ssp[(pa & 0x3F) >> 2] = v;
			return;
		case 0x9000:
		case 0x900D:
			GpioWrite(hw, pa, v);
			return;
		case 0x9001:
		case 0x900C:
			TimerWrite(hw, pa, v);
			return;
		case 0x9009:
			RtcWrite(hw, pa, v);
			return;
		case 0x900A:
			MiscWrite(hw, pa, v);
			return;
		case 0x900B:
			PmuWrite(hw, pa, v);
			return;
		case 0xDC00:
			IcWrite(hw, pa, v);
			return;
		case 0xC400:
			SerWrite(hw, pa, v);
			return;
		case 0xA100:
			SpiWrite(hw, pa, v);
			return;
		case 0xA800:
			LcdWrite(hw, pa, v);
			return;
		case 0xB800:
			VeWrite(hw, pa, v);
			return;
		case 0xA400:
			MathuWrite(hw, pa, v);
			return;
		case 0xBC00:
			DmacWrite(hw, pa, v);
			return;
		case 0xC000:
			ZevioDsp_DmaWrite(&hw->zsp, pa & 0xFFFF, v);
			return;
		case 0xB000:
			Midi_Write(&hw->midi, pa & 0xFFFF, v, hw->cpu->r[15] - (hw->cpu->thumb ? 4 : 8));
			return;
	}
	Unmodelled(hw, pa, 1, size, v);
}

static inline uint8_t* MemPtr(HW* hw, uint32_t pa, int wr)
{
	if (pa - RAM_BASE < RAM_SIZE)
		return hw->ram + (pa - RAM_BASE);
	if (pa - SRAM_BASE < SRAM_SIZE)
		return hw->sram + (pa - SRAM_BASE);
	if (pa - MBOX_BASE < MBOX_SIZE)
		return hw->mbox + (pa - MBOX_BASE);
	if (!wr && pa < hw->rom_size)
		return (uint8_t*)hw->rom + pa;
	return NULL;
}

static uint32_t PhysRd32(HW* hw, uint32_t pa)
{
	uint8_t* p = MemPtr(hw, pa, 0);
	if (p)
	{
		uint32_t v;
		memcpy(&v, p, 4);
		return v;
	}
	return MmioRd(hw, pa, 32);
}

/* ---------------------------------------------------------------- MMU */

/* Two-level ARMv5 page-table Walk. Sets *fault on a translation fault;
 * permissions and domains are not checked yet. *small is set for a 1 KB
 * tiny page, which the 4 KB TLB cannot hold. */
static void TlbFlush(HW* hw);

/* A page first seen holding a table may still have write pointers cached. */
/* A page holding a table also holds other things (the game keeps its tables next to its data), and
 * every store into it used to drop all cached translations: SpongeBob's FMV did that ~180 times a
 * frame, and each drop makes the code cache re-check every block. A store now only counts when it
 * lands on a 64-byte line a Walk has read; the map is not part of HW (whose layout is the saved
 * state's version) and a loaded state starts with it empty, which is safe because its TLB is flushed
 * and every translation made afterwards sets its lines again. */
#define PT_LINE_SHIFT 6
static uint8_t s_ptLine[RAM_SIZE >> PT_LINE_SHIFT];

static uint32_t PtRead(HW* hw, uint32_t pa)
{
	if (pa - RAM_BASE < RAM_SIZE)
	{
		s_ptLine[(pa - RAM_BASE) >> PT_LINE_SHIFT] = 1;
		if (!hw->pt_page[(pa - RAM_BASE) >> 12])
		{
			hw->pt_page[(pa - RAM_BASE) >> 12] = 1;
			TlbFlush(hw);
		}
	}
	return PhysRd32(hw, pa);
}

static uint32_t Walk(HW* hw, uint32_t va, int* fault, int* small)
{
	CP15* cp = &hw->cpu->cp15;
	*fault	 = 0;
	*small	 = 0;
	if (!cp->mmu_enabled)
		return va;
	uint32_t l1 = PtRead(hw, (cp->ttb & 0xFFFFC000u) | ((va >> 20) << 2));
	uint32_t l2 = 0;
	switch (l1 & 3)
	{
		case 2:
			return (l1 & 0xFFF00000u) | (va & 0x000FFFFFu);
		case 1:
			l2 = PtRead(hw, (l1 & 0xFFFFFC00u) | (((va >> 12) & 0xFF) << 2));
			break;
		case 3:
			l2 = PtRead(hw, (l1 & 0xFFFFF000u) | (((va >> 10) & 0x3FF) << 2));
			break;
	}
	switch ((l1 & 3) ? (l2 & 3) : 0)
	{
		case 1:
			return (l2 & 0xFFFF0000u) | (va & 0xFFFFu);
		case 2:
			return (l2 & 0xFFFFF000u) | (va & 0xFFFu);
		case 3:
			*small = 1;
			return (l2 & 0xFFFFFC00u) | (va & 0x3FFu);
	}
	*fault = 1;
	if (hw->fault_log < 20)
	{
		hw->fault_log++;
		TRACE(TRACE_HW, "[HW] translation fault VA=%08X PC=%08X\n", va, hw->cpu->r[15]);
	}
	return 0;
}

/* Also moves CP15's generation on, which drops the CPU's fetch page. */
/* Slots filled since the last flush (kept out of HW: its layout is part of the saved-state version). */
static uint16_t s_tlbUsed[TLB_SIZE];
static uint32_t s_tlbN;

static void TlbFlush(HW* hw)
{
	/* The game invalidates its TLB hundreds of times a frame while only a few dozen slots are
	 * ever in use: clearing the whole 96 KB table each time was measurable. */
	if (s_tlbN <= TLB_SIZE / 8)
		for (uint32_t k = 0; k < s_tlbN; k++)
			memset(&hw->tlb[s_tlbUsed[k]], 0, sizeof hw->tlb[0]);
	else
		memset(hw->tlb, 0, sizeof hw->tlb);
	s_tlbN	= 0;
	hw->tlb_gen = ++hw->cpu->cp15.tlb_gen;
}

/* A whole 4 KB physical page of plain memory, or NULL. The video engine's
 * palette RAM shares its page with registers, so it stays on the slow path. */
static uint8_t* PagePtr(HW* hw, uint32_t pa, int wr)
{
	if (pa - RAM_BASE < RAM_SIZE)
		return hw->ram + (pa - RAM_BASE);
	if (pa - MBOX_BASE < MBOX_SIZE)
		return hw->mbox + (pa - MBOX_BASE);
	/* written so that a page at the very top of the address space cannot wrap round */
	if (!wr && pa < hw->rom_size && hw->rom_size - pa >= 0x1000)
		return (uint8_t*)hw->rom + pa;
	return NULL;
}

/* The entry for va's page, filled by a Walk on a miss; NULL on a fault (or
 * a tiny page, with the address in *pa for the caller to use once). The
 * debugging watches (VFLASH_WATCH / RWATCH) keep host pointers out, so
 * every access still reaches them; page-table pages get no write pointer,
 * so a store to one comes through hw_write* and flushes. */
static uint32_t rwatch_len;
static inline int TlbGet(HW* hw, uint32_t va, uint32_t* pa)
{
	if (hw->tlb_gen != hw->cpu->cp15.tlb_gen)
		TlbFlush(hw);
	uint32_t i = va >> 12 & (TLB_SIZE - 1), tag = (va & ~0xFFFu) | 1;
	if (hw->tlb[i].tag == tag)
	{
		*pa = hw->tlb[i].pa | (va & 0xFFF);
		return 1;
	}
	int f, small;
	uint32_t p = Walk(hw, va, &f, &small);
	if (f)
		return 0;
	*pa = p;
	if (small)
		return 1;
	if (!hw->tlb[i].tag)
		s_tlbUsed[s_tlbN++] = (uint16_t)i;
	hw->tlb[i].tag = tag;
	hw->tlb[i].pa  = p & ~0xFFFu;
	uint32_t pg	   = p & ~0xFFFu;
	hw->tlb[i].rd  = rwatch_len ? NULL : PagePtr(hw, pg, 0);
	hw->tlb[i].wr  = hw->watch_len ? NULL : PagePtr(hw, pg, 1);
	if (hw->tlb[i].wr && pg - RAM_BASE < RAM_SIZE && hw->pt_page[(pg - RAM_BASE) >> 12])
		hw->tlb[i].wr = NULL;
	return 1;
}

/* The CPU's instruction-fetch page (arm9.h mem_page). */
static const uint8_t* Hw_MemPage(void* ctx, uint32_t va)
{
	HW* hw = ctx;
	uint32_t pa;
	if (!TlbGet(hw, va, &pa))
		return NULL;
	uint32_t i = va >> 12 & (TLB_SIZE - 1);
	return hw->tlb[i].tag == ((va & ~0xFFFu) | 1) ? hw->tlb[i].rd : NULL;
}

/* Slow-path stores check this: a CPU write into memory a Walk has read
 * (a page table) drops every cached translation. */
static inline void PtStore(HW* hw, uint32_t pa)
{
	if (pa - RAM_BASE < RAM_SIZE && hw->pt_page[(pa - RAM_BASE) >> 12] && s_ptLine[(pa - RAM_BASE) >> PT_LINE_SHIFT])
	{
		/* the table words of this line are about to change; the TLB is emptied, so none is in use */
		memset(&s_ptLine[(pa - RAM_BASE) >> PT_LINE_SHIFT], 0, 1);
		TlbFlush(hw);
	}
}

/* The core masks 32-bit addresses and rotates unaligned loads itself; the Bus
 * moves naturally aligned units. */
/* VFLASH_WATCH=<addr>,<len>: report writes to a physical range (first 200). */
static void WatchHit(HW* hw, uint32_t pa, uint32_t v, int size)
{
	static int n;
	if (n++ < 200)
		TRACE(TRACE_HW, "[WATCH] write%d %08X = %08X PC=%08X LR=%08X frame %lu\n", size, pa, v, hw->cpu->r[15],
			  hw->cpu->r[14], (unsigned long)hw->frame);
}

/* VFLASH_RWATCH=<addr>,<len>[,<from frame>]: report each distinct PC that
 * reads a physical range (first 64 PCs). */
static uint32_t rwatch_lo;
static uint64_t rwatch_from;
static void RwatchHit(HW* hw, uint32_t pa, int size)
{
	static uint32_t seen[64];
	static int n;
	if (hw->frame < rwatch_from)
		return;
	uint32_t pc = hw->cpu->r[15];
	for (int i = 0; i < n; i++)
		if (seen[i] == pc)
			return;
	if (n >= 64)
		return;
	seen[n++] = pc;
	TRACE(TRACE_HW, "[RWATCH] read%d %08X PC=%08X LR=%08X frame %lu\n", size, pa, pc, hw->cpu->r[14],
		  (unsigned long)hw->frame);
}
#define RWATCH(pa, size)                                                                                               \
	if (rwatch_len && (pa) - rwatch_lo < rwatch_len)                                                                   \
	RwatchHit(hw, pa, size)

#define TLB_FAST(va, ptr)                                                                                              \
	(hw->tlb_gen == hw->cpu->cp15.tlb_gen && hw->tlb[(va) >> 12 & (TLB_SIZE - 1)].tag == (((va) & ~0xFFFu) | 1) &&     \
	 hw->tlb[(va) >> 12 & (TLB_SIZE - 1)].ptr)
#define TLB_HOST(va, ptr) (hw->tlb[(va) >> 12 & (TLB_SIZE - 1)].ptr + ((va) & 0xFFF))

uint32_t Hw_Read32(void* ctx, uint32_t va)
{
	HW* hw = ctx;
	uint32_t pa, v;
	va &= ~3u;
	if (TLB_FAST(va, rd))
	{
		memcpy(&v, TLB_HOST(va, rd), 4);
		return v;
	}
	if (!TlbGet(hw, va, &pa))
		return 0;
	RWATCH(pa, 32);
	return PhysRd32(hw, pa);
}

uint16_t Hw_Read16(void* ctx, uint32_t va)
{
	HW* hw = ctx;
	uint32_t pa;
	uint16_t v;
	va &= ~1u;
	if (TLB_FAST(va, rd))
	{
		memcpy(&v, TLB_HOST(va, rd), 2);
		return v;
	}
	if (!TlbGet(hw, va, &pa))
		return 0;
	RWATCH(pa, 16);
	uint8_t* p = MemPtr(hw, pa, 0);
	if (p)
	{
		memcpy(&v, p, 2);
		return v;
	}
	return (uint16_t)(MmioRd(hw, pa & ~3u, 16) >> ((pa & 2) * 8));
}

uint8_t Hw_Read8(void* ctx, uint32_t va)
{
	HW* hw = ctx;
	uint32_t pa;
	if (TLB_FAST(va, rd))
		return *TLB_HOST(va, rd);
	if (!TlbGet(hw, va, &pa))
		return 0;
	RWATCH(pa, 8);
	uint8_t* p = MemPtr(hw, pa, 0);
	if (p)
		return *p;
	return (uint8_t)(MmioRd(hw, pa & ~3u, 8) >> ((pa & 3) * 8));
}

const uint8_t* Hw_Ram(HW* hw, uint32_t* size)
{
	*size = RAM_SIZE;
	return (hw->ram);
}

void Hw_RamPoke(HW* hw, uint32_t offset, const void* data, uint32_t length)
{
	if (offset >= RAM_SIZE || length > RAM_SIZE - offset)
		return;
	hw->touch++;
	memcpy(hw->ram + offset, data, length);
	for (uint32_t i = 0; i < length; i += 4)
		PtStore(hw, RAM_BASE + offset + i);
}

void Hw_Write32(void* ctx, uint32_t va, uint32_t v)
{
	HW* hw = ctx;
	uint32_t pa;
	hw->touch++;
	va &= ~3u;
	if (TLB_FAST(va, wr))
	{
		memcpy(TLB_HOST(va, wr), &v, 4);
		return;
	}
	if (!TlbGet(hw, va, &pa))
		return;
	if (hw->watch_len && pa - hw->watch_lo < hw->watch_len)
		WatchHit(hw, pa, v, 32);
	uint8_t* p = MemPtr(hw, pa, 1);
	if (p)
	{
		memcpy(p, &v, 4);
		PtStore(hw, pa);
		return;
	}
	MmioWr(hw, pa, v, 32);
}

void Hw_Write16(void* ctx, uint32_t va, uint16_t v)
{
	HW* hw = ctx;
	uint32_t pa;
	hw->touch++;
	va &= ~1u;
	if (TLB_FAST(va, wr))
	{
		memcpy(TLB_HOST(va, wr), &v, 2);
		return;
	}
	if (!TlbGet(hw, va, &pa))
		return;
	if (hw->watch_len && pa - hw->watch_lo < hw->watch_len)
		WatchHit(hw, pa, v, 16);
	uint8_t* p = MemPtr(hw, pa, 1);
	if (p)
	{
		memcpy(p, &v, 2);
		PtStore(hw, pa);
		return;
	}
	MmioWr(hw, pa & ~3u, (uint32_t)v * 0x00010001u, 16);
}

void Hw_Write8(void* ctx, uint32_t va, uint8_t v)
{
	HW* hw = ctx;
	uint32_t pa;
	hw->touch++;
	if (TLB_FAST(va, wr))
	{
		*TLB_HOST(va, wr) = v;
		return;
	}
	if (!TlbGet(hw, va, &pa))
		return;
	if (hw->watch_len && pa - hw->watch_lo < hw->watch_len)
		WatchHit(hw, pa, v, 8);
	uint8_t* p = MemPtr(hw, pa, 1);
	if (p)
	{
		*p = v;
		PtStore(hw, pa);
		return;
	}
	MmioWr(hw, pa & ~3u, (uint32_t)v * 0x01010101u, 8);
}

/* ---------------------------------------------------------------- machine */

HW* Hw_Create(ARM9* cpu, const uint8_t* rom, uint32_t rom_size, struct CDROM* cd, uint32_t* framebuf)
{
	HW* hw		 = calloc(1, sizeof(HW));
	hw->rtc_boot = ENVC("VFLASH_RTC") ? (time_t)strtoll(ENVC("VFLASH_RTC"), NULL, 10) : time(NULL);
	hw->cpu		 = cpu;
	hw->rom		 = rom;
	hw->rom_size = rom_size;
	hw->ram		 = calloc(1, RAM_SIZE);
	ZevioDsp_Init(&hw->zsp, hw->ram, RAM_BASE, RAM_SIZE);
	Prof_Init();
	hw->cd	  = cd;
	hw->fb	  = framebuf;
	hw->scr_w = 320;
	hw->scr_h = 240;
	memset(hw->sf, 0xFF, sizeof hw->sf);

	DevicesReset(hw);
	hw->pmu.clocks = hw->pmu.clocks_load = 0x141002;
	PmuSetClocks(hw);

	cpu->mem_ctx	 = hw;
	cpu->mem_read32	 = Hw_Read32;
	cpu->mem_read16	 = Hw_Read16;
	cpu->mem_read8	 = Hw_Read8;
	cpu->mem_write32 = Hw_Write32;
	cpu->mem_write16 = Hw_Write16;
	cpu->mem_write8	 = Hw_Write8;
	cpu->mem_page	 = Hw_MemPage;
	Arm9_Reset(cpu);
	memset(framebuf, 0, 320 * 240 * 4);
	{
		if (ENVC("VFLASH_TRACEFROM"))
			hw->trace_from = strtoull(ENVC("VFLASH_TRACEFROM"), NULL, 0);
		if (ENVC("VFLASH_WATCH"))
		{
			char* e;
			hw->watch_lo  = (uint32_t)strtoul(ENVC("VFLASH_WATCH"), &e, 16);
			hw->watch_len = *e == 0x2C ? (uint32_t)strtoul(e + 1, NULL, 0) : 4;
		}
		if (ENVC("VFLASH_PUTS"))
		{
			char* e;
			hw->puts_pc	 = (uint32_t)strtoul(ENVC("VFLASH_PUTS"), &e, 16);
			hw->puts_reg = *e == 0x2C ? atoi(e + 1) & 15 : 0; /* ",<reg>" of the string */
		}
		if (ENVC("VFLASH_RWATCH"))
		{
			unsigned long lo = 0, len = 0, from = 0;
			sscanf(ENVC("VFLASH_RWATCH"), "%lx,%lx,%lu", &lo, &len, &from);
			rwatch_lo	= (uint32_t)lo;
			rwatch_len	= (uint32_t)len;
			rwatch_from = from;
		}
		const char* t = ENVC("VFLASH_TRACEPC");
		if (t)
		{
			char* e = (char*)t;
			while (hw->ntrace < 16)
			{
				hw->trace_pc[hw->ntrace++] = (uint32_t)strtoul(e, &e, 16);
				if (*e != ':')
					break;
				e++;
			}
			const char* comma = strchr(t, ',');
			hw->trace_left	  = comma ? atoi(comma + 1) : 20;
		}
	}
	TRACE(TRACE_HW, "[HW] Booting the ROM at 0\n");
	return hw;
}

void Hw_Destroy(HW* hw)
{
	if (!hw)
		return;
	free(hw->ram);
	free(hw->mc);
	free(hw);
}

/* Turn CPU cycles into timer-clock ticks, carrying the remainder. */
static void TimersRun(HW* hw, uint64_t cycles)
{
	ZevioDsp_Run(&hw->zsp, cycles);
	IntSet(hw, 17, (hw->zsp.control[0x118 / 4] & 1) && (hw->zsp.control[0x104 / 4] & 1));
	IntSet(hw, 18, (hw->zsp.control[0x118 / 4] & 2) && (hw->zsp.control[0x110 / 4] & 1));
	hw->audio_acc += cycles * 44100;
	while (hw->audio_acc >= hw->cpu_hz)
	{
		uint64_t frames = hw->audio_acc / hw->cpu_hz;
		if (frames > 256)
			frames = 256;
		int16_t samples[512];
		Midi_Render(&hw->midi, samples, (unsigned)frames);
		if (hw->audio_push)
			hw->audio_push(hw->audio_ctx, samples, (uint32_t)frames * 2);
		hw->audio_acc -= frames * hw->cpu_hz;
	}
	hw->timer_acc += cycles * hw->timer_hz;
	uint64_t ticks = hw->timer_acc / hw->cpu_hz;
	hw->timer_acc -= ticks * hw->cpu_hz;
	while (ticks)
	{
		int n = ticks > 0x10000 ? 0x10000 : (int)ticks;
		TimerAdvance(hw, 0, n);
		TimerAdvance(hw, 1, n);
		ticks -= n;
	}
}

static void CheckIrq(HW* hw)
{
	ARM9* c = hw->cpu;
	if (hw->ic.line[1] && !(c->cpsr & ARM9_FLAG_F))
	{
		Arm9_Fiq(c);
		return;
	}
	if (hw->ic.line[0] && !(c->cpsr & ARM9_FLAG_I))
	{
		int l = IcCurrent(hw, 0);
		if (l >= 0)
			hw->irq_by_line[l]++;
		Arm9_Irq(c);
		hw->irqs++;
	}
}

/* ---------------------------------------------------------------- debugger */

static int IsTraced(HW* hw, uint32_t pc)
{
	for (int i = 0; i < hw->ntrace; i++)
		if (hw->trace_pc[i] == pc)
			return 1;
	return 0;
}

static int AtBp(HW* hw, uint32_t pc)
{
	for (int i = 0; i < 16; i++)
		if (hw->bp[i] == pc && hw->bp[i])
			return 1;
	return 0;
}

void Hw_BpSet(HW* hw, uint32_t addr)
{
	for (int i = 0; i < 16; i++)
		if (hw->bp[i] == addr)
			return;
	for (int i = 0; i < 16; i++)
		if (!hw->bp[i])
		{
			hw->bp[i] = addr;
			hw->nbp++;
			return;
		}
	TRACE(TRACE_HW, "[DBG] No free breakpoint slots\n");
}

void Hw_BpClear(HW* hw, uint32_t addr)
{
	for (int i = 0; i < 16; i++)
		if (hw->bp[i] == addr && addr)
		{
			hw->bp[i] = 0;
			hw->nbp--;
		}
}

void Hw_BpClearAll(HW* hw)
{
	memset(hw->bp, 0, sizeof hw->bp);
	hw->nbp = 0;
}
/* The physical address va maps to, or 0 when the MMU has no mapping for it. */
uint32_t Hw_Translate(HW* hw, uint32_t va)
{
	int fault = 0, small = 0;
	uint32_t pa = Walk(hw, va, &fault, &small);
	return fault ? 0 : pa;
}

int Hw_BpHit(HW* hw)
{
	return hw->bp_hit;
}

uint32_t Hw_BpList(HW* hw, uint32_t* out, int maxn)
{
	int n = 0;
	for (int i = 0; i < 16 && n < maxn; i++)
		if (hw->bp[i])
			out[n++] = hw->bp[i];
	return (uint32_t)n;
}

int Hw_Step(HW* hw)
{
	ARM9* c			= hw->cpu;
	uint64_t before = c->cycles;
	Arm9_Step(c);
	CheckIrq(hw);
	TimersRun(hw, c->cycles - before);
	CdTick(hw);
	hw->bp_hit = hw->nbp && AtBp(hw, c->r[15]);
	return (int)(c->cycles - before);
}

/* ---------------------------------------------------------------- frame */

/* VFLASH_PROFILE=<from>,<to>: sample the PC every 256 cycles over a frame
 * range and print the 40 (VFLASH_PROFILE_N) hottest addresses at the end of it. */
static void ProfNote(HW* hw, uint32_t pc)
{
	uint32_t h = (pc * 2654435761u) >> 20;
	for (int k = 0; k < 4096; k++, h = (h + 1) & 4095)
	{
		if (hw->prof[h].n && hw->prof[h].pc == pc)
		{
			hw->prof[h].n++;
			return;
		}
		if (!hw->prof[h].n)
		{
			hw->prof[h].pc = pc;
			hw->prof[h].n  = 1;
			return;
		}
	}
}

static int ProfCmp(const void* a, const void* b)
{
	const uint32_t *x = a, *y = b;
	return x[1] < y[1] ? 1 : x[1] > y[1] ? -1 : 0;
}

static void ProfFrame(HW* hw)
{
	const char* p	= ENVC("VFLASH_PROFILE");
	unsigned long a = 0, b = 0;
	if (!p || sscanf(p, "%lu,%lu", &a, &b) != 2)
		return;
	hw->prof_on = hw->frame >= a && hw->frame < b;
	if (hw->frame == b)
	{
		qsort(hw->prof, 4096, sizeof hw->prof[0], ProfCmp);
		int top = ENVC("VFLASH_PROFILE_N") ? atoi(ENVC("VFLASH_PROFILE_N")) : 40;
		for (int i = 0; i < top && i < 4096 && hw->prof[i].n; i++)
			TRACE(TRACE_HW, "[PROF] %8u %08X\n", hw->prof[i].n, hw->prof[i].pc);
	}
}

/* ---------------------------------------------------------------- idle skip */

/* µMORE's idle task: the lowest-priority task spins on a counter nobody
 * reads until an interrupt makes another task ready. Both kernels have one -
 * the ROM's (-O0, counters on the stack, 0x10010994) and the game kernels'
 * (register only, 0x109E4BBC in Dingo Rallye). The loops are position
 * independent, so they are recognised by their words wherever they sit. */
static const uint32_t idle_rom[]  = {0xE3A03000, 0xE5CD3007, 0xE3A03000, 0xE58D3000, 0xE59D3000,
									 0xE35300FE, 0x9A000000, 0xEAFFFFF7, 0xE5DD3007, 0xE2833001,
									 0xE5CD3007, 0xE59D3000, 0xE2833001, 0xE58D3000, 0xEAFFFFF4};
static const uint32_t idle_game[] = {0xE3A03000, 0xE2833001, 0xE35300FE, 0x9AFFFFFC, 0xEAFFFFFA};
static const struct
{
	const uint32_t* w;
	int n;
} idle_sig[] = {{idle_rom, 15}, {idle_game, 5}};

static int InIdleLoop(HW* hw, uint32_t pc)
{
	uint32_t w = Hw_Read32(hw, pc);
	for (unsigned k = 0; k < sizeof idle_sig / sizeof idle_sig[0]; k++)
		for (int i = 0; i < idle_sig[k].n; i++)
		{
			if (idle_sig[k].w[i] != w)
				continue;
			if (pc < 4u * (uint32_t)i || pc - 4u * (uint32_t)i > 0xFFFFFFFFu - 4u * (uint32_t)idle_sig[k].n)
				continue;
			uint32_t base = pc - 4u * (uint32_t)i;
			int j		  = 0;
			while (j < idle_sig[k].n && Hw_Read32(hw, base + 4u * (uint32_t)j) == idle_sig[k].w[j])
				j++;
			if (j == idle_sig[k].n)
				return 1;
		}
	return 0;
}

/* A slice of the idle loop can be passed over rather than Run: interrupt
 * sources only change between slices (timers, CD and display Run there) or
 * on a device access, which the loop never makes, so with nothing pending
 * now the CPU would spin through the whole slice. Only its private counters
 * differ. VFLASH_NOIDLE=1 runs it instruction by instruction instead. */
static int IdleSkippable(HW* hw)
{
	ARM9* c		   = hw->cpu;
	static int off = -1;
	if (off < 0)
		off = ENVC("VFLASH_NOIDLE") != NULL;
	if (off || hw->nbp || hw->trace_left || hw->puts_pc || (c->cpsr & ARM9_FLAG_T))
		return 0;
	if (hw->ic.line[1] && !(c->cpsr & ARM9_FLAG_F))
		return 0;
	if (hw->ic.line[0] && !(c->cpsr & ARM9_FLAG_I))
		return 0;
	return InIdleLoop(hw, c->r[15]);
}

/* Generic busy-wait detection (the "fast path"). The machine is deterministic
 * between slice boundaries, so a slice that starts in a state already seen at
 * an earlier boundary, with no store or device access in between, can only
 * reproduce that state: it is passed over instead of run. Every IDLE_MAX_SKIP
 * slices one runs for real so a change made behind the CPU's back (DMA, the
 * GE) still ends the wait promptly. Loops that store or poll devices never
 * qualify, so they run exactly as before. */
static int IrqQuiet(HW* hw)
{
	ARM9* c = hw->cpu;
	if (hw->ic.line[1] && !(c->cpsr & ARM9_FLAG_F))
		return 0;
	if (hw->ic.line[0] && !(c->cpsr & ARM9_FLAG_I))
		return 0;
	return 1;
}

static int FastIdle(HW* hw)
{
	ARM9* c = hw->cpu;
	if (!hw->fastpath || hw->nbp || hw->trace_left || hw->puts_pc || !IrqQuiet(hw))
	{
		hw->idle_run = 0;
		return 0;
	}
	for (int i = 0; i < IDLE_HISTORY; i++)
	{
		struct IdleSnap* s = &hw->idle_hist[i];
		if (!s->valid || s->touch != hw->touch || s->pc != c->r[15] || s->cpsr != c->cpsr)
			continue;
		if (memcmp(s->r, c->r, sizeof s->r) != 0)
			continue;
		if (hw->idle_run < IDLE_MAX_SKIP)
		{
			hw->idle_run++;
			return 1;
		}
		hw->idle_run = 0;
		return 0;
	}
	hw->idle_run	   = 0;
	struct IdleSnap* s = &hw->idle_hist[hw->idle_head++ % IDLE_HISTORY];
	s->valid		   = 1;
	s->pc			   = c->r[15];
	s->cpsr			   = c->cpsr;
	s->touch		   = hw->touch;
	memcpy(s->r, c->r, sizeof s->r);
	return 0;
}

/* Tells the recompiler where the TLB is, so translated loads and stores can
 * serve the pages it already holds without calling back in. */
static void JitMemView(HW* hw)
{
	const uint32_t base = (uint32_t)offsetof(HW, tlb[0]);
	ArmJitMemView v		= {hw->tlb,
						   TLB_SIZE,
						   (uint32_t)sizeof hw->tlb[0],
						   (uint32_t)offsetof(HW, tlb[0].tag) - base,
						   (uint32_t)offsetof(HW, tlb[0].rd) - base,
						   (uint32_t)offsetof(HW, tlb[0].wr) - base,
						   &hw->tlb_gen,
						   &hw->touch};

	ArmJit_SetMemView(&v);
}

void Hw_SetFastPath(HW* hw, int enabled)
{
	hw->fastpath = enabled != 0;
	memset(hw->idle_hist, 0, sizeof hw->idle_hist);
	hw->idle_run = 0;
}

/* ---------------------------------------------------------------- Run control */

/* VFLASH_EXIT=<frame> ends a (headless) Run cleanly after that frame. */
static void ExitHook(HW* hw)
{
	const char* cl = ENVC("VFLASH_CDLOG");
	cdsp_log	   = cl && hw->frame >= strtoull(cl, NULL, 10);
	const char* s  = ENVC("VFLASH_EXIT");
	if (s && hw->frame >= strtoull(s, NULL, 10))
	{
		TRACE(TRACE_HW, "[HW] exit at frame %lu\n", (unsigned long)hw->frame);
		exit(0);
	}
}

static void IrqThunk(void* ctx)
{
	CheckIrq((HW*)ctx);
}

void Hw_RunFrame(HW* hw)
{
	ARM9* c = hw->cpu;
	Ge_CaptureFrameStart();
	ExitHook(hw);
	PadFrame(hw);
	ProfFrame(hw);
	uint64_t end = c->cycles + hw->cpu_hz / 60;
	int first	 = 1;
	hw->bp_hit	 = 0;
	while (c->cycles < end)
	{
		uint64_t start = c->cycles, stop = start + 256;
		if (IdleSkippable(hw) || FastIdle(hw))
		{
			c->cycles = stop;
			hw->idle_slices++;
			first = 0;
		}
		/* Nothing to watch: no breakpoint, trace point or PUTS hook, so the
		 * slice runs in the lean loop (jit.c) that only looks at the interrupt
		 * line. Same instructions, same order. */
		if (!hw->nbp && !hw->puts_pc && !hw->trace_left)
		{
			uint64_t t0 = PROF_BEGIN();
			if (hw->fastpath)
			{
				JitMemView(hw);
				ArmJit_Run(c, stop, hw->ic.line, IrqThunk, hw);
			}
			else
				Jit_RunLean(c, stop, hw->ic.line, IrqThunk, hw);
			PROF_END(PROF_ARM, t0);
			first = 0;
		}
		uint64_t armT0 = PROF_BEGIN();
		while (c->cycles < stop)
		{
			/* A breakpoint ends the frame early; the one resumed from is not
			 * hit again on its first instruction. */
			if (hw->nbp && !first && AtBp(hw, c->r[15]))
			{
				hw->bp_hit = 1;
				TimersRun(hw, c->cycles - start);
				return;
			}
			first = 0;
			if (hw->puts_pc && c->r[15] == hw->puts_pc)
			{
				char buf[256];
				int k;
				int sr = hw->puts_reg;
				for (k = 0; k < 255 && (buf[k] = (char)Hw_Read8(hw, c->r[sr] + k)); k++)
					if (buf[k] == 10 || buf[k] == 13)
						buf[k] = 32;
				buf[k] = 0;
				TRACE(TRACE_HW, "[PUTS] f%lu %s  (next args %d %d %d, LR=%08X)\n", (unsigned long)hw->frame, buf,
					  (int)c->r[(sr + 1) & 15], (int)c->r[(sr + 2) & 15], (int)c->r[(sr + 3) & 15], c->r[14]);
			}
			if (hw->trace_left && IsTraced(hw, c->r[15]) && hw->frame >= hw->trace_from)
			{
				hw->trace_left--;
				TRACE(TRACE_HW,
					  "[TRACE] %08X R0=%08X R1=%08X R2=%08X R3=%08X R4=%08X R5=%08X R6=%08X "
					  "R7=%08X R8=%08X R12=%08X SP=%08X LR=%08X CPSR=%08X t=%lluus\n",
					  c->r[15], c->r[0], c->r[1], c->r[2], c->r[3], c->r[4], c->r[5], c->r[6], c->r[7], c->r[8],
					  c->r[12], c->r[13], c->r[14], c->cpsr, (unsigned long long)Hw_Us(hw));
				if (ENVC("VFLASH_TRACEMEM"))
				{ /* and 8 words at R<n>, n = its value */
					int rn = atoi(ENVC("VFLASH_TRACEMEM")) & 15;
					TRACE(TRACE_HW, "[TRACE]   [R%d]", rn);
					for (int k = 0; k < 8; k++)
						TRACE(TRACE_HW, " %08X", Hw_Read32(hw, c->r[rn] + 4 * k));
					TRACE(TRACE_HW, "\n");
				}
			}
			Arm9_Step(c);
			if (hw->ic.line[0] | hw->ic.line[1])
				CheckIrq(hw);
		}
		PROF_END(PROF_ARM, armT0);
		{
			uint64_t t0 = PROF_BEGIN();
			TimersRun(hw, c->cycles - start);
			PROF_END(PROF_DSP_TIMERS, t0);
			t0 = PROF_BEGIN();
			CdTick(hw);
			PROF_END(PROF_CD, t0);
			t0 = PROF_BEGIN();
			LcdPoll(hw);
			PROF_END(PROF_LCD, t0);
		}
		if (hw->prof_on)
			ProfNote(hw, c->r[15]);
	}
	VeVblank(hw);
	hw->frame++;
	Prof_Frame();

	{
		const char* h = ENVC("VFLASH_IOHIST");
		if (h && !hw->hist_to)
		{
			unsigned long a = 0, b = 0;
			unsigned long pg = 0;
			sscanf(h, "%lu,%lu,%lx", &a, &b, &pg);
			hw->hist_page = (uint32_t)pg;
			hw->hist_from = a;
			hw->hist_to	  = b ? b : a + 60;
		}
		if (h)
		{
			hw->hist_on = hw->frame >= hw->hist_from && hw->frame < hw->hist_to;
			if (hw->frame == hw->hist_to)
				HistPrint(hw);
		}
	}

	/* VFLASH_RAMDUMP=<path> [VFLASH_RAMDUMP_FRAME=N, default 600]: SDRAM
	 * (base 0x10000000) and SRAM (base 0xB8000000) for offline disassembly. */
	const char* dump = ENVC("VFLASH_RAMDUMP");
	if (dump)
	{
		const char* fr = ENVC("VFLASH_RAMDUMP_FRAME");
		if (hw->frame == (uint64_t)(fr ? atoll(fr) : 600))
		{
			char path[1024];
			FILE* f = fopen(dump, "wb");
			if (f)
			{
				fwrite(hw->ram, 1, RAM_SIZE, f);
				fclose(f);
			}
			snprintf(path, sizeof path, "%s.sram", dump);
			if ((f = fopen(path, "wb")))
			{
				fwrite(hw->sram, 1, SRAM_SIZE, f);
				fclose(f);
			}
			TRACE(TRACE_HW, "[HW] dumped RAM to %s at frame %lu PC=%08X LR=%08X SP=%08X CPSR=%08X\n", dump,
				  (unsigned long)hw->frame, c->r[15], c->r[14], c->r[13], c->cpsr);
			for (int i = 0; i < 0x200; i++)
				if (hw->ve[i])
					TRACE(TRACE_HW, "[HW]   VE +%03X = %08X\n", i * 4, hw->ve[i]);
			for (int i = 0; i < 0x40; i++)
				if (hw->lcd[i])
					TRACE(TRACE_HW, "[HW]   LCD +%03X = %08X\n", i * 4, hw->lcd[i]);
		}
	}

	/* A status block every second is for debugging the emulator, not for
	 * playing: VFLASH_STATUS=1 turns it on. */
	if (hw->frame % 60 == 0 && ENVC("VFLASH_STATUS"))
	{
		TRACE(TRACE_HW, "[HW] frame %lu PC=%08X CPSR=%08X irqs=%lu acks=%lu ic24=%lu IC st=%08X m=%08X/%08X lim=%d\n",
			  (unsigned long)hw->frame, c->r[15], c->cpsr, (unsigned long)hw->irqs, (unsigned long)hw->acks,
			  (unsigned long)hw->ic24, hw->ic.status, hw->ic.mask[0], hw->ic.mask[1], hw->ic.limit[0]);
		TRACE(TRACE_HW, "[HW]   cd: %u sectors, last lba %u; irqs by line:", hw->cd_sectors, hw->cd_last_lba);
		for (int l = 0; l < 32; l++)
			if (hw->irq_by_line[l])
				TRACE(TRACE_HW, " %d:%u", l, hw->irq_by_line[l]);
		TRACE(TRACE_HW, "\n");
		memset(hw->irq_by_line, 0, sizeof hw->irq_by_line);
		TRACE(TRACE_HW, "[HW]   idle: %u%% of slices skipped\n",
			  (unsigned)(hw->idle_slices * 256ull * 100 / (hw->cpu_hz ? hw->cpu_hz : 1)));
		hw->idle_slices = 0;
		TRACE(TRACE_HW, "[HW]   ge: %u lists, %u sprites, %u fills, %u model calls, %u triangles, %u pixels total\n",
			  hw->ge.lists, hw->ge.sprites, hw->ge.fills, hw->ge.calls, hw->ge.tris, hw->ge.pixels);
		hw->ge.lists = hw->ge.sprites = hw->ge.fills = hw->ge.calls = hw->ge.tris = 0;
		if (hw->ge.log)
		{ /* unknown GE opcodes met since the last report, op:count */
			static uint32_t seen[256];
			int any = 0;
			for (int i = 0; i < 256; i++)
				if (hw->ge.unknown[i] != seen[i])
				{
					if (!any++)
						TRACE(TRACE_HW, "[HW]   ge unknown:");
					TRACE(TRACE_HW, " %02X:%u", i, hw->ge.unknown[i] - seen[i]);
					seen[i] = hw->ge.unknown[i];
				}
			if (any)
				TRACE(TRACE_HW, "\n");
		}
		for (int i = 0; i < 2; i++)
			TRACE(TRACE_HW,
				  "[HW]   timer%d: v=%04X div=%04X ctl=%02X | v=%04X div=%04X ctl=%02X "
				  "compl=%04X,%04X st=%02X mask=%02X\n",
				  i, hw->tp[i].t[0].value, hw->tp[i].t[0].divider, hw->tp[i].t[0].control, hw->tp[i].t[1].value,
				  hw->tp[i].t[1].divider, hw->tp[i].t[1].control, hw->tp[i].compl [0], hw->tp[i].compl [1],
				  hw->tp[i].int_status, hw->tp[i].int_mask);
	}
}

/* ---------------------------------------------------------------- Save states */

/* Fields that describe the debugging session or the host, not the console. */
static void KeepSession(HW* dst, const HW* src)
{
	memcpy(dst->bp, src->bp, sizeof dst->bp);
	dst->nbp	= src->nbp;
	dst->bp_hit = 0;
	memcpy(dst->trace_pc, src->trace_pc, sizeof dst->trace_pc);
	dst->ntrace			  = src->ntrace;
	dst->trace_left		  = src->trace_left;
	dst->trace_from		  = src->trace_from;
	dst->puts_pc		  = src->puts_pc;
	dst->puts_reg		  = src->puts_reg;
	dst->watch_lo		  = src->watch_lo;
	dst->watch_len		  = src->watch_len;
	dst->prof_on		  = src->prof_on;
	dst->hist_on		  = src->hist_on;
	dst->hist_from		  = src->hist_from;
	dst->hist_to		  = src->hist_to;
	dst->hist_page		  = src->hist_page;
	dst->midi_trace_count = src->midi_trace_count;
	/* the CPU mode is a host setting, a loaded state does not change it */
	dst->fastpath		  = src->fastpath;
}

static void KeepLinks(HW* dst, const HW* src)
{
	dst->cpu			  = src->cpu;
	dst->rom			  = src->rom;
	dst->ram			  = src->ram;
	dst->cd				  = src->cd;
	dst->fb				  = src->fb;
	dst->audio_ctx		  = src->audio_ctx;
	dst->audio_push		  = src->audio_push;
	dst->mc				  = src->mc;
	dst->mc_dirty		  = src->mc_dirty || dst->mc_dirty;
	dst->dsp.disc		  = src->dsp.disc;
	dst->zsp.ram		  = src->zsp.ram;
	dst->zsp.core.ctx	  = src->zsp.core.ctx;
	dst->zsp.core.read	  = src->zsp.core.read;
	dst->zsp.core.write	  = src->zsp.core.write;
	Zsp400_CodeChanged();
	dst->midi.memory_ctx  = src->midi.memory_ctx;
	dst->midi.read_sample = src->midi.read_sample;
	dst->midi.trace_ctx	  = src->midi.trace_ctx;
	dst->midi.trace		  = src->midi.trace;
	dst->ge.ram			  = src->ge.ram;
}

size_t Hw_StateSize(void)
{
	return sizeof(HW) + RAM_SIZE;
}

void Hw_SaveState(HW* hw, SaveStateWriter write)
{
	write(hw->cpu, sizeof *hw->cpu);
	write(hw, sizeof *hw);
	write(hw->ram, RAM_SIZE);
}

bool Hw_LoadState(HW* hw, SaveStateReader read)
{
	ARM9 cpuLive = *hw->cpu;
	HW* live	 = malloc(sizeof *live);
	if (!live)
		return false;
	memcpy(live, hw, sizeof *hw);
	/* The saved struct carries the pointers of the run that wrote it; put the
	 * live ones back before anything is read through them. */
	if (!read(hw->cpu, sizeof *hw->cpu) || !read(hw, sizeof *hw))
	{
		memcpy(hw, live, sizeof *hw);
		*hw->cpu = cpuLive;
		free(live);
		return false;
	}
	KeepLinks(hw, live);
	KeepSession(hw, live);
	free(live);
	if (!read(hw->ram, RAM_SIZE))
		return false;

	hw->cpu->mem_ctx	 = cpuLive.mem_ctx;
	hw->cpu->mem_read32	 = cpuLive.mem_read32;
	hw->cpu->mem_read16	 = cpuLive.mem_read16;
	hw->cpu->mem_read8	 = cpuLive.mem_read8;
	hw->cpu->mem_write32 = cpuLive.mem_write32;
	hw->cpu->mem_write16 = cpuLive.mem_write16;
	hw->cpu->mem_write8	 = cpuLive.mem_write8;
	hw->cpu->mem_page	 = cpuLive.mem_page;
	hw->cpu->fetch_ptr	 = NULL;
	hw->cpu->fetch_page	 = 0;
	hw->cpu->fetch_gen	 = 0;

	s_tlbN = TLB_SIZE; /* whatever the loaded state left in the table goes */
	TlbFlush(hw);
	memset(hw->idle_hist, 0, sizeof hw->idle_hist);
	hw->idle_run = 0;
	return true;
}
