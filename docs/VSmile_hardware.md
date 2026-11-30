# V.Smile and V.Smile Baby hardware documentation

The V.Smile is a VTech educational console built around a **Sunplus SPG2xx** SoC: a 16-bit µ'nSP CPU, a tile/sprite PPU, a 16-channel ADPCM/PCM sound unit, timers, GPIO, a UART used to talk to the controllers, and a small DMA. 

The V.Smile Baby is the same hardware with a different controller protocol and a few GPIO/sound quirks, so one emulator core serves both (`core/vsmile/`).


| Item | Value |
|---|---|
| System clock | 27 MHz |
| Video | 320×240, 1716 clocks per line, 262 lines per field → 60.05 Hz |
| Audio output | 48 000 Hz stereo (the SPU is mixed at that rate) |
| Address space | 4 M words (22 bits), split in 64 pages of 64 K words |
| Word size | 16 bits. **Every address in this page is a word address**, as the CPU sees it |

## CPU (Sunplus µ'nSP, ISA 1.2)

### Registers

| ID | Name | Function |
|---|---|---|
| 0 | SP | Stack pointer |
| 1 | R1 | General purpose |
| 2 | R2 | General purpose |
| 3 | R3 | General purpose |
| 4 | R4 | General purpose |
| 5 | BP | Base pointer (frame-relative addressing) |
| 6 | SR | Status register |
| 7 | PC | Program counter (16 bits; the code segment is in SR) |

R1–R4 have shadow copies selected by `SECBANK`, which interrupt handlers use to avoid saving registers. The full program address is `CS:PC`, written as a 22-bit number (`CS << 16 | PC`) by the debugger.

### Status register

| Bits | Name | Meaning |
|---|---|---|
| 0–5 | CS | Code segment (the 64 K page instructions are fetched from) |
| 6 | C | Carry |
| 7 | S | Sign |
| 8 | Z | Zero |
| 9 | N | Negative |
| 10–15 | DS | Data segment (the page loads and stores use) |

When execution runs off the end of a page, CS is incremented by the hardware.

### Instruction encoding

```
 15..12 11..9 8..6 5..3 2..0
  op0    opA   op1  opN  opB        imm6 = bits 5..0
```

Which family a word belongs to is decided by `op1` and `opA`:

| Condition | Family |
|---|---|
| `op0 = 15` | Special: `op1` 0 = `mul.uu`, 4 = `mul.us`, 1 = `call` (two words), 2 = `jmpf` (two words), 5 = interrupt / misc control (`imm6` selects `int off/irq`, `irq on/off`, `fiq on/off`, `fir_mov`, `nop`) |
| `op1 = 2` | `push` (`op0 = 13`) / `pop` (`op0 = 9`) of `opN` registers around `rB`; `0x9A98` is `reti` |
| `opA = 7` and `op1 < 2` | Conditional jump, `PC + 1 ± imm6` (`op1` is the sign): `jcc jcs jsc jss jne jz jpl jmi jbe ja jle jg jvc jvs jmp` for `op0` 0–14 |
| anything else | ALU: `rA = rA <op> operand` with `op0`: 0 add, 1 adc, 2 sub, 3 sbc, 4 cmp, 6 neg, 8 xor, 9 ld, 10 or, 11 and, 12 test, 13 st |

The ALU operand is chosen by `op1`:

| `op1` | Operand |
|---|---|
| 0 | `[bp + imm6]` |
| 1 | `#imm6` |
| 3 | indirect through `rB`, `opN` = `[rB]`, `[rB--]`, `[rB++]`, `[++rB]`, and the same four with the `ds:` prefix |
| 4 | extended: `opN` 0 `rB`; 1 `rB, #imm16`; 2 `rB, [imm16]`; 3 store form `[imm16], rA, rB` (two words for 1–3); 4–7 `rB` arithmetic-shifted right by `opN − 3` |
| 5 | `rB` shifted: `opN` bit 2 set → logical right by `opN − 3`, else left by `opN + 1` |
| 6 | `rB` rotated, same encoding of `opN` |
| 7 | `[imm6]` |

`ld` ignores `rB` in the extended forms. `V.Dream`'s debugger (`core/vsmile/unsp_disasm.c`) uses exactly this decoding, and it is checked against the CPU: single-stepping 30 000 instructions of a program, every instruction's decoded length equals how far the PC moved.

### Interrupts

| Vector | Name |
|---|---|
| 0xFFF5 | BREAK |
| 0xFFF6 | FIQ |
| 0xFFF7 | RESET |
| 0xFFF8 | IRQ0 |
| 0xFFF9 | IRQ1 |
| 0xFFFA | IRQ2 |
| 0xFFFB | IRQ3 |
| 0xFFFC | IRQ4 |
| 0xFFFD | IRQ5 |
| 0xFFFE | IRQ6 |
| 0xFFFF | IRQ7 |

FIQ sources, in the order the core numbers them: PPU, SPU, Timer A, Timer B, UART, external, ADC.

## Memory map

The range `0x0000–0x3FFF` is always the SoC's own, whatever bank is selected:

| Start | End | Description |
|---|---|---|
| 0x000000 | 0x0027FF | RAM (10 K words) |
| 0x002800 | 0x002FFF | PPU registers, palette, sprite table |
| 0x003000 | 0x0037FF | Sound unit (SPU) |
| 0x003D00 | 0x003DFF | I/O (GPIO, timers, misc/IRQ, UART) and DMA |

Above `0x4000` the program space is the cartridge, or the internal system ROM (BIOS) when `romDecodeMode & 2` is set: the BIOS is 1 M words at `0x300000–0x3FFFFF`.

### Banks

Only one bank layout is selected at a time (written through the chip-select registers).

| Bank | Layout |
|---|---|
| 0–3 | 1 M words of internal ROM, mirrored four times |
| 4 | Cartridge, one 4 M-word window |
| 5 | Cartridge bank 0 at `0x000000–0x1FFFFF`, bank 2 at `0x200000–0x3FFFFF` |
| 6 | Cartridge banks 0, 1, 2, 3, each 1 M words |

Note: the bank behaviour comes from MAME and is documented as "to be verified" upstream.

### I/O and DMA

| Range | Block |
|---|---|
| 0x3D01–0x3D0F | GPIO: three ports (A, B, C) of five registers each, starting at 0x3D01 |
| 0x3D10–0x3D1C | Timers (Timer A / Timer B, system timers) |
| 0x3D20–0x3D2F | Misc: IRQ control and status (`0x3D22` holds the pending-IRQ flags), watchdog, ADC |
| 0x3D30–0x3D36 | UART (the controller link) |
| 0x3E00 | DMA |

### Boot straps (GPIO port C)

The BIOS reads a few straps from port C at boot:

| Bits | Meaning |
|---|---|
| 0–3 | Language: `0xF` US, `0xE` UK, `0xD` French, `0xC` Spanish, `0xB` German, `0xA` Italian, `0x9` Dutch, `0x8` Portuguese, `0x7` Chinese |
| 4 | VTech intro: 1 = play it |
| 5 | Test point, always 1 |

V.Dream sets them from `vdcore.ini` (`[Emulation] Region` and `SkipIntro`), by default US with the intro on, as MAME does. Until this was corrected the straps were left at zero, so the BIOS saw "language 0, no intro" and jumped over its own logo.

## PPU

Two scrolling background pages and one sprite layer, drawn per scanline into a 320×240 picture.

### Registers

| Address | Name |
|---|---|
| 0x2810–0x281D | Page registers (page 1 at 0x2810, page 2 at 0x2816, plus per-page extras) |
| 0x2820, 0x2821 | Page 1 / page 2 tile segment (× 0x40 = tile data address) |
| 0x2822 | Sprite segment (× 0x40) |
| 0x282A | Blind level |
| 0x2830 | Fade control |
| 0x2836–0x2838 | IRQ position |
| 0x283C–0x283F | TV control |
| 0x2842 | Sprite control (bit 0 = sprites enabled) |
| 0x2854 | Extended mode |
| 0x2862 | Video IRQ enable |
| 0x2863 | Video IRQ acknowledge/status |
| 0x2870–0x2872 | Sprite DMA |
| 0x2A00–0x2AFF | Horizontal scale / row-scroll table |
| 0x2B00–0x2BFF | Palette: 256 entries, RGB5A1 |
| 0x2C00–0x2FFF | Sprite table: 256 sprites × 4 words |

Palette entries are 16-bit words: red in bits 10–14, green in bits 5–9, blue in bits 0–4. **Bit 15 set means transparent** (the entry draws nothing).

### Page registers (base 0x2810 and 0x2816)

| Offset | Name |
|---|---|
| 0 | X scroll |
| 1 | Y scroll |
| 2 | Attributes |
| 3 | Control |
| 4 | Tilemap address (bits 0–12) |
| 5 | Extended attribute address (bits 0–12) |

**Attributes (offset 2)**

| Bits | Function |
|---|---|
| 0–1 | Bits per pixel: 0 = 2, 1 = 4, 2 = 6, 3 = 8 |
| 2 | Horizontal flip |
| 3 | Vertical flip |
| 4–5 | Tile width: 8, 16, 32 or 64 pixels |
| 6–7 | Tile height: 8, 16, 32 or 64 pixels |
| 8–11 | Palette bank (× 16 entries) |
| 12–13 | Depth (priority) |

**Control (offset 3)**

| Bit | Function |
|---|---|
| 0 | Bitmap mode (instead of tiles) |
| 1 | Register set: 1 = every tile uses the page attributes, 0 = per-tile attributes from the attribute map |
| 2 | Wallpaper |
| 3 | Page enable |
| 4 | Row scroll |
| 5, 6 | Horizontal / vertical compression |
| 7 | Hi-colour (direct colour) |
| 8 | Blend |

### Tile data

A tile of `w × h` pixels with `nc` bits per pixel (`nc = (bpp + 1) × 2`) is stored row after row, each row `w × nc / 16` words, starting at

```
(segment << 6) + (w × h × nc / 16) × tile_number
```

Within a word the two bytes are swapped (the high byte is the first pixels). Each pixel is an index added to `palette bank × 16` and looked up in the palette.

### Sprites

Four words per sprite: tile number, X, Y, attributes (size, palette bank, bits per pixel, flips, depth). Tile number 0 means "unused". Sprite coordinates have their origin at the centre of the screen with Y pointing up, and locate the sprite's own centre: the sprite is drawn at `x = 160 + X − width/2`, `y = 120 − Y − height/2 + 8`.

### Seeing it

The debugger's **Sprite / Tile Viewer** draws exactly the above from live memory: the 256 sprites, either tilemap (512×256), the palette, and raw tile memory by page.

## Sound unit (SPU)

Sixteen channels at `0x3000–0x37FF`, each with a start address, a mode (PCM or ADPCM, loop, bit depth), a rate/phase, an envelope and pan/volume. Channels are advanced at their own rate and the mix is produced at 48 kHz.

Things that matter for emulating it cleanly, all fixed in V.Dream:

* One output sample is due every 27 000 000 / 48 000 = 562.5 clocks. The phase has to be tracked as an exact fraction; counting whole clocks, or losing the clocks of the call that crosses the boundary, makes the unit run slow. With the JIT handing the SPU 64 clocks at a time the old code produced only **90 %** of the samples (99.5 % interpreted), a 10 % shortfall that sounded like crackling. It is now exactly 100 % in both modes.
* Linear interpolation between the previous and the current sample must use the fractional position inside the step (as MAME does), and the "previous" sample changes only when a real sample is fetched.
* The mixer saturates softly instead of clamping, so overloads do not click.

## Controllers (UART)

The controller pads talk to the console over the UART, as a small request/response protocol with a transmit FIFO, an idle timer and per-group "stale" re-reporting of directions, colour buttons and the Enter/Help/Exit/ABC buttons. The V.Smile Baby has different framing and no pad; its handler is in `core/vsmile/baby.c`.

## How V.Dream runs it

* `RunLine` executes the CPU for a line's worth of clocks, either through the interpreter or through the **JIT** (`core/vsmile/jit.c`), which compiles tight busy-wait loops so they are skipped in one step; the SPU, timers and UART advance by the clocks taken.
* With no BIOS the HLE BIOS is used. A game that needs the real one halts on an illegal instruction (for example `invalid opcode at 00001B`); the front-ends turn that into a "BIOS missing" or "invalid game or BIOS" message.
* Debugger: real unSP disassembly, breakpoints, memory view with the I/O window protected from side-effects, and the sprite/tile viewer.
