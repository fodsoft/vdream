// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "settings.h"
#include "config.h"
#include "log.h"
#include "threads.h"
#include <stdio.h>
#include <string.h>

static int Clamp(int v, int lo, int hi)
{
	return (v < lo ? lo : v > hi ? hi : v);
}

void ConsoleSettings_Section(const char* base, Console console, char* out, size_t size)
{
	snprintf(out, size, "%s.%s", base, Console_Group(console));
}

void ConsoleSettings_Load(Console console, ConsoleSettings* s)
{
	char gfx[48], aud[48], emu[48];
	RenderBackend defBackend;
	bool vflash = console == CONSOLE_VFLASH;

#ifdef __ANDROID__
	defBackend = RENDER_OPENGLES;
#else
	defBackend = RENDER_OPENGL;
#endif
	ConsoleSettings_Section("Graphics", console, gfx, sizeof(gfx));
	ConsoleSettings_Section("Audio", console, aud, sizeof(aud));
	ConsoleSettings_Section("Emulation", console, emu, sizeof(emu));

	s->backend = RenderBackend_FromName(
		Config_GetStringFrom(gfx, "Graphics", "Backend", RenderBackend_Name(defBackend)), defBackend);
	s->filter = ScreenFilter_FromName(
		Config_GetStringFrom(gfx, "Graphics", "Filter", ScreenFilter_Name(FILTER_LINEAR)), FILTER_LINEAR);
	s->aspect	  = AspectMode_FromName(Config_GetStringFrom(gfx, "Graphics", "Aspect", "4:3"), ASPECT_4_3);
	s->aspectPortrait = AspectMode_FromName(Config_GetStringFrom(gfx, "Graphics", "AspectPortrait", AspectMode_Name(s->aspect)), s->aspect);
	s->rasterizer = RASTERIZER_SOFTWARE;
	snprintf(s->gpuAdapter, sizeof(s->gpuAdapter), "%s", "");
	if (vflash)
	{
		s->rasterizer = Rasterizer_FromName(Config_GetStringFrom(gfx, "Graphics", "Renderer", "software"), RASTERIZER_SOFTWARE);
		snprintf(s->gpuAdapter, sizeof(s->gpuAdapter), "%s", Config_GetStringFrom(gfx, "Graphics", "GpuAdapter", ""));
	}
	/* The software renderer only draws at the console's own resolution; the
	 * stored value is kept so switching to the GPU renderer brings it back. */
	s->resolution = vflash ? Clamp(Config_GetIntFrom(gfx, "Graphics", "Resolution", 1), 1,
								   s->rasterizer == RASTERIZER_SOFTWARE || s->rasterizer == RASTERIZER_NULL
									   ? 1
									   : (int)Console_MaxScale(console))
						   : 1;
	s->stretchVideo = Config_GetBoolFrom(gfx, "Graphics", "StretchVideo", false);
	{
		const char* tex = Config_GetStringFrom(gfx, "Graphics", "TextureFilter", "bilinear");

		s->textureFilter = !strcmp(tex, "nearest") ? 0 : !strcmp(tex, "smooth") ? 2 : 1;
	}
	s->fullscreen	= Config_GetBoolFrom(gfx, "Graphics", "Fullscreen", false);
	s->integerScale = Config_GetBoolFrom(gfx, "Graphics", "IntegerScale", false);
	s->vsync		= Config_GetBoolFrom(gfx, "Graphics", "VSync", false);
	s->showFps		= Config_GetBoolFrom(gfx, "Graphics", "ShowFps", false);
	s->nullVideo	= s->backend == RENDER_NULL || s->rasterizer == RASTERIZER_NULL;

	s->audioBackend = AudioBackend_FromName(Config_GetStringFrom(aud, "Audio", "Backend", "software"), AUDIO_SOFTWARE);

	s->volume = Clamp(Config_GetIntFrom(aud, "Audio", "Volume", 100), 0, 100);
	s->muted  = Config_GetBoolFrom(aud, "Audio", "Muted", false);
	snprintf(s->device, sizeof(s->device), "%s", Config_GetString(aud, "Device", ""));
	{
		static const char* const interpNames[] = {"nearest", "linear", "cubic"};
		static const char* const smoothNames[] = {"off", "soft", "medium", "strong"};
		const char* interp					   = Config_GetStringFrom(aud, "Audio", "Interpolation", "cubic");
		const char* smooth					   = Config_GetStringFrom(aud, "Audio", "Smoothing", "off");

		s->interpolation = 2;
		for (int i = 0; i < 3; i++)
			if (!strcmp(interp, interpNames[i]))
				s->interpolation = i;
		s->smoothing = 0;
		for (int i = 0; i < 4; i++)
			if (!strcmp(smooth, smoothNames[i]))
				s->smoothing = i;
	}

	{
		/* Older versions stored a FastPath boolean. */
		bool legacyFast = Config_GetBool("Emulation", "FastPath", true);
		const char* mode = Config_GetString(emu, "CpuMode", legacyFast ? "jit" : "interpreter");

		s->cpuMode = !strcmp(mode, "interpreter") ? CPUMODE_INTERPRETER : CPUMODE_JIT;
	}
	{
		const char* mode = Config_GetStringFrom(emu, "Emulation", "DspMode", "jit");

		s->dspMode = !strcmp(mode, "interpreter") ? CPUMODE_INTERPRETER : CPUMODE_JIT;
	}
	/* DiscSpeed used to be read from the plain [Emulation] section. */
	s->discSpeed   = Clamp(Config_GetIntFrom(emu, "Emulation", "DiscSpeed", 4), 1, 64);
	s->preloadDisc = Config_GetBoolFrom(emu, "Emulation", "PreloadDisc", false);
	s->speed			= Clamp(Config_GetIntFrom(emu, "Emulation", "Speed", 100), 10, 800);
	s->fastForwardSpeed = Clamp(Config_GetIntFrom(emu, "Emulation", "FastForwardSpeed", 300), 0, 1600);
	s->slowSpeed		= Clamp(Config_GetIntFrom(emu, "Emulation", "SlowMotionSpeed", 50), 5, 100);
	s->frameSkip		= (uint32_t)Clamp(Config_GetIntFrom(emu, "Emulation", "FrameSkip", 0), 0, 9);
	s->pauseOnFocusLoss = Config_GetBoolFrom(emu, "Emulation", "PauseOnFocusLoss", false);
	s->threads			= Clamp(Config_GetInt(emu, "Threads", 0), 0, 64);
	s->skipIntro		= Config_GetBoolFrom(emu, "Emulation", "SkipIntro", false);
}

void ConsoleSettings_ApplyToCore(Console console, const ConsoleSettings* s)
{
	Core_SetCpuMode(s->cpuMode);
	if (console == CONSOLE_VFLASH)
	{
		Core_SetDspMode(s->dspMode);
		Core_SetDiscSpeed(s->discSpeed);
		Core_SetPreloadDisc(s->preloadDisc);
		Core_SetRasterizer(s->rasterizer, s->gpuAdapter);
		Core_SetInternalResolution((uint32_t)s->resolution);
		Core_SetStretchVideo(s->stretchVideo);
	}
	Core_SetNullVideo(s->nullVideo);
	Core_SetAudioBackend(s->audioBackend);
	Core_SetVolume((float)s->volume / 100.0f);
	Core_SetMuted(s->muted);
	Core_SetTextureFilter(s->textureFilter);
	Core_SetAudioInterpolation(s->interpolation);
	Core_SetAudioSmoothing(s->smoothing);
	Core_SetFrameSkip(s->frameSkip);
	Threads_Init((uint32_t)s->threads);
}

bool ConsoleSettings_AutoDetect(void)
{
	return Config_GetBool("Emulation", "AutoDetectConsole", true);
}

bool ConsoleSettings_AutoFallback(void)
{
	return Config_GetBool("Emulation", "AutoFallback", true);
}
