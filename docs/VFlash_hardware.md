# V.Flash (V.Smile Pro) hardware documentation

The V.Flash is a VTech console that boots from a CD-ROM, built around an **LSI Logic ZEVIO 1020** system-on-chip: an ARM926EJ-S CPU (ARMv5TE, ARM and Thumb, with MMU and caches), a second programmable DSP (a ZSP core, called the *ZSP DSP* here), a video engine, a command-list graphics engine, a DMA controller and a serial link to the CD servo/decoder chip. The V.Dream core for it is in `core/vflash/`.

Unlike the V.Smile, very little of this chip is documented anywhere. What follows is what V.Dream has worked out by running the console's boot ROM and its games; the comments in `core/vflash/hw.c`, `ge.c` and `cdsp.c` are the primary record and go into more detail. Anything marked *unknown* or *approximate* is exactly that.

| Item | Value |
|---|---|
| CPU | ARM926EJ-S |
| Clock tree | `base = 300 MHz − 6 MHz × PMU[16:12]`, `CPU = base / {2,4,8,16,32,32,32,32}[PMU[2:0]]`, `APB = CPU / (PMU[10:8] + 1)`, timers count at `APB / 2` (PMU at `0x900B0000`) |
| RAM | 16 MB SDRAM at `0x10000000` |
| Boot ROM | 2 MB, `70004.bin` (the console's BIOS, not included) |
| Display | 320×240 by default, up to 512×288; RGB555 surfaces |
| Media | CD-ROM, ISO 9660, 2048-byte sectors (2352 raw) |
| Save data | SPI flash and a memory card slot (`-card`) |

## Physical memory map

| Address | Block |
|---|---|
| `0x10000000` | 16 MB SDRAM |
| `0x90000000`, `0x900D0000` | GPIO banks A and B (four 8-bit ports each) |
| `0x90090000` | Real-time clock registers (survive a soft reset) |
| `0x900B0000` | Power management unit: the clock tree |
| `0xA0000000` | Window onto an optional external flash |
| `0xA1000000` | Byte-wide SPI master |
| `0xA4000000` | Math / format-converter unit used by the game kernels |
| `0xA8000000` | Display controller **and graphics engine** (command-list engine, see below) |
| `0xB8000000` | Video engine: registers `0x000–0x7FF`, `0x1000–0x1FFF`, `0x2000+` |
| `0xB8000800` | 2 KB palette RAM (256 × BGR555, bit 15 = transparent); the boot ROM also borrows it to run code before video is up |
| `0xBC000000` | DMA controller (the "Maiko DMAC"), interrupt 12 |
| `0xC4000000` | Serial shifter to the CD servo/decoder chip |
| `0xDC000000` | Interrupt controller (masked status, 32 sources with priorities) |
| `0xF8000000` | 8 KB mailbox the kernel clears and flags |

Virtual addresses go through the ARM926's MMU: first-level sections (1 MB), second-level coarse and fine tables (64 KB, 4 KB and 1 KB pages) are all handled.

## Interrupts

A 32-source controller at `0xDC000000` with a status, raw status, per-source mask for IRQ and FIQ, priorities and a sticky/inverted configuration. Sources identified so far: the graphics engine (8), the DMA controller (12) and the ZSP DSP (17, 18); the others are raised from the `IntSet` calls in `hw.c`. The CPU takes an interrupt when a line is raised and the matching CPSR mask bit is clear.

## Video engine (VE)

The video engine, at `0xB8000000`, composes the picture once per frame from, in this order:

1. a background colour (`0x10C`);
2. layer 1, the **movie plane**: YUV 4:2:0 video decoded by the game, drawn through its own window (this is what full-motion video uses);
3. layer 0, the **RGB surface**: 16-bit BGR555 pixels, bit 15 meaning transparent, read from SDRAM at the address in `0x160`, in the graphics engine's tiled layout (below), through the window given by `0x130` (start) and `0x134` (end);
4. four **tile layers** over everything.

| Register | Meaning |
|---|---|
| `0x00C` | Picture size: `(height − 1) << 16 \| (width − 1)` |
| `0x100` | Layer enables; bit 4 = RGB surface, bit 5 = movie plane (bits 4+j for layer j) |
| `0x108` | Per-layer "tiled surface" flags (bit 2 for the RGB surface) |
| `0x10C` | Background colour (BGR555) |
| `0x130`, `0x134` | Window of the RGB surface: start and end, `(y << 16) \| x` |
| `0x160` | SDRAM address of the RGB surface |

*Approximate:* other registers, including the movie plane's own window and the tile layers' setup, are in `VeRender` in `hw.c`.

### Surface layout

The graphics engine's surfaces are stored as **8×8-pixel tiles, 32 pixels per tile row**, 1024 pixels wide:

```
address = surface + (y >> 3) * 16384 + (x >> 5) * 512 + (y & 7) * 64 + (x & 31) * 2
```

The three surfaces a game normally uses are the two display buffers and a spare, at `(0,0)`, `(512,480)` and similar offsets of one 1024-wide space; the kernel sets row 240 of the main one to `0x10048000` and the display controller reads `+0x90 = 240 << 16 | 512`, `+0x98 = framebuffer address`.

## Graphics engine (GE)

A command-list processor. A game builds a list in SDRAM, writes its address to `+0x28` of the display controller and `1` to `+0x00`; the end is reported on interrupt 8 with `+0x14 = 0xFD08` (the list-end opcode in bits 15–8, bit 3 = done), and the handler clears it by writing `0x3F`.

Commands are 32-bit words; the high byte is the opcode:

| Opcode | Meaning |
|---|---|
| `0x08`, `0x09` | Call a list / a model (a list of vertex records and register writes) |
| `0x0A` | Set the vertex buffer |
| `0x20` | Write registers: `0x20RRnnnn` sets *n* 16-bit registers starting at register `RR`, two to a word |
| `0x40` | Triangle strip, `0x44` triangle list, `0x6F` triangle fan: header `op \| flags << 16 \| count` followed by vertex records |
| `0x81` | Origin of the projection on the surface |
| `0x82`, `0x83` | Clip rectangle, top-left and bottom-right |
| `0xD3` | Fill a rectangle with a colour |
| `0x14` | End of list (`0x1400FD01`) |
| others | Sprite blits, texture and palette setup, depth clears, surface copies, skinning stores: see `ge.c` |

Registers (16-bit, engine-specific half floats): `0x3C–0x3E` model scale, `0x40–0x48` model matrix (3×3), `0x4C–0x4E` model translation, `0x50–0x58` view matrix, `0x5C–0x5E` view translation, `0x74` near plane, `0x78`, `0x79` projection focal lengths, plus lighting, fog, blend and texture registers.

A **vertex record** has a flags byte that says which of normal, texture coordinates and colour follow the position; positions and coordinates are half floats. Triangles are lit per vertex, perspective-correct, depth-tested (depth buffer 1024×1024) and may be textured (4/8/16 bpp, palettised, with 4444 alpha) and alpha-blended. All of it is rendered in software, into SDRAM, exactly where the real engine would leave it, because games read those surfaces back.

### Internal resolution

With `Resolution` above 1 (a setting that only applies here), V.Dream draws every fill, sprite and triangle twice: into SDRAM as always, and into a **shadow** of the draw target `k` times larger. Triangles go through the same rasterizer with their projected vertices multiplied by `k`, so edges, depth and texture sampling are resolved on the finer grid. The video engine then takes the shadow where it agrees with the native picture and the native pixel everywhere else (so something the CPU or a DMA wrote to the surface behind the engine's back stays at native detail, never wrong). Memory cost is about 112 MB at ×4.

### 3D capture

The debugger's **3D Models** tab records, for the last complete frame, every triangle draw: model-space vertices (position × the scale registers), the same carried through the model matrix and translation (world space), texture coordinates, colour, and the texture state. It can export OBJ (+ MTL + PNG textures).

## ZSP DSP

A separate programmable DSP on the SoC with its own control registers, DMA window into SDRAM and two interrupts (17 and 18). It is emulated by `zevio_dsp.c` and runs alongside the CPU; games use it for audio and video decoding work.

## CD subsystem

The CPU talks to the CD servo/decoder over the serial block at `0xC4000000`: it shifts commands out (`ser[0]`), the servo chip answers, and the **decoder half** of the block delivers sectors with their MSF address (BCD) in the header registers. The kernel's HAL drives it.

* The data rate is **inferred from the servo chip's registers**: the retail drivers send the double-speed command, which comes out at 4× (300 sectors per second); other clock profiles are not modelled and the inference can come out at 1× or 2×. A drive that is too slow starves FMV of data and the game itself stutters, so V.Dream never lets the data area fall below `vdcore.ini` `[Emulation] DiscSpeed` (default 4). Audio tracks always play at exactly 1×. Setting it to 0 gives exactly what the game programmed.
* Time inside the drive is **emulated time** (CPU cycles ÷ CPU clock), never host time, so a slow emulated drive cannot lower the host's frame rate; it can only make the *game* wait.
* Discs: `.cue`/`.bin` (one file or one per track), `.iso`, `.chd` (MAME's compressed format, zlib/LZMA/Huffman/FLAC/zstd, via libchdr) and any of them inside a `.zip`, `.7z`, `.rar`, `.tar.*`. Reads go through a 64-sector read-ahead; a CHD hunk is decoded once for its eight sectors.

## Video output

The picture is composed at native size, then brought to the output scale; the finished frame is **not** enlarged afterwards. *Stretch FMV* detects the non-black area of the movie plane (union of every frame since the window last changed, so a dark scene cannot make it breathe) and draws it enlarged to fill the screen with proportions kept, over black (`#000`).

## Disc file system

Tools > Disc File System lists and extracts the ISO 9660 volume of a disc, like the file-system view of other emulators: single files, folders, everything, or the data track as a plain `.iso`.

## Debugging and profiling

* Breakpoints, stepping, registers, memory and ARM/Thumb disassembly through the debugger.
* `VFLASH_PROF=1` prints, every 120 frames, how the host's time splits between the ARM9, the DSP/timers/audio, the CD, the LCD, the graphics engine and the video engine. Use it first when a game runs slowly: it says which of them to look at.
* Other `VFLASH_*` environment variables (`GETRACE`, `GECAP`, `NODEPTH`, `NO3D`, `SURFLOG`...) are listed in `hw.c`.
