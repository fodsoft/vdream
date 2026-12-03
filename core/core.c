// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "core.h"
#include "cheats.h"
#include "achievements.h"
#include "media.h"
#include "validate.h"
#include "vflash/ge.h"
#include "core_internal.h"
#include "cpuinfo.h"
#include "log.h"
#include "platform.h"
#include "sound.h"
#include "video.h"
#include "vflash/gpu_ge.h"
#include "vflash/vflash.h"
#include "vsmile/vsmile.h"
#include "vsmile/ppu.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#	include <direct.h>
#	define MKDIR(p) _mkdir(p)
#else
#	include <sys/stat.h>
#	define MKDIR(p) mkdir(p, 0755)
#endif

/* V.Smile is fixed at 320x240; V.Flash picks 320..512 x 240..288 by game. */
#define VIDEO_MAX_W (512 * 4) /* V.Flash at its largest internal resolution */
#define VIDEO_MAX_H (288 * 4)

static Console s_console = CONSOLE_NONE;
static bool s_loaded;
static CpuMode s_cpuMode = CPUMODE_JIT;
static CpuMode s_dspMode = CPUMODE_JIT;
static int s_discSpeed = 4;
static Rasterizer s_rasterizer = RASTERIZER_SOFTWARE;
static bool s_nullVideo;
static AudioBackend s_audioBackend = AUDIO_SOFTWARE;
static char		  s_gpuAdapter[160];
static char s_gamePath[1024];
static uint64_t s_gameHash;
static bool s_bootBios;
static uint32_t s_framesSinceLoad;
static bool s_pictureSeen;

/* A game started on the wrong V.Smile model does not halt, it just never draws. */
#define BLANK_SCREEN_FRAMES 420
#define PICTURE_SAMPLE_FRAMES 8
static bool s_freeCam;
static float s_pan[2]; /* V.Smile family: pixels, x right / y down */
static void ApplyPan(void);
static uint64_t s_biosHash;

static const char* const s_backendNames[] = {"opengl",	   "opengles", "vulkan",  "direct3d11",
											 "direct3d12", "metal",	   "software", "null"};
static const char* const s_filterNames[]  = {"nearest", "linear", "fxaa", "xbrz2", "xbrz3", "xbrz4"};

#define COUNT_OF(a) ((int)(sizeof(a) / sizeof((a)[0])))

static bool IsSmile(Console console)
{
	return (console == CONSOLE_VSMILE || console == CONSOLE_VSMILEBABY);
}

const char* Console_Name(Console console)
{
	switch (console)
	{
		case CONSOLE_VSMILE:
			return ("V.Smile");
		case CONSOLE_VSMILEBABY:
			return ("V.Smile Baby");
		case CONSOLE_VFLASH:
			return ("V.Flash");
		default:
			return ("Unknown");
	}
}

const char* Console_Flag(Console console)
{
	switch (console)
	{
		case CONSOLE_VSMILE:
			return ("-vsmile");
		case CONSOLE_VSMILEBABY:
			return ("-vsmilebaby");
		case CONSOLE_VFLASH:
			return ("-vflash");
		default:
			return ("");
	}
}

const char* Console_Key(Console console)
{
	switch (console)
	{
		case CONSOLE_VSMILEBABY:
			return ("VSmileBaby");
		case CONSOLE_VFLASH:
			return ("VFlash");
		default:
			return ("VSmile");
	}
}

uint32_t Console_MaxScale(Console console)
{
	return (console == CONSOLE_VFLASH ? SCALE_MAX_VFLASH : 1);
}

static const char* const s_rasterizerNames[] = {"software", "opengl", "opengles", "vulkan", "d3d11", "d3d12", "null"};

const char* Rasterizer_Name(Rasterizer r)
{
	return ((unsigned)r < (unsigned)COUNT_OF(s_rasterizerNames) ? s_rasterizerNames[r] : s_rasterizerNames[0]);
}

Rasterizer Rasterizer_FromName(const char* name, Rasterizer fallback)
{
	for (int i = 0; name && i < COUNT_OF(s_rasterizerNames); i++)
		if (strcmp(name, s_rasterizerNames[i]) == 0)
			return ((Rasterizer)i);
	return (fallback);
}

static const char* const s_audioNames[] = {"null", "sdl", "cubeb", "software"};

const char* AudioBackend_Name(AudioBackend backend)
{
	return ((unsigned)backend < (unsigned)COUNT_OF(s_audioNames) ? s_audioNames[backend] : s_audioNames[AUDIO_SOFTWARE]);
}

AudioBackend AudioBackend_FromName(const char* name, AudioBackend fallback)
{
	for (int i = 0; name && i < COUNT_OF(s_audioNames); i++)
		if (strcasecmp(name, s_audioNames[i]) == 0)
			return ((AudioBackend)i);
	return (fallback);
}

bool AudioBackend_IsAvailable(AudioBackend backend)
{
	return ((unsigned)backend < (unsigned)AUDIO_BACKEND_COUNT);
}

const char* Console_Group(Console console)
{
	return console == CONSOLE_VFLASH ? "VFlash" : "VSmile";
}

Console Console_FromFlag(const char* flag)
{
	if (!flag)
		return (CONSOLE_NONE);
	for (int c = CONSOLE_VSMILE; c < CONSOLE_COUNT; c++)
	{
		if (strcmp(flag, Console_Flag((Console)c)) == 0)
			return ((Console)c);
	}
	return (CONSOLE_NONE);
}

static int FindName(const char* const* names, int count, const char* name)
{
	if (name)
	{
		for (int i = 0; i < count; i++)
		{
			if (strcasecmp(names[i], name) == 0)
				return (i);
		}
	}
	return (-1);
}

const char* RenderBackend_Name(RenderBackend backend)
{
	return ((unsigned)backend < (unsigned)COUNT_OF(s_backendNames) ? s_backendNames[backend] : s_backendNames[0]);
}

RenderBackend RenderBackend_FromName(const char* name, RenderBackend fallback)
{
	int i = FindName(s_backendNames, COUNT_OF(s_backendNames), name);

	if (i < 0)
	{
		Log_Warn("Config", "Unknown backend '%s', using %s", name ? name : "", RenderBackend_Name(fallback));
		return (fallback);
	}
	return ((RenderBackend)i);
}

const char* ScreenFilter_Name(ScreenFilter filter)
{
	return ((unsigned)filter < (unsigned)COUNT_OF(s_filterNames) ? s_filterNames[filter] : s_filterNames[0]);
}

ScreenFilter ScreenFilter_FromName(const char* name, ScreenFilter fallback)
{
	int i = FindName(s_filterNames, COUNT_OF(s_filterNames), name);

	if (i < 0)
	{
		Log_Warn("Config", "Unknown filter '%s', using %s", name ? name : "", ScreenFilter_Name(fallback));
		return (fallback);
	}
	return ((ScreenFilter)i);
}

static const char* const s_aspectNames[] = {"4:3", "frame", "stretch"};

const char* AspectMode_Name(AspectMode mode)
{
	return (unsigned)mode < (unsigned)COUNT_OF(s_aspectNames) ? s_aspectNames[mode] : s_aspectNames[0];
}

AspectMode AspectMode_FromName(const char* name, AspectMode fallback)
{
	int i = FindName(s_aspectNames, COUNT_OF(s_aspectNames), name);

	return i < 0 ? fallback : (AspectMode)i;
}

bool Core_Init(Console console)
{
	bool ok;

	if (s_console != CONSOLE_NONE)
		Core_Shutdown();

	Log_Init();
	HostCpu_Detect();
	Video_Init(VIDEO_MAX_W, VIDEO_MAX_H);
	Sound_Init(48000, 48000);

	switch (console)
	{
		case CONSOLE_VSMILE:
		case CONSOLE_VSMILEBABY:
			ok = VSmile_Init(console);
			break;
		case CONSOLE_VFLASH:
			ok = VFlash_Init();
			break;
		default:
			ok = false;
			break;
	}
	if (!ok)
	{
		Log_Error("Core", "Failed to initialize %s", Console_Name(console));
		Sound_Shutdown();
		Video_Shutdown();
		return (false);
	}

	s_console = console;
	s_loaded  = false;
	s_bootBios = false;
	s_freeCam  = false;
	s_pan[0] = s_pan[1] = 0;
	Ge_FreeCamEnable(0);
	ApplyPan();
	memset(s_gamePath, 0, sizeof(s_gamePath));
	s_gameHash = s_biosHash = 0;
	Core_SetCpuMode(s_cpuMode);
	if (console == CONSOLE_VFLASH)
	{
		Core_SetDspMode(s_dspMode);
		Core_SetDiscSpeed(s_discSpeed);
	}
	Log_Info("Core", "Initialized %s", Console_Name(console));
	return (true);
}

static void GeSetGpuOff(void);

void Core_Shutdown(void)
{
	Media_Cleanup();
	GeSetGpuOff();
	if (s_console == CONSOLE_NONE)
		return;

	Core_RewindDisable();
	Core_SetBreakHook(NULL);
	Achievements_UnloadGame();
	if (IsSmile(s_console))
		VSmile_Cleanup();
	else
		VFlash_Cleanup();
	Sound_Shutdown();
	Video_Shutdown();
	s_console = CONSOLE_NONE;
	s_loaded  = false;
}

Console Core_GetConsole(void)
{
	return (s_console);
}

bool Core_LoadRom(const char* path, const char* bios, bool useBios)
{
	bool ok;

	Cheat_Clear();
	s_bootBios = false;

	if (s_console == CONSOLE_NONE || !path)
		return (false);

	if (IsSmile(s_console))
	{
		VSmile_SetHleBios(!useBios);
		if (useBios)
		{
			if (bios)
				VSmile_LoadBios(bios);
			else
				VSmile_AutoLoadBios();
		}
		ok = VSmile_LoadRom(path);
	}
	else
	{
		/* No HLE path exists, so the boot ROM is needed whether or not the
		 * caller asked for a "real BIOS". */
		VFlash_SetBios(bios);
		ok = VFlash_LoadDisc(path);
	}
	s_loaded		  = ok;
	s_framesSinceLoad = 0;
	s_pictureSeen	  = false;
	if (ok)
	{
		snprintf(s_gamePath, sizeof(s_gamePath), "%s", path);
		s_gameHash = State_HashFile(IsSmile(s_console) ? path : VFlash_GetDiscImagePath());
		s_biosHash = IsSmile(s_console) ? VSmile_BiosHash() : VFlash_BiosHash();
		Core_RewindDisable();
	}
	return (ok);
}


static bool	  s_homebrew;
static char	  s_gameSha1[41];
static char	  s_fault[160];
static char	  s_tempPath[1024];

void Core_SetHomebrew(bool enable)
{
	s_homebrew = enable;
}

bool Core_GetHomebrew(void)
{
	return (s_homebrew);
}

static char s_dataDir[1100];

const char* Core_GetDataDir(void)
{
	return (s_dataDir);
}

static bool PathExists(const char* path)
{
	FILE* f = fopen(path, "rb");

	if (f)
		fclose(f);
	return (f != NULL);
}

static bool DirWritable(const char* dir)
{
	char probe[1300];
	FILE* f;

	snprintf(probe, sizeof(probe), "%s/.vdream_write_test", dir);
	f = fopen(probe, "wb");
	if (!f)
		return (false);
	fclose(f);
	remove(probe);
	return (true);
}

/* mkdir -p, for a path with either slash. */
static void MakeDirs(const char* path)
{
	char tmp[1200];

	snprintf(tmp, sizeof(tmp), "%s", path);
	for (char* p = tmp + 1; *p; p++)
	{
		if (*p != '/' && *p != '\\')
			continue;
		*p = 0;
		MKDIR(tmp);
		*p = '/';
	}
	MKDIR(tmp);
}

void Core_ResolveDataDir(const char* installDir, char* out, size_t size)
{
	char dir[1200], marker[1300];
	const char* install = installDir ? installDir : "";
	size_t n			= strlen(install);

	if (!size)
		return;
	snprintf(dir, sizeof(dir), "%s", install);
	while (n > 1 && (dir[n - 1] == '/' || dir[n - 1] == '\\'))
		dir[--n] = 0;
	snprintf(marker, sizeof(marker), "%s/portable.txt", dir);
	if (n == 0)
		snprintf(dir, sizeof(dir), ".");
	else if (!PathExists(marker))
	{
#ifdef _WIN32
		const char* appData = getenv("APPDATA");

		if (appData && *appData)
			snprintf(dir, sizeof(dir), "%s/VDream", appData);
#elif defined(__APPLE__)
		const char* home = getenv("HOME");

		if (!DirWritable(dir) && home && *home)
			snprintf(dir, sizeof(dir), "%s/Library/Application Support/VDream", home);
#else
		if (!DirWritable(dir))
		{
			const char* xdg	 = getenv("XDG_DATA_HOME");
			const char* home = getenv("HOME");

			if (xdg && *xdg)
				snprintf(dir, sizeof(dir), "%s/VDream", xdg);
			else if (home && *home)
				snprintf(dir, sizeof(dir), "%s/.local/share/VDream", home);
		}
#endif
	}
	MakeDirs(dir);
	snprintf(out, size, "%s/", dir);
}

void Core_SetDataDir(const char* dir)
{
	char saves[1100];
	size_t n = dir ? strlen(dir) : 0;

	snprintf(s_dataDir, sizeof(s_dataDir), "%s", dir ? dir : "");
	Validate_SetDataDir(dir);
	/* the V.Flash's memory card and system flash live in <dir>/saves */
	if (n && n < sizeof(saves) - 8)
		snprintf(saves, sizeof(saves), "%s%ssaves", dir, dir[n - 1] == '/' || dir[n - 1] == '\\' ? "" : "/");
	else
		saves[0] = 0;
	VFlash_SetSaveDir(saves);
}

const char* Core_GetGameSha1(void)
{
	return (s_gameSha1);
}

bool Core_HasRealBios(void)
{
	if (s_console == CONSOLE_NONE)
		return (false);
	return (IsSmile(s_console) ? !VSmile_GetHleBios() && VSmile_BiosHash() != 0 : s_loaded);
}

const char* Core_StatusText(CoreStatus status)
{
	switch (status)
	{
		case CORE_OK:
			return ("OK");
		case CORE_ERR_NO_CONSOLE:
			return ("No console is selected.");
		case CORE_ERR_FILE:
			return ("The file could not be opened. Check that it exists and that you can read it.");
		case CORE_ERR_NOTHING_IN_ARCHIVE:
			return ("The archive does not contain a game for this console. Only .bin / .rom / .vsm files "
					"(V.Smile) or .cue / .bin / .iso / .chd discs (V.Flash) are used.");
		case CORE_ERR_ARCHIVE:
			return ("The archive could not be unpacked. It may be damaged, password protected, or the disk is full.");
		case CORE_ERR_UNSUPPORTED:
			return ("This build of V.Dream was compiled without support for that kind of file.");
		case CORE_ERR_UNKNOWN_GAME:
			return ("This file is not in the list of known games for this console. It may be a bad dump, a modified "
					"game or a different console's game. To run homebrew, use Run Homebrew or the -homebrew flag.");
		case CORE_ERR_UNREADABLE:
			return ("The game could not be read to check it. The file may be corrupt.");
		case CORE_ERR_NO_BIOS:
			return ("The BIOS file is missing. Put it where Settings > BIOS points to, or in the bios folder.");
		case CORE_ERR_LOAD:
			return ("This might not be a valid game or BIOS, or it may be corrupt.");
	}
	return ("");
}

const char* Core_GetFault(void)
{
	if (s_console == CONSOLE_NONE || !s_loaded)
		return (NULL);
	if (IsSmile(s_console) && VSmile_IsHalted())
	{
		snprintf(s_fault, sizeof(s_fault), "%s", VSmile_GetHaltReason());
		return (s_fault);
	}
	if (IsSmile(s_console) && !s_pictureSeen && s_framesSinceLoad >= BLANK_SCREEN_FRAMES)
	{
		snprintf(s_fault, sizeof(s_fault), "%s", "The game drew nothing; it may belong to another console");
		return (s_fault);
	}
	return (NULL);
}

bool Core_IsBootBios(void)
{
	return (s_console == CONSOLE_VFLASH && s_loaded && s_bootBios);
}

CoreStatus Core_BootBios(const char* bios)
{
	if (s_console != CONSOLE_VFLASH)
		return (CORE_ERR_NO_CONSOLE);
	VFlash_SetBios(bios);
	if (!VFlash_BiosPresent())
		return (CORE_ERR_NO_BIOS);
	if (!VFlash_LoadDisc(NULL))
		return (CORE_ERR_LOAD);
	s_loaded		  = true;
	s_bootBios		  = true;
	s_framesSinceLoad = 0;
	s_pictureSeen	  = false;
	s_gameSha1[0]	  = 0;
	snprintf(s_gamePath, sizeof(s_gamePath), "%s", "BIOS menu");
	s_gameHash = 0;
	s_biosHash = VFlash_BiosHash();
	Core_RewindDisable();
	return (CORE_OK);
}

void Core_SetAutoSkipIntro(bool enable)
{
	VFlash_SetAutoSkipIntro(enable);
}

CoreStatus Core_OpenGame(const char* path, const char* bios, bool useBios)
{
	s_bootBios = false;
	MediaStatus ms;

	s_gameSha1[0] = 0;
	if (s_console == CONSOLE_NONE)
		return (CORE_ERR_NO_CONSOLE);
	if (!path || !*path)
		return (CORE_ERR_FILE);

	ms = Media_Resolve(s_console, path, s_tempPath, sizeof(s_tempPath));
	switch (ms)
	{
		case MEDIA_OK:
			break;
		case MEDIA_NOT_FOUND:
			return (CORE_ERR_FILE);
		case MEDIA_NOTHING_USEFUL:
			return (CORE_ERR_NOTHING_IN_ARCHIVE);
		case MEDIA_UNSUPPORTED:
			return (CORE_ERR_UNSUPPORTED);
		default:
			return (CORE_ERR_ARCHIVE);
	}

	if (!s_homebrew)
	{
		switch (Validate_Game(s_console, s_tempPath, s_gameSha1))
		{
			case VALIDATE_UNKNOWN:
				Media_Cleanup();
				return (CORE_ERR_UNKNOWN_GAME);
			case VALIDATE_UNREADABLE:
				Media_Cleanup();
				return (CORE_ERR_UNREADABLE);
			default:
				break;
		}
	}

	if (!IsSmile(s_console))
	{
		VFlash_SetBios(bios);
		if (!VFlash_BiosPresent())
		{
			Media_Cleanup();
			return (CORE_ERR_NO_BIOS);
		}
	}
	if (!Core_LoadRom(s_tempPath, bios, useBios))
	{
		Media_Cleanup();
		return (CORE_ERR_LOAD);
	}
	/* Core_LoadRom recorded the unpacked file; the user's own path is what
	 * save states and the library know the game by. */
	snprintf(s_gamePath, sizeof(s_gamePath), "%s", path);
	if (IsSmile(s_console) && useBios && !Core_HasRealBios())
	{
		/* Asked for the real BIOS and none could be read. */
		s_loaded = false;
		Media_Cleanup();
		return (CORE_ERR_NO_BIOS);
	}
	return (CORE_OK);
}


bool Core_DebugRenderView(DebugView view, uint32_t param, uint32_t* out, uint32_t capacityPixels, uint32_t* width,
						  uint32_t* height, char* info, size_t infoSize)
{
	if (info && infoSize)
		info[0] = 0;
	if (!IsSmile(s_console) || !s_loaded || !out)
	{
		if (info && infoSize)
			snprintf(info, infoSize, "Start a V.Smile or V.Smile Baby game to see its sprites and tiles");
		return (false);
	}
	return (PPU_DebugRender((int)view, param, out, capacityPixels, width, height, info, infoSize));
}

bool Core_DebugRenderMemory(uint32_t address, uint32_t width, uint32_t height, int format, uint32_t* out)
{
	if (s_console != CONSOLE_VFLASH || !s_loaded || !out)
		return (false);
	return (VFlash_DebugRenderMemory(address, (int)width, (int)height, format, out));
}

void Core_Debug3DEnable(bool enable)
{
	Ge_CaptureEnable(enable ? 1 : 0);
}

uint32_t Core_Debug3DDrawCount(void)
{
	return (Ge_CaptureDrawCount());
}

bool Core_Debug3DDrawInfo(uint32_t index, Core3DDraw* out)
{
	const GeCapDraw* d = Ge_CaptureDraw(index);

	if (!d || !out)
		return (false);
	out->triangles = d->tris;
	out->kind	   = d->op;
	out->ySign	   = d->ysign;
	out->surface   = d->surface;
	out->texWidth  = d->tex_bpp ? 8u << (d->tex_fmt & 7) : 0;
	out->texHeight = d->tex_bpp ? 8u << (d->tex_fmt >> 3 & 7) : 0;
	return (true);
}

uint32_t Core_Debug3DGetVertices(uint32_t index, bool worldSpace, Core3DVertex* out, uint32_t maxVertices)
{
	const GeCapDraw* d = Ge_CaptureDraw(index);
	const GeCapVert* v;
	uint32_t		 n;

	if (!d || !out)
		return (0);
	v = Ge_CaptureVerts(d->first);
	n = d->tris * 3 < maxVertices ? d->tris * 3 : maxVertices;
	for (uint32_t i = 0; v && i < n; i++)
	{
		const float* p = worldSpace ? v[i].w : v[i].p;
		uint32_t	 c = v[i].c;
		uint32_t	 r = (c & 31) << 3, g = (c >> 5 & 31) << 3, b = (c >> 10 & 31) << 3;

		out[i].pos[0] = p[0];
		out[i].pos[1] = p[1];
		out[i].pos[2] = p[2];
		out[i].uv[0]  = v[i].u;
		out[i].uv[1]  = v[i].v;
		out[i].rgba	  = 0xFF000000u | (r | r >> 5) | (g | g >> 5) << 8 | (b | b >> 5) << 16;
	}
	return (n);
}

bool Core_Debug3DGetTexture(uint32_t index, uint32_t* rgba, uint32_t maxPixels, uint32_t* width, uint32_t* height)
{
	return (Ge_CaptureTexture(Ge_CaptureDraw(index), rgba, maxPixels, width, height) != 0);
}

bool Core_SetMemoryCard(const char* path)
{
	if (s_console != CONSOLE_VFLASH)
		return (false);
	VFlash_SetCard(path);
	return (true);
}

bool Core_SetSystemFlash(const char* path)
{
	if (s_console != CONSOLE_VFLASH)
		return (false);
	VFlash_SetSysFlash(path);
	return (true);
}

static uint32_t s_internalScale = 1;
static bool		s_stretchVideo;

uint32_t Core_GetMaxInternalResolution(void)
{
	if (s_console != CONSOLE_NONE && s_console != CONSOLE_VFLASH)
		return (1);
	return (s_rasterizer == RASTERIZER_SOFTWARE || s_rasterizer == RASTERIZER_NULL ? 1 : Console_MaxScale(CONSOLE_VFLASH));
}

void Core_SetInternalResolution(uint32_t scale)
{
	uint32_t max = Core_GetMaxInternalResolution();

	s_internalScale = scale < 1 ? 1 : scale > max ? max : scale;
	if (s_console == CONSOLE_VFLASH)
		VFlash_SetInternalScale(s_internalScale);
}

void Core_SetTextureFilter(int mode)
{
	Ge_SetTextureFilter(mode);
}



uint32_t Core_GetInternalResolution(void)
{
	return (s_internalScale);
}

void Core_SetStretchVideo(bool enable)
{
	s_stretchVideo = enable;
	if (s_console == CONSOLE_VFLASH)
		VFlash_SetStretchVideo(enable);
}

bool Core_GetStretchVideo(void)
{
	return (s_stretchVideo);
}

bool Core_IsRomLoaded(void)
{
	return (s_loaded);
}

/* ---- free camera ---- */

static void ApplyPan(void)
{
	PPU_SetFreeCam(s_freeCam ? (int)(s_pan[0] + (s_pan[0] < 0 ? -0.5f : 0.5f)) : 0,
				   s_freeCam ? (int)(s_pan[1] + (s_pan[1] < 0 ? -0.5f : 0.5f)) : 0);
}

void Core_FreeCamEnable(bool enable)
{
	s_freeCam = enable;
	Ge_FreeCamEnable(enable);
	if (!enable)
		s_pan[0] = s_pan[1] = 0;
	ApplyPan();
}

bool Core_FreeCamEnabled(void)
{
	return (s_freeCam);
}

void Core_FreeCamMove(float x, float y, float z)
{
	if (!s_freeCam)
		return;
	if (s_console == CONSOLE_VFLASH)
		Ge_FreeCamMove(x, y, z);
	else
	{
		/* Two dimensions: forward / back pan like up / down. */
		s_pan[0] += x * 3.0f;
		s_pan[1] -= (y + z) * 3.0f;
		ApplyPan();
	}
}

void Core_FreeCamRotate(float yaw, float pitch)
{
	if (s_freeCam && s_console == CONSOLE_VFLASH)
		Ge_FreeCamRotate(yaw, pitch);
}

void Core_FreeCamReset(void)
{
	s_pan[0] = s_pan[1] = 0;
	Ge_FreeCamReset();
	ApplyPan();
}

void Core_FreeCamGet(float* pos3, float* yaw, float* pitch)
{
	if (s_console == CONSOLE_VFLASH)
		Ge_FreeCamGet(pos3, yaw, pitch);
	else
	{
		if (pos3)
		{
			pos3[0] = s_pan[0];
			pos3[1] = -s_pan[1];
			pos3[2] = 0;
		}
		if (yaw)
			*yaw = 0;
		if (pitch)
			*pitch = 0;
	}
}

uint32_t Core_FramesSinceLoad(void)
{
	return (s_framesSinceLoad);
}

static bool FrameHasPicture(Frame frame)
{
	size_t count = (size_t)frame.width * frame.height;

	for (size_t i = 0; frame.pixels && i < count; i++)
		if (frame.pixels[i] & 0x00FFFFFFu)
			return (true);
	return (false);
}

void Core_RunFrame(void)
{
	if (!s_loaded)
		return;
	s_framesSinceLoad++;
	Achievements_DoFrame();
	if (IsSmile(s_console))
	{
		VSmile_RunFrame();
		if (s_nullVideo)
			s_pictureSeen = true; /* nothing is drawn on purpose */
		else if (!s_pictureSeen && s_framesSinceLoad % PICTURE_SAMPLE_FRAMES == 0)
			s_pictureSeen = FrameHasPicture(Video_GetFrame());
	}
	else
		VFlash_RunFrame();
	Cheat_Apply();
}

void Core_Reset(void)
{
	if (s_console == CONSOLE_NONE)
		return;
	s_framesSinceLoad = 0;
	s_pictureSeen	  = false;
	Core_RewindDisable();
	Achievements_Reset();
	if (IsSmile(s_console))
		VSmile_Reset();
	else
		VFlash_Reset();
}

void Core_SetPause(bool paused)
{
	if (s_console == CONSOLE_NONE)
		return;
	if (IsSmile(s_console))
		VSmile_SetPause(paused);
	else
		VFlash_SetPause(paused);
}

bool Core_GetPaused(void)
{
	if (s_console == CONSOLE_NONE)
		return (false);
	return (IsSmile(s_console) ? VSmile_GetPaused() : VFlash_GetPaused());
}

void Core_Step(void)
{
	if (!s_loaded)
		return;
	if (IsSmile(s_console))
	{
		VSmile_Step();
		VSmile_RunFrame();
	}
	else
		VFlash_Step();
}

Frame Core_GetFrame(void)
{
	return (Video_GetFrame());
}

uint32_t Core_GetAudio(int16_t* out, uint32_t maxFrames)
{
	return (Sound_Pull(out, maxFrames));
}

uint32_t Core_GetSampleRate(void)
{
	return (Sound_GetRate());
}

void Core_SetInputPort(uint32_t port, uint32_t mask)
{
	if (!s_loaded)
		return;
	if (IsSmile(s_console))
		VSmile_SetInput(port, mask);
	else if (port == 0)
		VFlash_SetInput(mask);
}

void Core_SetInput(uint32_t mask)
{
	Core_SetInputPort(0, mask);
}

void Core_SetPortConnected(uint32_t port, bool connected)
{
	if (IsSmile(s_console))
		VSmile_SetPortConnected(port, connected);
}

void Core_SetCpuMode(CpuMode mode)
{
	s_cpuMode = mode;
	if (IsSmile(s_console))
		VSmile_SetJit(mode == CPUMODE_JIT);
	else if (s_console == CONSOLE_VFLASH)
		VFlash_SetFastPath(mode == CPUMODE_JIT);
}

CpuMode Core_GetCpuMode(void)
{
	return (s_cpuMode);
}

void Core_SetDspMode(CpuMode mode)
{
	s_dspMode = mode;
	VFlash_SetDspRecompiler(mode == CPUMODE_JIT);
}

CpuMode Core_GetDspMode(void)
{
	return (s_dspMode);
}

void Core_SetDiscSpeed(int multiplier)
{
	s_discSpeed = multiplier < 1 ? 1 : multiplier > 64 ? 64 : multiplier;
	VFlash_SetDiscSpeed(s_discSpeed);
}

int Core_GetDiscSpeed(void)
{
	return (s_discSpeed);
}

void Core_SetPreloadDisc(bool enable)
{
	VFlash_SetPreloadDisc(enable);
}

static void GeSetGpuOff(void)
{
	Ge_SetGpu(0);
	GpuGe_Close();
	s_gpuAdapter[0] = 0;
}

static bool GpuApiOf(Rasterizer r, GpuGeApi* api)
{
	switch (r)
	{
		case RASTERIZER_OPENGL:
			*api = GPUGE_API_OPENGL;
			return true;
		case RASTERIZER_OPENGLES:
			*api = GPUGE_API_GLES;
			return true;
		case RASTERIZER_VULKAN:
			*api = GPUGE_API_VULKAN;
			return true;
		case RASTERIZER_D3D11:
			*api = GPUGE_API_D3D11;
			return true;
		case RASTERIZER_D3D12:
			*api = GPUGE_API_D3D12;
			return true;
		default:
			return false;
	}
}

bool Core_IsRasterizerAvailable(Rasterizer r)
{
	GpuGeApi api;

	if (r == RASTERIZER_SOFTWARE || r == RASTERIZER_NULL)
		return true;
	return GpuApiOf(r, &api) && GpuGe_ListAdapters(api, NULL, 0) > 0;
}

int Core_ListGpuAdapters(Rasterizer r, char* out, size_t size)
{
	GpuGeApi api;

	if (out && size)
		out[0] = 0;
	return GpuApiOf(r, &api) ? GpuGe_ListAdapters(api, out, size) : 0;
}

const char* Core_GetGpuName(void)
{
	return (Ge_GpuActive() ? GpuGe_DeviceName() : "");
}

void Core_GpuCheckReport(char* out, size_t size)
{
	Ge_GpuCheckReport(out, size);
}

Rasterizer Core_SetRasterizer(Rasterizer r, const char* adapter)
{
	GpuGeApi api;

	if (r == s_rasterizer && GpuApiOf(r, &api) && Ge_GpuActive() && adapter && !strcmp(adapter, s_gpuAdapter))
		return (r);
	Ge_SetGpu(0);
	GpuGe_Close();
	s_gpuAdapter[0] = 0;
	if (GpuApiOf(r, &api))
	{
		if (GpuGe_Open(api, adapter) && Ge_SetGpu(1))
			snprintf(s_gpuAdapter, sizeof(s_gpuAdapter), "%s", adapter ? adapter : "");
		else
		{
			Log_Warn("Core", "The %s renderer could not start, using the software renderer (x1 only)", Rasterizer_Name(r));
			GpuGe_Close();
			r = RASTERIZER_SOFTWARE;
		}
	}
	else if (r != RASTERIZER_SOFTWARE && r != RASTERIZER_NULL)
	{
		Log_Warn("Core", "The %s renderer is not available in this version, using the software renderer (x1 only)",
				 Rasterizer_Name(r));
		r = RASTERIZER_SOFTWARE;
	}
	s_rasterizer = r;
	if (s_internalScale > Core_GetMaxInternalResolution())
		Core_SetInternalResolution(Core_GetMaxInternalResolution());
	return (s_rasterizer);
}

Rasterizer Core_GetRasterizer(void)
{
	return (s_rasterizer);
}

void Core_SetNullVideo(bool enable)
{
	s_nullVideo = enable;
	Video_SetNull(enable);
}

bool Core_GetNullVideo(void)
{
	return (s_nullVideo);
}

void Core_SetAudioBackend(AudioBackend backend)
{
	s_audioBackend = AudioBackend_IsAvailable(backend) ? backend : AUDIO_SOFTWARE;
}

AudioBackend Core_GetAudioBackend(void)
{
	return (s_audioBackend);
}

bool Core_IsJitAvailable(void)
{
	if (s_console == CONSOLE_VFLASH)
		return (true);
	return (IsSmile(s_console) && VSmile_IsJitAvailable());
}

double Core_GetFrameRate(void)
{
	/* 27 MHz / (1716 cycles * 262 lines) for the V.Smile family; the V.Flash
	 * video engine is paced at a flat 60 Hz. */
	return (s_console == CONSOLE_VFLASH ? 60.0 : 27000000.0 / (1716.0 * 262.0));
}

const char* Core_GetGamePath(void)
{
	return (s_gamePath);
}

void Core_SetFrameSkip(uint32_t skip)
{
	Video_SetFrameSkip(skip);
}

uint32_t Core_GetFrameSkip(void)
{
	return (Video_GetFrameSkip());
}

void Core_SetVolume(float volume)
{
	Sound_SetVolume(volume);
}

void Core_SetAudioInterpolation(int mode)
{
	Sound_SetInterpolation(mode <= 0 ? SOUND_INTERP_NEAREST : mode == 1 ? SOUND_INTERP_LINEAR : SOUND_INTERP_CUBIC);
}

void Core_SetAudioSmoothing(int level)
{
	Sound_SetSmoothing(level);
}

float Core_GetVolume(void)
{
	return (Sound_GetVolume());
}

void Core_SetMuted(bool muted)
{
	Sound_SetMuted(muted);
}

bool Core_GetMuted(void)
{
	return (Sound_GetMuted());
}

void Core_SetBreakHook(CoreBreakHook hook)
{
	if (IsSmile(s_console))
		VSmile_SetBreakHook(hook);
}

bool Core_ConsumeBreak(void)
{
	if (IsSmile(s_console))
		return (VSmile_ConsumeBreak());
	return (s_console == CONSOLE_VFLASH && VFlash_ConsumeBreak());
}

/* ----------------------------------------------------------- state glue */

void Core_MachineSave(SaveStateWriter write)
{
	if (IsSmile(s_console))
		VSmile_SaveState(write);
	else
		VFlash_SaveState(write);
}

bool Core_MachineLoad(SaveStateReader read)
{
	return (IsSmile(s_console) ? VSmile_LoadState(read) : VFlash_LoadState(read));
}

uint32_t Core_MachineSignature(void)
{
	return (IsSmile(s_console) ? VSmile_StateSignature() : VFlash_StateSignature());
}

/* Whatever sound was queued belongs to the moment before the load. */
void Core_AfterStateLoad(void)
{
	uint32_t drained;
	int16_t scratch[512 * 2];

	do
		drained = Sound_Pull(scratch, 512);
	while (drained == 512);
}

uint64_t Core_GetGameHash(void)
{
	return (s_gameHash);
}

uint64_t Core_GetBiosHash(void)
{
	return (s_biosHash);
}
