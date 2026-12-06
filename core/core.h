// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef CORE_H
#define CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "state.h"

#ifdef __cplusplus
extern "C"
{
#endif

	typedef enum Console
	{
		CONSOLE_NONE = 0,
		CONSOLE_VSMILE,
		CONSOLE_VSMILEBABY,
		CONSOLE_VFLASH,
		CONSOLE_COUNT
	} Console;

	typedef enum CpuMode
	{
		CPUMODE_INTERPRETER = 0,
		CPUMODE_JIT
	} CpuMode;

	/* Who rasterizes the V.Flash's 3D engine. The software renderer runs on the
	 * CPU at the console's own resolution (x1) only; the GPU renderer draws the
	 * enlarged picture on the graphics card. */
	typedef enum Rasterizer
	{
		RASTERIZER_SOFTWARE = 0,
		RASTERIZER_OPENGL,
		RASTERIZER_OPENGLES,
		RASTERIZER_VULKAN,
		RASTERIZER_D3D11,
		RASTERIZER_D3D12,
		RASTERIZER_NULL, /* nothing is drawn or shown: no pixel work at all */
		RASTERIZER_COUNT
	} Rasterizer;

	/* Presentation options. The core itself never draws; they live here because
	 * both the SDL launcher and the Qt frontend expose the same choices. */
	typedef enum RenderBackend
	{
		RENDER_OPENGL = 0,
		RENDER_OPENGLES,
		RENDER_VULKAN,
		RENDER_DIRECT3D11,
		RENDER_DIRECT3D12,
		RENDER_METAL,
		RENDER_SOFTWARE,
		RENDER_NULL, /* no window picture: the video output is switched off */
		RENDER_BACKEND_COUNT
	} RenderBackend;

	/* Where the sound goes. Null runs the emulation and the mixer as usual but
	 * throws the samples away; Cubeb is reserved for a later version. */
	typedef enum AudioBackend
	{
		AUDIO_NULL = 0,
		AUDIO_SDL,
		AUDIO_CUBEB,
		AUDIO_SOFTWARE, /* the system's own output (Qt in the GUI): the original behaviour */
		AUDIO_BACKEND_COUNT
	} AudioBackend;

	typedef enum ScreenFilter
	{
		FILTER_NEAREST = 0,
		FILTER_LINEAR,
		FILTER_FXAA,
		FILTER_XBRZ2,
		FILTER_XBRZ3,
		FILTER_XBRZ4,
		FILTER_COUNT
	} ScreenFilter;

	typedef enum AspectMode
	{
		ASPECT_4_3 = 0,
		ASPECT_FRAME,
		ASPECT_STRETCH
	} AspectMode;

/* Highest output scale offered per console (window = picture x scale), reached
 * only with the GPU renderer: the software renderer stays at x1. */
#define SCALE_MAX_VFLASH 16

	/* Packed RGBA8, top-left origin, stride == width * 4. */
	typedef struct Frame
	{
		const uint32_t* pixels;
		uint32_t width;
		uint32_t height;
	} Frame;

	/* Button bit positions for Core_SetInput(). V.Smile and V.Flash share one
	 * layout; V.Smile Baby has its own pad. */
	enum
	{
		INPUT_UP,
		INPUT_DOWN,
		INPUT_LEFT,
		INPUT_RIGHT,
		INPUT_RED,
		INPUT_YELLOW,
		INPUT_BLUE,
		INPUT_GREEN,
		INPUT_ENTER,
		INPUT_HELP,
		INPUT_EXIT,
		INPUT_ABC,
		NUM_INPUTS
	};

	enum
	{
		INPUT_BABY_YELLOW,
		INPUT_BABY_BLUE,
		INPUT_BABY_ORANGE,
		INPUT_BABY_GREEN,
		INPUT_BABY_RED,
		INPUT_BABY_CLOUD,
		INPUT_BABY_BALL,
		INPUT_BABY_EXIT,
		INPUT_BABY_MODE1,
		INPUT_BABY_MODE2,
		INPUT_BABY_MODE3,
		NUM_BABY_INPUTS
	};

	const char* Console_Name(Console console);
	const char* Console_Flag(Console console);
	Console Console_FromFlag(const char* flag);
	/* Name of the console's section in the .ini files ("VSmile", ...). */
	const char* Console_Key(Console console);
	/* Graphics, audio and emulation options are kept per family: V.Smile and
	 * V.Smile Baby share "VSmile", V.Flash has "VFlash". */
	const char* Console_Group(Console console);
	uint32_t Console_MaxScale(Console console);
	const char* Rasterizer_Name(Rasterizer r);
	Rasterizer Rasterizer_FromName(const char* name, Rasterizer fallback);
	const char* AudioBackend_Name(AudioBackend backend);
	AudioBackend AudioBackend_FromName(const char* name, AudioBackend fallback);
	/* Every backend exists in the core; a host that was built without one falls back to Software. */
	bool AudioBackend_IsAvailable(AudioBackend backend);

	/* Names used in vdcore.ini. An unknown name returns `fallback`. */
	const char* RenderBackend_Name(RenderBackend backend);
	RenderBackend RenderBackend_FromName(const char* name, RenderBackend fallback);
	const char* ScreenFilter_Name(ScreenFilter filter);
	ScreenFilter ScreenFilter_FromName(const char* name, ScreenFilter fallback);
	const char* AspectMode_Name(AspectMode mode);
	AspectMode AspectMode_FromName(const char* name, AspectMode fallback);

	/* One console per process: every system module keeps global state, so a
	 * second Init shuts the previous one down first. */
	bool Core_Init(Console console);
	void Core_Shutdown(void);
	Console Core_GetConsole(void);

	/* With useBios == false the V.Smile family boots through its HLE BIOS. V.Flash
	 * has no HLE: it always runs the real boot ROM (70004.bin), taken from `bios`
	 * (a file or a folder) or else searched in ./bios and ./. */
	bool Core_LoadRom(const char* path, const char* bios, bool useBios);
	/* V.Flash memory card (8 MB) and the console's system flash (64 KB). The
	 * console always has both: they are kept in memcard.bin and sysflash.bin
	 * in <data dir>/saves (Core_SetDataDir), made on first use. These choose
	 * another file for one of them; NULL or "" goes back to the default. Call
	 * before Core_LoadRom. False on consoles without a card slot. */
	bool Core_SetMemoryCard(const char* path);
	bool Core_SetSystemFlash(const char* path);
	bool Core_IsRomLoaded(void);

	/* V.Flash only: how many times larger than native the 3D engine draws.
	 * The engine rasterizes with scaled vertices (sharper edges, more detail)
	 * instead of stretching the finished frame. Other consoles stay at x1. */
	void Core_SetInternalResolution(uint32_t scale);
	/* Largest scale Core_SetInternalResolution accepts right now: 1 unless a GPU
	 * renderer is active. */
	uint32_t Core_GetMaxInternalResolution(void);
	/* V.Flash, in the enlarged pass: texture sampling 0 nearest, 1 bilinear,
	 * 2 bilinear and smoothed sprites. */
	void Core_SetTextureFilter(int mode);
	uint32_t Core_GetInternalResolution(void);


	/* ---- Debugger pictures ----------------------------------------------
	 * Pixels are RGBA8 in the same layout as Core_GetFrame, alpha 0 where
	 * nothing is drawn. `info` receives one line describing the picture. */
	typedef enum DebugView
	{
		DEBUGVIEW_SPRITES = 0, /* V.Smile: the 256 sprites, 16x16 cells of 64x64 */
		DEBUGVIEW_LAYER0,	   /* V.Smile: tilemap of layer 0 (512x256) */
		DEBUGVIEW_LAYER1,
		DEBUGVIEW_PALETTE,	   /* V.Smile: the 256 palette entries */
		DEBUGVIEW_TILES0,	   /* V.Smile: raw tile memory of layer 0 from tile `param` */
		DEBUGVIEW_TILES1
	} DebugView;
	bool Core_DebugRenderView(DebugView view, uint32_t param, uint32_t* out, uint32_t capacityPixels, uint32_t* width,
							  uint32_t* height, char* info, size_t infoSize);

	/* V.Flash: memory shown as a picture, to hunt for textures and surfaces.
	 * format 0 = BGR555 linear, 1 = BGR555 in the graphics engine's 8x8-tile
	 * layout (1024 pixels wide), 2 = 8-bit grey, 3 = 4-bit grey. */
	bool Core_DebugRenderMemory(uint32_t address, uint32_t width, uint32_t height, int format, uint32_t* out);

	/* V.Flash 3D viewer: the geometry the graphics engine was given in the
	 * last complete frame, one entry per draw call. Turn capture on first. */
	typedef struct Core3DVertex
	{
		float	 pos[3]; /* model space, or world space when asked */
		float	 uv[2];
		uint32_t rgba;
	} Core3DVertex;
	typedef struct Core3DDraw
	{
		uint32_t triangles;
		uint32_t texWidth, texHeight; /* 0 when untextured */
		uint32_t kind;				  /* 0x44 list, 0x40 strip, 0x6F fan */
		uint32_t surface;			  /* where the engine drew: row 0 of its 1024-wide surface in RAM */
		float ySign;				  /* +1: y grows down the screen, -1: up (the vertical focal length is negative) */
	} Core3DDraw;
	void Core_Debug3DEnable(bool enable);
	uint32_t Core_Debug3DDrawCount(void);
	bool Core_Debug3DDrawInfo(uint32_t index, Core3DDraw* out);
	/* Writes triangles * 3 vertices; returns how many were written. */
	uint32_t Core_Debug3DGetVertices(uint32_t index, bool worldSpace, Core3DVertex* out, uint32_t maxVertices);
	bool Core_Debug3DGetTexture(uint32_t index, uint32_t* rgba, uint32_t maxPixels, uint32_t* width, uint32_t* height);

	/* V.Flash only: stretch full-motion video that is shown in a small
	 * window surrounded by black (#000) to fill the picture. */
	void Core_SetStretchVideo(bool enable);
	bool Core_GetStretchVideo(void);

	/* ---- Opening games -------------------------------------------------
	 * Core_OpenGame is Core_LoadRom plus everything a front-end wants first:
	 * archives (.zip .7z .rar .tar.* ...) and CHD discs are unpacked, the
	 * game's hash is checked against the lists compiled into the core (skipped in homebrew mode)
	 * and a missing BIOS is reported as such. The text of every failure is
	 * ready to show to the person: Core_StatusText. */
	typedef enum CoreStatus
	{
		CORE_OK = 0,
		CORE_ERR_NO_CONSOLE,	 /* Core_Init has not been called */
		CORE_ERR_FILE,			 /* the file cannot be opened */
		CORE_ERR_NOTHING_IN_ARCHIVE, /* an archive without a game for this console */
		CORE_ERR_ARCHIVE,		 /* a damaged archive, or no space to unpack it */
		CORE_ERR_UNSUPPORTED,	 /* archive / CHD support not compiled in */
		CORE_ERR_UNKNOWN_GAME,	 /* the hash is not in the console's list */
		CORE_ERR_UNREADABLE,	 /* the file could not be read to be hashed */
		CORE_ERR_NO_BIOS,		 /* the BIOS the game needs was not found */
		CORE_ERR_LOAD			 /* the console refused the file */
	} CoreStatus;

	CoreStatus Core_OpenGame(const char* path, const char* bios, bool useBios);
	const char* Core_StatusText(CoreStatus status);

	/* Homebrew mode (-homebrew): skip the hash check. Set before Core_OpenGame. */
	void Core_SetHomebrew(bool enable);
	bool Core_GetHomebrew(void);

	/* The folder the user's files live in (settings, roms/, bios/, saves/, states/...). The V.Flash's
	 * memory card and system flash are kept in its saves/, and the boot ROMs are looked for in its bios/. */
	void Core_SetDataDir(const char* dir);
	const char* Core_GetDataDir(void);
	/* Where those files go for a program installed in `installDir`, written to `out` with a trailing
	 * slash and made if missing:
	 *   - beside the program when it holds a file named portable.txt (a portable copy);
	 *   - Windows: %APPDATA%\VDream, so the program itself can sit in Program Files;
	 *   - elsewhere: beside the program if it can be written to, else ~/.local/share/VDream.
	 * The Qt frontend (common/app_paths.h) follows the same rule. */
	void Core_ResolveDataDir(const char* installDir, char* out, size_t size);

	/* SHA-1 of the game that Core_OpenGame accepted ("" if not computed). */
	const char* Core_GetGameSha1(void);

	/* True when a real BIOS image is in use (always for V.Flash). */
	bool Core_HasRealBios(void);

	/* The machine stopped on its own (an illegal instruction: a bad or
	 * corrupt game, or a game that needs a BIOS that is not there). NULL
	 * while it runs; otherwise a short reason such as
	 * "invalid opcode at 001B". */
	const char* Core_GetFault(void);

	void Core_RunFrame(void);
	void Core_Reset(void);
	void Core_SetPause(bool paused);
	bool Core_GetPaused(void);
	void Core_Step(void);

	/* Valid until the next Core_RunFrame. */
	Frame Core_GetFrame(void);
	/* Always fills `out` (silence on underrun); returns real frames produced. */
	uint32_t Core_GetAudio(int16_t* out, uint32_t maxFrames);
	uint32_t Core_GetSampleRate(void);

	/* Controller state, one bit per button: INPUT_* for V.Smile and V.Flash,
	 * INPUT_BABY_* for V.Smile Baby. Pass the full state, not just changes; the
	 * core works out what to report. V.Smile has two ports, the others one.
	 * Port 0 is always present; plug port 1 in with Core_SetPortConnected. */
	void Core_SetInputPort(uint32_t port, uint32_t mask);
	void Core_SetInput(uint32_t mask); /* port 0 */
	void Core_SetPortConnected(uint32_t port, bool connected);

	/* CPUMODE_JIT is the "fast path" on both machines: the V.Smile one compiles
	 * busy-wait loops to native code, the V.Flash one skips passes over idle
	 * loops. Neither translates general instructions, so results are identical
	 * to the interpreter. */
	void Core_SetCpuMode(CpuMode mode);
	CpuMode Core_GetCpuMode(void);
	bool Core_IsJitAvailable(void);

	/* V.Flash components with both an interpreter and a recompiler can be
	 * chosen one by one: Core_SetCpuMode is the ARM926EJ-S, Core_SetDspMode the
	 * ZSP400 DSP. Results are identical; only the speed differs. A recompiler
	 * the host cannot run falls back to its interpreter. */
	void Core_SetDspMode(CpuMode mode);
	CpuMode Core_GetDspMode(void);

	/* V.Flash drive: slowest rate the virtual drive reads data at, 1..64 times
	 * a 1x drive (applies at once), and whether the disc image is read into
	 * memory when it is loaded (applies from the next disc). */
	void Core_SetDiscSpeed(int multiplier);
	int Core_GetDiscSpeed(void);
	void Core_SetPreloadDisc(bool enable);

	/* V.Flash: picks the 3D rasterizer. `adapter` names the graphics card for
	 * the GPU renderers ("" or NULL = the best one). Returns the renderer that
	 * is in use afterwards: the software one when the request cannot be met.
	 * Call before Core_LoadRom; the internal resolution is limited to x1 again
	 * whenever the software renderer ends up in use. */
	Rasterizer Core_SetRasterizer(Rasterizer r, const char* adapter);
	Rasterizer Core_GetRasterizer(void);
	/* Switches the whole video output off (no pixels are produced, hosts show
	 * nothing) and back on. Part of the "Null" graphics choice. */
	void Core_SetNullVideo(bool enable);
	bool Core_GetNullVideo(void);
	/* The audio backend the host should use. Core_GetAudio keeps working in every
	 * mode so the host can drain the mixer even when it plays nothing. */
	void Core_SetAudioBackend(AudioBackend backend);
	AudioBackend Core_GetAudioBackend(void);
	bool Core_IsRasterizerAvailable(Rasterizer r);
	/* Names of the graphics cards the GPU renderer can use, one per line in
	 * `out` (NUL-terminated, cut to `size`); returns how many there are. */
	/* The graphics cards `r` can draw on, one per line (returns how many). */
	int Core_ListGpuAdapters(Rasterizer r, char* out, size_t size);
	/* Name of the graphics card the GPU renderer is drawing on ("" when none). */
	const char* Core_GetGpuName(void);
	/* A line saying how far the GPU and CPU pictures agree (VFLASH_GPUCHECK=1). */
	void Core_GpuCheckReport(char* out, size_t size);

	/* Native frames per second of the running console. */
	double Core_GetFrameRate(void);

	/* A game's identity as save states record it. */
	const char* Core_GetGamePath(void);

	/* Debugger support. The hook runs after every instruction while it is set
	 * and stops the machine by returning true; Core_ConsumeBreak then reports
	 * (once) that the last frame ended on a breakpoint. */
	typedef bool (*CoreBreakHook)(uint32_t pc);
	void Core_SetBreakHook(CoreBreakHook hook);
	bool Core_ConsumeBreak(void);

	void Core_SetFrameSkip(uint32_t skip);
	uint32_t Core_GetFrameSkip(void);

	/* Rewind keeps the last few seconds as compressed deltas. Seconds == 0
	 * turns it off. Capture once per frame; Step moves one captured step back
	 * in time and returns false when the history is exhausted. */
	bool Core_RewindEnable(uint32_t seconds, uint32_t interval);
	void Core_RewindDisable(void);
	void Core_RewindCapture(void);
	bool Core_RewindStep(void);
	uint32_t Core_RewindDepth(void);

	void Core_SetVolume(float volume);
	float Core_GetVolume(void);
	/* How the V.Flash's 44.1 kHz sound is brought to the output rate:
	 * 0 nearest, 1 linear, 2 cubic. */
	void Core_SetAudioInterpolation(int mode);
	/* Low-pass over the final mix: 0 off, 1 soft, 2 medium, 3 strong. */
	void Core_SetAudioSmoothing(int level);
	void Core_SetMuted(bool muted);
	bool Core_GetMuted(void);

	/* ---- Free camera -----------------------------------------------------
	 * V.Flash: a camera that flies through the 3D scene (position + yaw/pitch,
	 * applied on top of whatever view the game set). V.Smile and V.Smile Baby:
	 * free X/Y panning of the whole picture. Move: x = right, y = up,
	 * z = forward, each in -1..1 times a per-call step. Rotate: yaw to the right
	 * and pitch up, in -1..1 times a per-call step (ignored on the 2D consoles).
	 * Reset returns to the game's own camera. */
	void Core_FreeCamEnable(bool enable);
	bool Core_FreeCamEnabled(void);
	void Core_FreeCamMove(float x, float y, float z);
	void Core_FreeCamRotate(float yaw, float pitch);
	void Core_FreeCamReset(void);
	/* Absolute values (for mouse look in a GUI): yaw / pitch in radians. */
	void Core_FreeCamGet(float* pos3, float* yaw, float* pitch);

	/* ---- V.Flash BIOS without a game -----------------------------------
	 * Boots the V.Flash on its boot ROM with an empty drive; the BIOS shows
	 * its own menu. Needs Core_Init(CONSOLE_VFLASH) first. `bios` is the boot
	 * ROM (file or folder) or NULL to search the usual places. */
	CoreStatus Core_BootBios(const char* bios);
	bool Core_IsBootBios(void);

	/* ---- V.Flash BIOS start-up animation ---------------------------------
	 * It plays at normal speed; with Core_SetAutoSkipIntro(true) every boot is
	 * fast-forwarded. A no-op on the V.Smile family. */
	void Core_SetAutoSkipIntro(bool enable);

	/* ---- Finding the right console ---------------------------------------
	 * Core_PredictConsoles guesses which consoles can run `path`, best first
	 * (extension, ISO 9660 signature, then SHA-1 against the embedded lists). `hint`
	 * is the console the person asked for, if any. With `detect` false only
	 * the hint is returned. Writes up to 3 entries and returns how many. */
	int Core_PredictConsoles(const char* path, Console hint, bool detect, Console out[CONSOLE_COUNT - 1]);

	/* BIOS the auto-open uses for each console (a file or folder, may be "" for
	 * the usual places, and whether the V.Smile real BIOS is wanted). */
	void Core_SetBiosConfig(Console console, const char* path, bool useRealBios);

	/* Runs between Core_Init and loading the game each time the auto-open
	 * (re)starts a console, so the host can apply that console's settings. */
	typedef void (*CorePreOpenHook)(Console console, void* user);
	void Core_SetPreOpenHook(CorePreOpenHook hook, void* user);

	/* Opens `path`, trying the consoles Core_PredictConsoles lists in order
	 * (V.Smile, V.Smile Baby, V.Flash when nothing better is known) until one
	 * accepts it. `requested` may be CONSOLE_NONE. With `fallback` false only
	 * the first candidate is tried. *used receives the console that ended up
	 * running (or the one that failed last). */
	CoreStatus Core_OpenGameAuto(Console requested, const char* path, bool detect, bool fallback, Console* used);

	/* Call every frame for the first seconds after opening: when the game it
	 * opened halts (illegal instruction...) and another console is still
	 * untried, reopens it there and returns true; *status then is the result of
	 * that reopen. Does nothing after the start-up window. */
	bool Core_FallbackIfStuck(CoreStatus* status, Console* used);
	/* True while the console started by the auto-open is inside the window in
	 * which a halt still counts as "wrong console". */
	bool Core_InStartupWindow(void);
	/* Frames run since the game was opened or reset. */
	uint32_t Core_FramesSinceLoad(void);
	/* The consoles already tried for the current game, as a bit per Console. */
	uint32_t Core_TriedConsoles(void);

#ifdef __cplusplus
}
#endif

#endif
