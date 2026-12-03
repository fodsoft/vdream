// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

/* Standalone launcher. Everything it has to say goes to the terminal; it
 * never opens a dialog, so it behaves the same from a shell, a script or the
 * Qt frontend that spawns it as an external process. */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include "config.h"
#include "core.h"
#include "cpuinfo.h"
#include "debugger.h"
#include "input.h"
#include "log.h"
#include "platform.h"
#include "render.h"
#include "settings.h"
#include "threads.h"
#include "scaler.h"
#include "trace.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#define AUDIO_PULL_FRAMES 1024
#define BASE_W 320
#define BASE_H 240
#define MAX_CATCHUP 16
#define UNLIMITED_SLICE_NS 12000000ull
#define NUM_SLOTS 10

typedef struct
{
	Console console;
	const char* romPath;
	const char* biosPath;
	const char* cardPath;
	const char* iniPath;
	const char* trace;
	bool help, debug, homebrew, bootBios;
	int resolution, fullscreen, speed; /* 0 / -1: not given */
	int backend, filter;					   /* -1: not given */
} Args;

typedef struct
{
	RenderBackend backend;
	ScreenFilter filter;
	AspectMode aspect;
	int resolution; /* internal resolution of the console's renderer (V.Flash) */
	Rasterizer rasterizer;
	char gpuAdapter[160];
	bool stretchVideo;
	int textureFilter;
	bool fullscreen, integer, vsync, showFps;
	int volume;
	bool muted;
	bool nullVideo;
	AudioBackend audioBackend;
	CpuMode cpuMode, dspMode;
	int discSpeed;
	bool preloadDisc;
	int speed, fastForwardSpeed, slowSpeed;
	uint32_t frameSkip;
	bool pauseOnFocusLoss;
	int threads;
	bool skipIntro;
	char device[160]; /* "" = follow the system's default output */
	int interpolation, smoothing;
	int rewindSeconds;
	char statesDir[800], shotsDir[800];
} Settings;

typedef struct
{
	SDL_Window* window;
	SDL_AudioStream* audio;
	SDL_AudioDeviceID audioPhys; /* the physical device the stream was opened on, 0 = default */
	Settings cfg;
	const Args* args;
	Console console; /* what is running; the auto-open may change it */
	bool bootBios;
	char ownedPath[1100];
	int slot;
	int speed; /* percent, the base the hotkeys change */
	bool running;
	bool focusPaused; /* paused by losing focus, not by the user */
	bool faultShown;  /* the "game stopped" popup was already shown */
	char iniPath[1100];
	long long iniStamp; /* modification time of the ini, to notice edits */
	uint64_t nextIniCheck;
	Scaler* scaler;
	const char* base;
	Frame shown;	 /* the frame as drawn: native or upscaled */
	bool frameDirty; /* the picture must be rescaled before the next draw */
	bool debugQuit;
} App;

static const int s_speedSteps[] = {25, 50, 75, 100, 125, 150, 200, 300, 400, 800};

/* ------------------------------------------------------------ arguments */

static void PrintUsage(FILE* out, const char* exe)
{
	fprintf(out,
			"Usage: %s -vsmile|-vsmilebaby|-vflash <rom_or_disc> [options]\n"
			"\n"
			"  -vsmile       V.Smile cartridge (.bin .rom .vsm)\n"
			"  -vsmilebaby   V.Smile Baby cartridge (.bin .rom .vsm)\n"
			"  -vflash       V.Flash disc (.cue .bin .iso .chd)\n"
			"  -bootbios     V.Flash: start the BIOS with no disc (it shows its own menu)\n"
			"                Any of them may also be inside a .zip .7z .rar .tar.* archive.\n"
			"                The console flag may be left out: it is then guessed from the file\n"
			"                (unless [Emulation] AutoDetectConsole is false). A game that stops at\n"
			"                once on the wrong console is retried on the next one.\n"
			"  -homebrew     skip the check of the game against the known-game lists (homebrew, test ROMs)\n"
			"  -bios <path>  V.Smile: use a real BIOS instead of the built-in HLE one\n"
			"                V.Flash: boot ROM file or folder (70004.bin), required\n"
			"  -card <file>  V.Flash: memory card image (8 MB, made if missing; default saves/memcard.bin)\n"
			"  -res <n>      V.Flash: internal resolution, the 3D engine draws n times larger (max %d;\n"
			"                needs the GPU renderer, the software one stays at native x1)\n"
			"  -fullscreen   start in full screen\n"
			"  -backend <n>  opengl, opengles, vulkan, direct3d11, direct3d12, metal, software, null\n"
			"  -filter <n>   nearest, linear, fxaa, xbrz2, xbrz3, xbrz4\n"
			"  -speed <pct>  emulation speed in percent (100 = native)\n"
			"  -ini <file>   settings file (default: vdcore.ini next to the program)\n"
			"  -debug        start paused with the terminal debugger ('help' lists commands)\n"
			"  -trace <list> machine diagnostics on stderr: cpu,mmu,hw,gfx,disc,dsp,audio or all\n"
			"  -h, --help    show this help\n"
			"\n"
			"Every control, hotkey and option can be changed in vdcore.ini. By default:\n"
			"arrows, Z/X/C/V = red/yellow/blue/green, Enter, H help, Backspace exit, A ABC.\n"
			"Baby: Z X C V B, A cloud, S ball, 1-3 mode. Gamepads work automatically; a\n"
			"second one plugs in player 2. Esc pause, F1 reset, F5/F7 save/load state,\n"
			"F6/F8 slot, R rewind, Tab fast forward, F10 frame advance, F11 full screen,\n"
			"F12 screenshot. Drop a file on the window to load it.\n",
			exe, SCALE_MAX_VFLASH);
}

/* Returns false and prints why when the command line cannot be used. */
static bool ParseArgs(int argc, char** argv, Args* args)
{
	memset(args, 0, sizeof(*args));
	args->fullscreen = -1;
	args->backend	 = -1;
	args->filter	 = -1;
	for (int i = 1; i < argc; i++)
	{
		Console flag = Console_FromFlag(argv[i]);
		bool more	 = i + 1 < argc;

		if (flag != CONSOLE_NONE)
			args->console = flag;
		else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help"))
			args->help = true;
		else if (!strcmp(argv[i], "-bios") && more)
			args->biosPath = argv[++i];
		else if (!strcmp(argv[i], "-card") && more)
			args->cardPath = argv[++i];
		else if (!strcmp(argv[i], "-ini") && more)
			args->iniPath = argv[++i];
		else if (!strcmp(argv[i], "-trace") && more)
			args->trace = argv[++i];
		else if (!strcmp(argv[i], "-res") && more)
			args->resolution = SDL_atoi(argv[++i]);
		else if (!strcmp(argv[i], "-homebrew"))
			args->homebrew = true;
		else if (!strcmp(argv[i], "-bootbios"))
			args->bootBios = true;
		else if (!strcmp(argv[i], "-speed") && more)
			args->speed = SDL_atoi(argv[++i]);
		else if (!strcmp(argv[i], "-backend") && more)
			args->backend = (int)RenderBackend_FromName(argv[++i], RENDER_OPENGL);
		else if (!strcmp(argv[i], "-filter") && more)
			args->filter = (int)ScreenFilter_FromName(argv[++i], FILTER_LINEAR);
		else if (!strcmp(argv[i], "-fullscreen"))
			args->fullscreen = 1;
		else if (!strcmp(argv[i], "-debug"))
			args->debug = true;
		else if (argv[i][0] != '-')
			args->romPath = argv[i];
		else
		{
			fprintf(stderr, "Unknown option or missing value: %s\n\n", argv[i]);
			return (false);
		}
	}
	if (args->help)
		return (true);
	if (args->bootBios)
	{
		/* The BIOS menu only exists on the V.Flash. */
		if (args->console != CONSOLE_NONE && args->console != CONSOLE_VFLASH)
		{
			fprintf(stderr, "-bootbios only works with the V.Flash.\n\n");
			return (false);
		}
		args->console = CONSOLE_VFLASH;
		return (true);
	}
	if (!args->romPath)
	{
		fprintf(stderr, "%s\n\n",
				args->console == CONSOLE_NONE ? "No console or ROM given." : "No ROM or disc path given.");
		return (false);
	}
	/* A missing console flag is resolved in main(), once the settings file is
	 * known: it is guessed unless [Emulation] AutoDetectConsole is off. */
	return (true);
}

static void ParseTrace(const char* list)
{
	char buf[128];
	char* tok;

	snprintf(buf, sizeof(buf), "%s", list);
	for (tok = strtok(buf, ","); tok; tok = strtok(NULL, ","))
	{
		if (!strcmp(tok, "all"))
			Trace_SetMask(0xffffffffu);
		else if (Trace_ChannelFromName(tok) >= 0)
			Trace_SetChannel((TraceChannel)Trace_ChannelFromName(tok), 1);
		else
			Log_Warn("Main", "Unknown trace channel '%s'", tok);
	}
}

/* ------------------------------------------------------------- settings */

static int Clamp(int v, int lo, int hi)
{
	return (v < lo ? lo : v > hi ? hi : v);
}

#define DEFAULT_WINDOW_SCALE 3

static void LoadSettings(Settings* s, Console console, const Args* args, const char* base)
{
	char defStates[800], defShots[800];
	char key[64];
	ConsoleSettings c;

	ConsoleSettings_Load(console, &c);
	s->backend			= c.backend;
	s->filter			= c.filter;
	s->aspect			= c.aspect;
	s->resolution		= c.resolution;
	s->stretchVideo		= c.stretchVideo;
	s->textureFilter	= c.textureFilter;
	s->fullscreen		= c.fullscreen;
	s->integer			= c.integerScale;
	s->vsync			= c.vsync;
	s->showFps			= c.showFps;
	s->nullVideo		= c.nullVideo;
	s->audioBackend		= c.audioBackend;
	s->volume			= c.volume;
	s->muted			= c.muted;
	s->cpuMode			= c.cpuMode;
	s->dspMode			= c.dspMode;
	s->discSpeed		= c.discSpeed;
	s->preloadDisc		= c.preloadDisc;
	s->rasterizer		= c.rasterizer;
	snprintf(s->gpuAdapter, sizeof(s->gpuAdapter), "%s", c.gpuAdapter);
	s->speed			= c.speed;
	s->fastForwardSpeed = c.fastForwardSpeed;
	s->slowSpeed		= c.slowSpeed;
	s->frameSkip		= c.frameSkip;
	s->pauseOnFocusLoss = c.pauseOnFocusLoss;
	s->threads			= c.threads;
	s->skipIntro		= c.skipIntro;
	snprintf(s->device, sizeof(s->device), "%s", c.device);
	s->interpolation = c.interpolation;
	s->smoothing	 = c.smoothing;
	/* Rewind costs memory and time per frame, which a V.Flash (16 MB of RAM
	 * to snapshot) cannot always spare, so it is off there by default. */
	snprintf(key, sizeof(key), "Rewind.%s", Console_Key(console));
	s->rewindSeconds = Clamp(Config_GetInt("Emulation", key, console == CONSOLE_VFLASH ? 0 : 20), 0, 120);
	for (int k = CONSOLE_VSMILE; k < CONSOLE_COUNT; k++)
	{
		snprintf(key, sizeof(key), "Rewind.%s", Console_Key((Console)k));
		Config_GetInt("Emulation", key, k == CONSOLE_VFLASH ? 0 : 20);
		/* Every console's group is written once so the file is complete. */
		{
			ConsoleSettings scratch;

			ConsoleSettings_Load((Console)k, &scratch);
		}
	}

	snprintf(defStates, sizeof(defStates), "%sstates", base);
	snprintf(defShots, sizeof(defShots), "%sscreenshots", base);
	snprintf(s->statesDir, sizeof(s->statesDir), "%s", Config_GetString("Paths", "States", defStates));
	snprintf(s->shotsDir, sizeof(s->shotsDir), "%s", Config_GetString("Paths", "Screenshots", defShots));
	for (int k = CONSOLE_VSMILE; k < CONSOLE_COUNT; k++)
	{
		snprintf(key, sizeof(key), "Use.%s", Console_Key((Console)k));
		Config_GetString("Bios", Console_Key((Console)k), "");
		Config_GetBool("Bios", key, k == CONSOLE_VFLASH);
	}
	Config_GetBool("Emulation", "AutoDetectConsole", true);
	Config_GetBool("Emulation", "AutoFallback", true);

	/* Command line wins over the file without being written to it. */
	if (args->backend >= 0)
		s->backend = (RenderBackend)args->backend;
	if (s->backend == RENDER_NULL)
		s->nullVideo = true;
	if (args->filter >= 0)
		s->filter = (ScreenFilter)args->filter;
	if (args->resolution > 0)
		s->resolution = args->resolution;
	if (args->fullscreen >= 0)
		s->fullscreen = args->fullscreen != 0;
	if (args->speed > 0)
		s->speed = Clamp(args->speed, 10, 800);
	s->resolution = Clamp(s->resolution, 1,
						  s->rasterizer == RASTERIZER_SOFTWARE || s->rasterizer == RASTERIZER_NULL ? 1 : (int)Console_MaxScale(console));
}

/* ---------------------------------------------------------------- paths */

static const char* BaseName(const char* path)
{
	const char* slash = strrchr(path, '/');
	const char* back  = strrchr(path, '\\');

	if (back > slash)
		slash = back;
	return (slash ? slash + 1 : path);
}

/* "<dir>/<console>/<game without extension>.<suffix>" */
static void GamePath(const App* app, const char* dir, const char* suffix, char* out, size_t size)
{
	char stem[200];
	char* dot;
	char folder[1000];

	snprintf(stem, sizeof(stem), "%s", BaseName(Core_GetGamePath()));
	dot = strrchr(stem, '.');
	if (dot)
		*dot = 0;
	snprintf(folder, sizeof(folder), "%s/%s", dir, Console_Key(app->console));
	SDL_CreateDirectory(folder);
	snprintf(out, size, "%s/%s%s", folder, stem, suffix);
}

static void StatePath(const App* app, int slot, char* out, size_t size)
{
	char suffix[24];

	snprintf(suffix, sizeof(suffix), ".%d.vdstate", slot);
	GamePath(app, app->cfg.statesDir, suffix, out, size);
}

/* ----------------------------------------------------------------- audio */

static void PumpAudio(App* app, float ratio)
{
	int16_t buffer[AUDIO_PULL_FRAMES * 2];
	uint32_t frames;

	do
	{
		frames = Core_GetAudio(buffer, AUDIO_PULL_FRAMES);
		if (!app->audio || frames == 0) /* Null audio has no stream: the mixer is just drained */
			continue;
		/* A host that runs a hair faster than real time would otherwise grow
		 * the queue, and with it the audio delay, without bound. */
		if (SDL_GetAudioStreamQueued(app->audio) > (int)(Core_GetSampleRate() / 4 * 4 * (ratio > 1 ? ratio : 1)))
			SDL_ClearAudioStream(app->audio);
		SDL_PutAudioStreamData(app->audio, buffer, (int)(frames * 2 * sizeof(int16_t)));
	} while (frames == AUDIO_PULL_FRAMES);
}

/* Finds a playback device by the name saved in the settings; 0 when the name
 * is empty or the device is not plugged in right now. */
static SDL_AudioDeviceID FindAudioDevice(const char* name)
{
	SDL_AudioDeviceID found = 0;
	int count				= 0;
	SDL_AudioDeviceID* ids;

	if (!name || !*name)
		return (0);
	ids = SDL_GetAudioPlaybackDevices(&count);
	for (int i = 0; ids && i < count && !found; i++)
	{
		const char* n = SDL_GetAudioDeviceName(ids[i]);

		if (n && !strcmp(n, name))
			found = ids[i];
	}
	/* The Qt frontend stores its own description of a device; SDL's name may
	 * carry more text around it (or a little less). */
	for (int i = 0; ids && i < count && !found; i++)
	{
		const char* n = SDL_GetAudioDeviceName(ids[i]);

		if (n && (SDL_strcasestr(n, name) || SDL_strcasestr(name, n)))
			found = ids[i];
	}
	SDL_free(ids);
	return (found);
}

/* (Re)opens the sound output on the configured device, or on whatever the
 * system default is when none is configured or it is unplugged. The default
 * is opened as SDL's "default device", which SDL itself moves to the next
 * output when the current one disappears. */
static void OpenAudio(App* app)
{
	SDL_AudioSpec spec = {SDL_AUDIO_S16, 2, (int)Core_GetSampleRate()};
	SDL_AudioDeviceID dev = FindAudioDevice(app->cfg.device);

	if (app->audio)
		SDL_DestroyAudioStream(app->audio);
	app->audio	   = NULL;
	app->audioPhys = dev;
	if (app->cfg.audioBackend == AUDIO_NULL)
	{
		app->audioPhys = 0;
		Log_Info("Main", "Audio backend: Null (the sound is not played)");
		return;
	}
	app->audio	   = SDL_OpenAudioDeviceStream(dev ? dev : SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
	if (!app->audio && dev)
	{
		/* The named device refused: do not stay silent. */
		app->audioPhys = 0;
		app->audio	   = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
	}
	if (app->audio)
		SDL_ResumeAudioStreamDevice(app->audio);
	else
		Log_Warn("Main", "No audio output (%s), running silent", SDL_GetError());
}

/* An output was unplugged or a new one appeared. */
static void OnAudioDeviceEvent(App* app, const SDL_Event* event)
{
	if (event->type == SDL_EVENT_AUDIO_DEVICE_REMOVED)
	{
		if (app->audioPhys && event->adevice.which == app->audioPhys)
		{
			Log_Info("Main", "Audio output removed, switching to the default one");
			OpenAudio(app);
			Render_Message("Audio output changed");
		}
	}
	else if (event->type == SDL_EVENT_AUDIO_DEVICE_ADDED && app->cfg.device[0] && !app->audioPhys)
	{
		/* The chosen device came back. */
		if (FindAudioDevice(app->cfg.device))
		{
			OpenAudio(app);
			Render_Message("Audio output: %s", app->cfg.device);
		}
	}
}

static void SetAudioRatio(App* app, float ratio)
{
	if (app->audio)
		SDL_SetAudioStreamFrequencyRatio(app->audio, ratio);
}

/* ------------------------------------------------------------- hotkeys */

static void ApplyResolution(App* app, int resolution)
{
	if (Core_GetMaxInternalResolution() < 2)
		return;
	app->cfg.resolution = Clamp(resolution, 1, (int)Core_GetMaxInternalResolution());
	Core_SetInternalResolution((uint32_t)app->cfg.resolution);
	app->frameDirty = true;
	if (app->cfg.resolution == 1)
		Render_Message("Resolution: Native x1");
	else
		Render_Message("Resolution: x%d", app->cfg.resolution);
}

static void SetSpeed(App* app, int speed)
{
	app->speed = Clamp(speed, 10, 800);
	Render_Message("Speed %d%%", app->speed);
}

static void StepSpeed(App* app, int direction)
{
	int n = (int)(sizeof(s_speedSteps) / sizeof(s_speedSteps[0]));
	int i = 0;

	for (int k = 0; k < n; k++)
	{
		if (s_speedSteps[k] <= app->speed)
			i = k;
	}
	SetSpeed(app, s_speedSteps[Clamp(i + direction, 0, n - 1)]);
}

static void SaveSlot(App* app)
{
	char path[1200];
	StateResult r;

	StatePath(app, app->slot, path, sizeof(path));
	r = Core_SaveState(path);
	Render_Message(r == STATE_OK ? "State saved to slot %d" : "Save failed: %s", app->slot, State_ResultText(r));
	if (r != STATE_OK)
		Log_Warn("State", "%s: %s", path, State_ResultText(r));
}

static void LoadSlot(App* app)
{
	char path[1200];
	StateResult r;

	StatePath(app, app->slot, path, sizeof(path));
	r = Core_LoadState(path);
	if (r == STATE_OK)
		Render_Message("State loaded from slot %d", app->slot);
	else if (r == STATE_ERR_IO)
		Render_Message("Slot %d is empty", app->slot);
	else
		Render_Message("Cannot load slot %d: %s", app->slot, State_ResultText(r));
	if (r != STATE_OK && r != STATE_ERR_IO)
		Log_Warn("State", "%s: %s", path, State_ResultText(r));
}

static void ShowSlot(App* app)
{
	char path[1200];
	StateInfo info;

	StatePath(app, app->slot, path, sizeof(path));
	if (Core_ReadStateInfo(path, &info) == STATE_OK)
		Render_Message("Slot %d (used)", app->slot);
	else
		Render_Message("Slot %d (empty)", app->slot);
}

static void TakeScreenshot(App* app)
{
	char path[1200], suffix[48];
	time_t now = time(NULL);

	strftime(suffix, sizeof(suffix), "_%Y%m%d_%H%M%S.bmp", localtime(&now));
	GamePath(app, app->cfg.shotsDir, suffix, path, sizeof(path));
	if (Render_Screenshot(app->shown.pixels ? app->shown : Core_GetFrame(), path))
		Render_Message("Screenshot: %s", BaseName(path));
	else
		Render_Message("Screenshot failed");
}

static void ToggleFullscreen(App* app)
{
	bool full = !(SDL_GetWindowFlags(app->window) & SDL_WINDOW_FULLSCREEN);

	SDL_SetWindowFullscreen(app->window, full);
}

/* Held free-camera keys move the camera a little every frame. */
static void FreeCamPoll(uint64_t held)
{
#define HELD(k) ((held & (1ull << (k))) != 0)
	float mx = (float)(HELD(HK_FREECAM_RIGHT) - HELD(HK_FREECAM_LEFT));
	float my = (float)(HELD(HK_FREECAM_UP) - HELD(HK_FREECAM_DOWN));
	float mz = (float)(HELD(HK_FREECAM_FORWARD) - HELD(HK_FREECAM_BACK));
	float ry = (float)(HELD(HK_FREECAM_LOOK_RIGHT) - HELD(HK_FREECAM_LOOK_LEFT));
	float rx = (float)(HELD(HK_FREECAM_LOOK_UP) - HELD(HK_FREECAM_LOOK_DOWN));

#undef HELD
	if (mx != 0 || my != 0 || mz != 0)
		Core_FreeCamMove(mx, my, mz);
	if (rx != 0 || ry != 0)
		Core_FreeCamRotate(ry, rx);
}

static void HandleHotkey(App* app, Hotkey key)
{
	switch (key)
	{
		case HK_PAUSE:
			app->focusPaused = false;
			Core_SetPause(!Core_GetPaused());
			Render_Message(Core_GetPaused() ? "Paused" : "Running");
			break;
		case HK_RESET:
			Core_Reset();
			Render_Message("Reset");
			break;
		case HK_FRAME_ADVANCE:
			Core_Step();
			PumpAudio(app, 1);
			break;
		case HK_FULLSCREEN:
			ToggleFullscreen(app);
			break;
		case HK_SAVE_STATE:
			SaveSlot(app);
			break;
		case HK_LOAD_STATE:
			LoadSlot(app);
			break;
		case HK_NEXT_SLOT:
			app->slot = (app->slot + 1) % NUM_SLOTS;
			ShowSlot(app);
			break;
		case HK_PREV_SLOT:
			app->slot = (app->slot + NUM_SLOTS - 1) % NUM_SLOTS;
			ShowSlot(app);
			break;
		case HK_SCREENSHOT:
			TakeScreenshot(app);
			break;
		case HK_SPEED_UP:
			StepSpeed(app, 1);
			break;
		case HK_SPEED_DOWN:
			StepSpeed(app, -1);
			break;
		case HK_SPEED_RESET:
			SetSpeed(app, 100);
			break;
		case HK_MUTE:
			Core_SetMuted(!Core_GetMuted());
			Render_Message(Core_GetMuted() ? "Muted" : "Sound on");
			break;
		case HK_VOLUME_UP:
		case HK_VOLUME_DOWN:
		{
			int volume = Clamp((int)(Core_GetVolume() * 100.0f + 0.5f) + (key == HK_VOLUME_UP ? 5 : -5), 0, 100);

			Core_SetVolume((float)volume / 100.0f);
			Render_Message("Volume %d%%", volume);
			break;
		}
		case HK_NEXT_FILTER:
			Render_SetFilter((ScreenFilter)((Render_GetFilter() + 1) % FILTER_COUNT));
			app->frameDirty = true;
			Render_Message("Filter: %s", ScreenFilter_Name(Render_GetFilter()));
			break;
		case HK_RESOLUTION_UP:
			ApplyResolution(app, app->cfg.resolution + 1);
			break;
		case HK_RESOLUTION_DOWN:
			ApplyResolution(app, app->cfg.resolution - 1);
			break;
		case HK_SHOW_FPS:
			Render_ShowFps(!Render_GetShowFps());
			break;
		case HK_FREECAM_TOGGLE:
			Core_FreeCamEnable(!Core_FreeCamEnabled());
			Render_Message(Core_FreeCamEnabled() ? "Free camera on" : "Free camera off");
			break;
		case HK_FREECAM_RESET:
			Core_FreeCamReset();
			break;
		case HK_QUIT:
			app->running = false;
			break;
		default:
			break; /* held actions are polled in the loop */
	}
}

/* --------------------------------------------------------------- window */

static void UpdateTitle(App* app)
{
	char title[1400];

	snprintf(title, sizeof(title), "V.Dream[%s]: %s", Console_Name(app->console), BaseName(Core_GetGamePath()));
	SDL_SetWindowTitle(app->window, title);
}

static void ShowError(const char* title, const char* text)
{
	Log_Error("Main", "%s: %s", title, text);
	SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, text, NULL);
}

/* An error the settings can fix: offers a button that opens vdcore.ini, where
 * [Bios] holds the path (and the Use.* switch) of each console. */
static void ShowErrorWithSettings(App* app, const char* title, const char* text)
{
	SDL_MessageBoxButtonData buttons[2] = {
		{SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 0, "OK"},
		{SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 1, "Open BIOS settings"},
	};
	SDL_MessageBoxData box = {SDL_MESSAGEBOX_ERROR, NULL, title, text, 2, buttons, NULL};
	int pressed			   = 0;

	Log_Error("Main", "%s: %s", title, text);
	if (!SDL_ShowMessageBox(&box, &pressed) || pressed != 1)
		return;
	if (Config_IsDirty())
		Config_Save();
	{
		char url[1200];

		snprintf(url, sizeof(url), "file://%s%s", app->iniPath[0] == '/' ? "" : "/", app->iniPath);
		for (char* p = url; *p; p++)
			if (*p == '\\')
				*p = '/';
		if (!SDL_OpenURL(url))
			Log_Warn("Main", "Cannot open %s: %s", app->iniPath, SDL_GetError());
	}
}

static void ShowStatus(App* app, CoreStatus status)
{
	char text[700];

	if (status == CORE_ERR_NO_BIOS)
	{
		snprintf(text, sizeof(text),
				 "%s\n\nThe %s BIOS is set per console in vdcore.ini, section [Bios] (key %s). "
				 "Use the button below to open the file.",
				 Core_StatusText(status), Console_Name(app->console), Console_Key(app->console));
		ShowErrorWithSettings(app, "BIOS missing", text);
		return;
	}
	ShowError("Cannot open the game", Core_StatusText(status));
}

/* The machine halted by itself: say why in terms a person can act on. */
static void ReportFault(App* app, const char* fault)
{
	char text[512];

	app->faultShown = true;
	Core_SetPause(true);
	if (app->console != CONSOLE_VFLASH && !Core_HasRealBios())
	{
		snprintf(text, sizeof(text),
				 "The game stopped (%s).\n\nIt may need the console's real BIOS, which is not set up: add it in "
				 "vdcore.ini section [Bios] (or pass -bios). It may also not be a valid game, or be corrupt.",
				 fault);
		ShowErrorWithSettings(app, "BIOS missing", text);
		return;
	}
	snprintf(text, sizeof(text),
			 "The game stopped (%s).\n\nThis might not be a valid game or BIOS, or it may be corrupt.", fault);
	ShowError("Invalid game or BIOS", text);
}

/* ------------------------------------------------- per-console settings */

static void ApplyCoreSettings(const Settings* c)
{
	Core_SetCpuMode(c->cpuMode);
	Core_SetDspMode(c->dspMode);
	Core_SetDiscSpeed(c->discSpeed);
	Core_SetPreloadDisc(c->preloadDisc);
	Core_SetRasterizer(c->rasterizer, c->gpuAdapter);
	Core_SetNullVideo(c->nullVideo);
	Core_SetAudioBackend(c->audioBackend);
	Core_SetVolume((float)c->volume / 100.0f);
	Core_SetMuted(c->muted);
	Core_SetAudioInterpolation(c->interpolation);
	Core_SetAudioSmoothing(c->smoothing);
	Core_SetFrameSkip(c->frameSkip);
	Core_SetInternalResolution((uint32_t)c->resolution);
	Core_SetTextureFilter(c->textureFilter);
	Core_SetStretchVideo(c->stretchVideo);
	Core_SetAutoSkipIntro(c->skipIntro);
	Threads_Init((uint32_t)c->threads);
}

static void ApplySettings(App* app, const Settings* n);

/* Runs each time the auto-open (re)starts a console: loads that console's own
 * Graphics / Audio / Emulation sections and applies them. */
static void PreOpen(Console console, void* user)
{
	App* app = (App*)user;
	Settings n;
	RenderBackend backend = app->cfg.backend;
	bool changed		  = console != app->console;

	app->console = console;
	LoadSettings(&n, console, app->args, app->base);
	ApplyCoreSettings(&n);
	if (console == CONSOLE_VFLASH)
		Core_SetMemoryCard(app->args->cardPath ? app->args->cardPath : "");
	else if (app->args->cardPath)
		Log_Warn("Main", "-card is only used by V.Flash, ignoring it");
	app->speed = n.speed;
	if (app->window)
	{
		n.backend = backend; /* needs a new window: next start */
		ApplySettings(app, &n);
		if (changed)
		{
			Input_SetConsole(console);
			if (app->args->debug)
			{
				Debugger_Detach();
				Debugger_Attach(console);
			}
		}
		OpenAudio(app);
	}
	else
		app->cfg = n;
}

static void ConfigureBios(void)
{
	for (int c = CONSOLE_VSMILE; c < CONSOLE_COUNT; c++)
	{
		char useKey[32];
		const char* fromIni;

		snprintf(useKey, sizeof(useKey), "Use.%s", Console_Key((Console)c));
		fromIni = Config_GetString("Bios", Console_Key((Console)c), "");
		Core_SetBiosConfig((Console)c, fromIni, Config_GetBool("Bios", useKey, c == CONSOLE_VFLASH));
	}
}

static void FinishLoad(App* app)
{
	app->faultShown = false;
	if (app->cfg.rewindSeconds > 0 && !Core_IsBootBios())
		Core_RewindEnable((uint32_t)app->cfg.rewindSeconds, app->console == CONSOLE_VFLASH ? 6 : 1);
}

static bool LoadGame(App* app, const char* path)
{
	Console used = app->console;
	CoreStatus status;
	bool detect	  = ConsoleSettings_AutoDetect();
	bool fallback = ConsoleSettings_AutoFallback();

	/* -bios wins over the file for the console the person asked for. */
	if (app->args->biosPath)
		Core_SetBiosConfig(app->args->console != CONSOLE_NONE ? app->args->console : app->console,
						   app->args->biosPath, true);
	app->bootBios = false;
	status		  = Core_OpenGameAuto(app->args->console != CONSOLE_NONE ? app->args->console : app->console, path,
									  detect, fallback, &used);
	app->console  = used;
	if (status != CORE_OK)
	{
		ShowStatus(app, status);
		return (false);
	}
	FinishLoad(app);
	return (true);
}

/* V.Flash with an empty drive: the BIOS shows its own menu. */
static bool LoadBootBios(App* app)
{
	CoreStatus status;
	const char* bios = app->args->biosPath;

	app->console = CONSOLE_VFLASH;
	if (!bios)
	{
		const char* fromIni = Config_GetString("Bios", Console_Key(CONSOLE_VFLASH), "");

		bios = *fromIni ? fromIni : NULL;
	}
	status		  = Core_BootBios(bios);
	app->bootBios = status == CORE_OK;
	if (status != CORE_OK)
	{
		ShowStatus(app, status);
		return (false);
	}
	FinishLoad(app);
	return (true);
}

/* ------------------------------------------------------------ main loop */

static void DebugPrintOut(const char* text, void* user)
{
	(void)user;
	fputs(text, stdout);
	fflush(stdout);
}

/* Options changed in vdcore.ini (by the Qt settings window or by hand) take
 * effect while the game runs; only the render backend needs a restart. */
static void ApplySettings(App* app, const Settings* n)
{
	Settings* o = &app->cfg;

	if (n->filter != o->filter)
	{
		Render_SetFilter(n->filter);
		app->frameDirty = true;
	}
	if (n->aspect != o->aspect)
		Render_SetAspect(n->aspect);
	if (n->integer != o->integer)
		Render_SetIntegerScale(n->integer);
	if (n->vsync != o->vsync)
		Render_SetVSync(n->vsync);
	if (n->showFps != o->showFps)
		Render_ShowFps(n->showFps);
	if (n->textureFilter != o->textureFilter)
		Core_SetTextureFilter(n->textureFilter);

	if (n->nullVideo != o->nullVideo)
	{
		Core_SetNullVideo(n->nullVideo);
		app->frameDirty = true;
	}
	if (n->audioBackend != o->audioBackend)
	{
		Core_SetAudioBackend(n->audioBackend);
		o->audioBackend = n->audioBackend;
		OpenAudio(app);
	}
	if (n->volume != o->volume)
		Core_SetVolume((float)n->volume / 100.0f);
	if (n->muted != o->muted)
		Core_SetMuted(n->muted);
	if (n->interpolation != o->interpolation)
		Core_SetAudioInterpolation(n->interpolation);
	if (n->smoothing != o->smoothing)
		Core_SetAudioSmoothing(n->smoothing);
	if (n->cpuMode != o->cpuMode)
		Core_SetCpuMode(n->cpuMode);
	if (n->dspMode != o->dspMode)
		Core_SetDspMode(n->dspMode);
	if (n->discSpeed != o->discSpeed)
		Core_SetDiscSpeed(n->discSpeed);
	if (n->preloadDisc != o->preloadDisc)
		Core_SetPreloadDisc(n->preloadDisc);
	if (n->rasterizer != o->rasterizer || strcmp(n->gpuAdapter, o->gpuAdapter) != 0)
		Core_SetRasterizer(n->rasterizer, n->gpuAdapter);
	if (n->threads != o->threads)
		Threads_Init((uint32_t)n->threads);
	if (n->skipIntro != o->skipIntro)
		Core_SetAutoSkipIntro(n->skipIntro);
	if (strcmp(n->device, o->device) != 0)
	{
		/* OpenAudio reads the device from app->cfg. */
		snprintf(o->device, sizeof(o->device), "%s", n->device);
		if (app->audio || app->window)
			OpenAudio(app);
	}
	if (n->frameSkip != o->frameSkip)
		Core_SetFrameSkip(n->frameSkip);
	if (n->resolution != o->resolution)
	{
		Core_SetInternalResolution((uint32_t)n->resolution);
		app->frameDirty = true;
	}
	if (n->stretchVideo != o->stretchVideo)
		Core_SetStretchVideo(n->stretchVideo);
	if (n->speed != o->speed)
		app->speed = n->speed;
	if (n->fullscreen != o->fullscreen)
		SDL_SetWindowFullscreen(app->window, n->fullscreen);
	if (n->rewindSeconds != o->rewindSeconds)
	{
		Core_RewindDisable();
		if (n->rewindSeconds > 0)
			Core_RewindEnable((uint32_t)n->rewindSeconds, app->console == CONSOLE_VFLASH ? 6 : 1);
	}
	*o = *n;
}

static long long IniStamp(const char* path)
{
	SDL_PathInfo info;

	return (SDL_GetPathInfo(path, &info) ? (long long)info.modify_time : 0);
}

static void ReloadSettingsIfChanged(App* app)
{
	long long stamp = IniStamp(app->iniPath);
	Settings n;

	if (!stamp || stamp == app->iniStamp)
		return;
	app->iniStamp = stamp;
	Config_Load(app->iniPath);
	LoadSettings(&n, app->console, app->args, app->base);
	n.backend = app->cfg.backend; /* needs a new window: next start */
	ApplySettings(app, &n);
	Render_Message("Settings reloaded");
}

static void RunLoop(App* app)
{
	const uint64_t frameNs = (uint64_t)(1e9 / Core_GetFrameRate());
	uint64_t next		   = SDL_GetTicksNS();
	double credit		   = 0.0;
	uint64_t held = 0, pressed = 0;

	app->running = true;
	while (app->running)
	{
		SDL_Event event;
		int percent;
		bool rewinding;

		while (SDL_PollEvent(&event))
		{
			if (event.type == SDL_EVENT_QUIT)
				app->running = false;
			else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat)
				Input_NoteKeyDown((int)event.key.scancode);
			else if (event.type == SDL_EVENT_AUDIO_DEVICE_REMOVED || event.type == SDL_EVENT_AUDIO_DEVICE_ADDED)
				OnAudioDeviceEvent(app, &event);
			else if (event.type == SDL_EVENT_GAMEPAD_ADDED)
				Input_AddGamepad(event.gdevice.which);
			else if (event.type == SDL_EVENT_GAMEPAD_REMOVED)
				Input_RemoveGamepad(event.gdevice.which);
			else if (event.type == SDL_EVENT_DROP_FILE)
			{
				if (LoadGame(app, event.drop.data))
					UpdateTitle(app);
			}
			else if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST && app->cfg.pauseOnFocusLoss && !Core_GetPaused())
			{
				app->focusPaused = true;
				Core_SetPause(true);
			}
			else if (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED && app->focusPaused)
			{
				app->focusPaused = false;
				Core_SetPause(false);
			}
		}
		if (app->args->debug && !Debugger_Poll())
			break;

		Input_PollHotkeys(&held, &pressed);
		for (int k = 0; k < HK_COUNT; k++)
		{
			if (pressed & (1ull << k))
				HandleHotkey(app, (Hotkey)k);
		}
		if (Core_FreeCamEnabled())
			FreeCamPoll(held);
		{
			CoreStatus fb;
			Console now = app->console;

			if (Core_FallbackIfStuck(&fb, &now))
			{
				app->console = now;
				if (fb != CORE_OK)
					ShowStatus(app, fb);
				else
				{
					FinishLoad(app);
					UpdateTitle(app);
					Render_Message("The game did not run as that console, restarted as %s", Console_Name(app->console));
				}
			}
		}

		percent	  = app->speed;
		rewinding = (held & (1ull << HK_REWIND)) && Core_RewindDepth() > 0;
		if (held & (1ull << HK_FAST_FORWARD))
			percent = app->cfg.fastForwardSpeed ? app->cfg.fastForwardSpeed : 0; /* 0 = unlimited */
		else if (held & (1ull << HK_SLOW_MOTION))
			percent = app->cfg.slowSpeed;

		if (!Core_GetPaused())
		{
			uint32_t frames;
			float ratio = percent > 0 ? (float)percent / 100.0f : 8.0f;

			Core_SetFrameSkip(percent == 0 || percent > 200 ? 7 : app->cfg.frameSkip);
			Input_Update();
			if (rewinding)
			{
				if (Core_RewindStep())
					Core_RunFrame(); /* refreshes the picture; the next step goes further back */
				Core_GetAudio(NULL, 0);
				SetAudioRatio(app, 1.0f);
				if (app->audio)
					SDL_ClearAudioStream(app->audio);
			}
			else
			{
				credit += percent > 0 ? (double)percent / 100.0 : 0.0;
				frames = percent > 0 ? (uint32_t)credit : 1;
				if (frames > MAX_CATCHUP)
					frames = MAX_CATCHUP;
				credit -= (double)frames;
				if (percent > 0 && credit > 1.0)
					credit = 1.0;
				if (percent == 0 || ratio > 4.0f)
				{
					/* Faster than the sound could follow: no audio at all. */
					uint64_t start = SDL_GetTicksNS();

					SetAudioRatio(app, 1.0f);
					do
					{
						Core_RunFrame();
						Core_GetAudio(NULL, 0);
						if (Core_ConsumeBreak())
							break;
					} while (percent == 0 && SDL_GetTicksNS() - start < UNLIMITED_SLICE_NS);
					if (app->audio)
						SDL_ClearAudioStream(app->audio);
				}
				else
				{
					SetAudioRatio(app, ratio < 0.25f ? 0.25f : ratio);
					for (uint32_t i = 0; i < frames; i++)
					{
						Core_RunFrame();
						Core_RewindCapture();
						PumpAudio(app, ratio);
					}
				}
				if (Core_ConsumeBreak())
				{
					Render_Message("Breakpoint");
					if (app->args->debug)
						Debugger_NotifyBreak(DebugPrintOut, NULL);
				}
			}
		}
		if (!app->faultShown && !Core_InStartupWindow())
		{
			const char* fault = Core_GetFault();

			if (fault)
				ReportFault(app, fault);
		}
		if (SDL_GetTicks() >= app->nextIniCheck)
		{
			app->nextIniCheck = SDL_GetTicks() + 500;
			ReloadSettingsIfChanged(app);
		}
		/* A paused picture does not change, so it is only rescaled when asked to. */
		if (Core_GetNullVideo())
			Render_PresentBlank();
		else
		{
			if (!Core_GetPaused() || app->frameDirty || !app->shown.pixels)
			{
				app->shown = Scaler_Process(app->scaler, Core_GetFrame(), Render_GetFilter(),
											Scaler_FilterFactor(Render_GetFilter()));
				app->frameDirty = false;
			}
			{
				const Frame native = Core_GetFrame();

				Render_Present(app->shown, native.width, native.height);
			}
		}

		/* Paced by the clock rather than vsync so a 144 Hz display does not
		 * run the emulation 2.4x too fast. */
		if (percent == 0 && !Core_GetPaused())
			next = SDL_GetTicksNS();
		else
		{
			uint64_t now;

			next += frameNs;
			/* Keep the sound buffer around 50 ms: a host clock that drifts
			 * from the emulated one would otherwise end in gaps or in a
			 * growing delay. */
			if (app->audio && !Core_GetPaused() && percent == 100)
			{
				int queuedMs =
					(int)((int64_t)SDL_GetAudioStreamQueued(app->audio) * 1000 / (int64_t)(Core_GetSampleRate() * 4));

				if (queuedMs > 90)
					next += 400000;
				else if (queuedMs < 20)
					next -= 400000;
			}
			now = SDL_GetTicksNS();
			if (next > now)
				SDL_DelayPrecise(next - now);
			else if (now - next > 100000000ull)
				next = now;
		}
	}
}

int main(int argc, char** argv)
{
	Args args;
	App app;
	char cpu[128];
	char iniPath[1100];
	char dataDir[1000];
	const char* base;
	int status = 1;

	if (!ParseArgs(argc, argv, &args))
	{
		PrintUsage(stderr, argv[0]);
		return (2);
	}
	if (args.help)
	{
		PrintUsage(stdout, argv[0]);
		return (0);
	}

	Log_Init();
	HostCpu_Summary(cpu, sizeof(cpu));
	Log_Info("Main", "Host CPU: %s", cpu);
	if (args.trace)
		ParseTrace(args.trace);

	memset(&app, 0, sizeof(app));
	app.args	= &args;
	app.console = args.console;

	/* vdcore.ini and the rest of the user's files live in the data folder: beside the executable in a
	 * portable copy, in %APPDATA%\VDream for a Windows installation (Core_ResolveDataDir). */
	{
		const char* install = SDL_GetBasePath();

		Core_ResolveDataDir(install ? install : "", dataDir, sizeof(dataDir));
		base = dataDir;
	}
	if (args.iniPath)
		snprintf(iniPath, sizeof(iniPath), "%s", args.iniPath);
	else
		snprintf(iniPath, sizeof(iniPath), "%svdcore.ini", base);
	Config_Load(iniPath);
	snprintf(app.iniPath, sizeof(app.iniPath), "%s", iniPath);
	if (args.romPath && !args.bootBios)
	{
		char overlay[512];

		Config_GamePath(base, args.romPath, overlay, sizeof(overlay));
		Config_SetOverlay(overlay);
	}
	app.base	  = base;
	app.iniStamp  = IniStamp(iniPath);
	Core_SetDataDir(base);
	Core_SetHomebrew(args.homebrew);
	ConfigureBios();

	/* No console flag: guess it from the file, unless that is switched off. */
	if (app.console == CONSOLE_NONE && !args.bootBios)
	{
		Console guess[CONSOLE_COUNT - 1];

		if (!ConsoleSettings_AutoDetect() || Core_PredictConsoles(args.romPath, CONSOLE_NONE, true, guess) == 0)
		{
			fprintf(stderr, "Missing console flag for %s (use -vsmile, -vsmilebaby or -vflash).\n\n", args.romPath);
			PrintUsage(stderr, argv[0]);
			return (2);
		}
		app.console = guess[0];
		Log_Info("Main", "No console given: %s looks like a %s game", args.romPath, Console_Name(app.console));
	}
	LoadSettings(&app.cfg, app.console, &args, base);
	app.speed = app.cfg.speed;
	Core_SetPreOpenHook(PreOpen, &app);

	/* The core opens first: a bad path or ROM fails here, before any window
	 * exists. The auto-open starts the console itself (it may try another one). */
	if (args.bootBios)
	{
		if (!Core_Init(CONSOLE_VFLASH))
			return (1);
		PreOpen(CONSOLE_VFLASH, &app);
		if (!LoadBootBios(&app))
		{
			status = 3;
			goto done;
		}
	}
	else if (!LoadGame(&app, args.romPath))
	{
		status = 3; /* the reason was already shown in a popup */
		goto done;
	}
	Debugger_Attach(app.console);

	if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD))
	{
		Log_Error("Main", "SDL_Init failed: %s", SDL_GetError());
		goto done;
	}
	app.window = SDL_CreateWindow("V.Dream", BASE_W * DEFAULT_WINDOW_SCALE, BASE_H * DEFAULT_WINDOW_SCALE,
								  SDL_WINDOW_RESIZABLE | (app.cfg.fullscreen ? SDL_WINDOW_FULLSCREEN : 0));
	if (!app.window)
	{
		Log_Error("Main", "SDL_CreateWindow failed: %s", SDL_GetError());
		goto done;
	}
	UpdateTitle(&app);
	if (!Render_Init(app.window, app.cfg.backend))
		goto done;
	Render_SetFilter(app.cfg.filter);
	app.scaler = Scaler_Create();
	Render_SetAspect(app.cfg.aspect);
	Render_SetIntegerScale(app.cfg.integer);
	Render_SetVSync(app.cfg.vsync);
	Render_ShowFps(app.cfg.showFps);
	OpenAudio(&app);

	Input_Init(app.console);
	if (Config_IsDirty())
		Config_Save();
	if (args.debug)
	{
		Core_SetPause(true);
		Debugger_TerminalStart();
	}
	RunLoop(&app);
	if (args.debug)
		Debugger_TerminalStop();
	Input_Shutdown();
	status = 0;

done:
	if (app.audio)
		SDL_DestroyAudioStream(app.audio);
	Scaler_Destroy(app.scaler);
	Render_Shutdown();
	if (app.window)
		SDL_DestroyWindow(app.window);
	Debugger_Detach();
	Core_Shutdown();
	Threads_Shutdown();
	SDL_Quit();
	return (status);
}
