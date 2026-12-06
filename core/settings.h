// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef SETTINGS_H
#define SETTINGS_H

#include "core.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

	/*
	 * Everything that is configured per console group. V.Smile and V.Smile Baby
	 * share one group ("VSmile"), V.Flash has its own ("VFlash"). On disk each
	 * group has its own sections: Graphics.<Group>, Audio.<Group>,
	 * Emulation.<Group>. Values saved by older versions in the plain Graphics /
	 * Audio / Emulation sections are picked up as defaults the first time.
	 *
	 * The SDL launcher and the Qt embedded widget both load through here so they
	 * can never disagree about a default.
	 */
	typedef struct ConsoleSettings
	{
		/* Graphics.<Group> */
		RenderBackend backend;
		Rasterizer rasterizer; /* V.Flash: who draws the 3D engine */
		char gpuAdapter[160];  /* "" = the best graphics card */
		ScreenFilter filter;
		AspectMode aspect;
		AspectMode aspectPortrait; /* used while the window is taller than wide */
		int resolution;
		bool stretchVideo;
		int textureFilter; /* V.Flash: 0 nearest, 1 bilinear, 2 bilinear + sprites */
		bool fullscreen;
		bool integerScale;
		bool vsync;
		bool showFps;
		bool nullVideo; /* derived: Backend or Renderer is "null" -> nothing is drawn or shown */

		/* Audio.<Group> */
		AudioBackend audioBackend; /* null / sdl (cubeb is reserved) */
		int volume; /* 0..100 */
		bool muted;
		char device[160]; /* "" = automatic (follow the system default) */
		int interpolation; /* 0 nearest, 1 linear, 2 cubic (V.Flash resampler) */
		int smoothing;	   /* 0 off .. 3 strong low-pass */

		/* Emulation.<Group> */
		CpuMode cpuMode; /* V.Flash: the ARM926EJ-S; V.Smile: the unSP */
		CpuMode dspMode; /* V.Flash: the ZSP400 DSP */
		int discSpeed;	 /* V.Flash: slowest read speed of the drive, 1..64 */
		bool preloadDisc; /* V.Flash: read the whole disc image into memory */
		int speed;
		int fastForwardSpeed;
		int slowSpeed;
		uint32_t frameSkip;
		bool pauseOnFocusLoss;
		int threads;	  /* 0 = every logical processor */
		bool skipIntro;	  /* V.Flash: skip the BIOS animation by itself */
	} ConsoleSettings;

	/* Section names for one group, e.g. "Graphics.VFlash". */
	void ConsoleSettings_Section(const char* base, Console console, char* out, size_t size);

	/* Reads (and writes missing defaults for) every key of the console's group. */
	void ConsoleSettings_Load(Console console, ConsoleSettings* out);

	/* Pushes everything the core can change while a game runs: volume, mute,
	 * audio backend, CPU / DSP mode, disc options, renderer + adapter, internal
	 * resolution, texture filter, null video, frame skip, thread count. Window
	 * options (filter, aspect, fullscreen, vsync...) and the audio device stay
	 * with the host. */
	void ConsoleSettings_ApplyToCore(Console console, const ConsoleSettings* s);

	/* [Emulation] AutoDetectConsole: guess the console when none (or a wrong
	 * one) is given. On by default; hosts must honour "false". */
	bool ConsoleSettings_AutoDetect(void);
	bool ConsoleSettings_AutoFallback(void);

#ifdef __cplusplus
}
#endif

#endif
