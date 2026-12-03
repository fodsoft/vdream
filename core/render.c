// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "render.h"
#include "log.h"
#include "platform.h"
#include <SDL3/SDL.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MESSAGE_MS 2200

static SDL_Renderer* s_renderer;
static SDL_Texture* s_texture;
static ScreenFilter s_filter = FILTER_LINEAR;
static AspectMode s_aspect	 = ASPECT_4_3;
static bool s_integer;
static bool s_showFps;
static char s_message[160];
static uint64_t s_messageUntil;
static uint64_t s_fpsStart;
static uint32_t s_fpsFrames;
static float s_fps;

static const char* DriverName(RenderBackend backend)
{
	switch (backend)
	{
		case RENDER_OPENGL:
			return ("opengl");
		case RENDER_OPENGLES:
			return ("opengles2");
		case RENDER_VULKAN:
			return ("vulkan");
		case RENDER_DIRECT3D11:
			return ("direct3d11");
		case RENDER_DIRECT3D12:
			return ("direct3d12");
		case RENDER_METAL:
			return ("metal");
		case RENDER_SOFTWARE:
			return ("software");
		default:
			return (NULL);
	}
}

bool Render_IsBackendAvailable(RenderBackend backend)
{
	const char* wanted = DriverName(backend);
	int count		   = SDL_GetNumRenderDrivers();

	if (!wanted)
		return (true);
	for (int i = 0; i < count; i++)
	{
		const char* name = SDL_GetRenderDriver(i);

		if (name && strcmp(name, wanted) == 0)
			return (true);
	}
	return (false);
}

bool Render_Init(SDL_Window* window, RenderBackend backend)
{
	const char* driver = DriverName(backend);

	Render_Shutdown();
	if (driver && !Render_IsBackendAvailable(backend))
	{
		Log_Warn("Render", "Backend '%s' is not available, using the default", driver);
		driver = NULL;
	}

	s_renderer = SDL_CreateRenderer(window, driver);
	if (!s_renderer && driver)
	{
		Log_Warn("Render", "Backend '%s' failed (%s), using the default", driver, SDL_GetError());
		s_renderer = SDL_CreateRenderer(window, NULL);
	}
	if (!s_renderer)
	{
		Log_Error("Render", "Cannot create renderer: %s", SDL_GetError());
		return (false);
	}
	Log_Info("Render", "Backend: %s", SDL_GetRendererName(s_renderer));
	return (true);
}

void Render_Shutdown(void)
{
	if (s_texture)
		SDL_DestroyTexture(s_texture);
	if (s_renderer)
		SDL_DestroyRenderer(s_renderer);
	s_texture  = NULL;
	s_renderer = NULL;
}

void Render_SetFilter(ScreenFilter filter)
{
	s_filter = filter;
	if (s_texture)
	{
		/* The texture keeps its scale mode from creation time. */
		SDL_DestroyTexture(s_texture);
		s_texture = NULL;
	}
}

ScreenFilter Render_GetFilter(void)
{
	return (s_filter);
}

void Render_SetAspect(AspectMode mode)
{
	s_aspect = mode;
}

void Render_SetIntegerScale(bool enabled)
{
	s_integer = enabled;
}

void Render_SetVSync(bool enabled)
{
	if (s_renderer && !SDL_SetRenderVSync(s_renderer, enabled ? 1 : 0))
		Log_Warn("Render", "VSync %s is not supported by this backend", enabled ? "on" : "off");
}

void Render_ShowFps(bool show)
{
	s_showFps = show;
}

bool Render_GetShowFps(void)
{
	return (s_showFps);
}

void Render_Message(const char* format, ...)
{
	va_list args;

	va_start(args, format);
	vsnprintf(s_message, sizeof(s_message), format, args);
	va_end(args);
	s_messageUntil = SDL_GetTicks() + MESSAGE_MS;
}

/* Where the picture goes inside the window. */
static SDL_FRect Destination(uint32_t frameW, uint32_t frameH)
{
	int outW = 0, outH = 0;
	float aspect, w, h;
	SDL_FRect rect;

	SDL_GetRenderOutputSize(s_renderer, &outW, &outH);
	if (s_aspect == ASPECT_STRETCH)
		return ((SDL_FRect){0, 0, (float)outW, (float)outH});
	aspect = (s_aspect == ASPECT_4_3) ? 4.0f / 3.0f : (float)frameW / (float)frameH;
	w	   = (float)outW;
	h	   = w / aspect;
	if (h > (float)outH)
	{
		h = (float)outH;
		w = h * aspect;
	}
	if (s_integer)
	{
		/* Whole multiples of the original picture only. */
		float unitH = (float)frameH;
		float unitW = unitH * aspect;
		float steps = SDL_floorf(SDL_min(w / unitW, h / unitH));

		if (steps >= 1.0f)
		{
			w = unitW * steps;
			h = unitH * steps;
		}
	}
	rect.w = w;
	rect.h = h;
	rect.x = ((float)outW - w) * 0.5f;
	rect.y = ((float)outH - h) * 0.5f;
	return (rect);
}

static void DrawOverlay(void)
{
	uint64_t now = SDL_GetTicks();
	int outW = 0, outH = 0;
	float scale;

	SDL_GetRenderOutputSize(s_renderer, &outW, &outH);
	scale = SDL_max(1.0f, (float)outH / 480.0f);
	SDL_SetRenderScale(s_renderer, scale, scale);
	SDL_SetRenderDrawColor(s_renderer, 255, 255, 255, 255);
	if (now < s_messageUntil)
		SDL_RenderDebugText(s_renderer, 6, 6, s_message);
	if (s_showFps)
	{
		char text[32];

		snprintf(text, sizeof(text), "%.1f FPS", s_fps);
		SDL_RenderDebugText(s_renderer, 6, ((float)outH / scale) - 14, text);
	}
	SDL_SetRenderScale(s_renderer, 1.0f, 1.0f);
}

static void CountFrame(void)
{
	uint64_t now = SDL_GetTicks();

	if (now - s_fpsStart >= 500)
	{
		s_fps		= (float)s_fpsFrames * 1000.0f / (float)(now - s_fpsStart);
		s_fpsStart	= now;
		s_fpsFrames = 0;
	}
	s_fpsFrames++;
}

void Render_Present(Frame image, uint32_t aspectW, uint32_t aspectH)
{
	SDL_FRect dst;

	if (!s_renderer || !image.pixels)
		return;
	if (s_texture)
	{
		float w = 0, h = 0;

		SDL_GetTextureSize(s_texture, &w, &h);
		if ((uint32_t)w != image.width || (uint32_t)h != image.height)
		{
			SDL_DestroyTexture(s_texture);
			s_texture = NULL;
		}
	}
	if (!s_texture)
	{
		s_texture = SDL_CreateTexture(s_renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, (int)image.width,
									  (int)image.height);
		if (!s_texture)
			return;
		SDL_SetTextureScaleMode(s_texture, s_filter == FILTER_NEAREST ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR);
	}

	SDL_UpdateTexture(s_texture, NULL, image.pixels, (int)(image.width * sizeof(uint32_t)));
	SDL_SetRenderDrawColor(s_renderer, 0, 0, 0, 255);
	SDL_RenderClear(s_renderer);
	dst = Destination(aspectW, aspectH);
	SDL_RenderTexture(s_renderer, s_texture, NULL, &dst);
	DrawOverlay();
	SDL_RenderPresent(s_renderer);
	CountFrame();
}

void Render_PresentBlank(void)
{
	if (!s_renderer)
		return;
	SDL_SetRenderDrawColor(s_renderer, 0, 0, 0, 255);
	SDL_RenderClear(s_renderer);
	DrawOverlay();
	SDL_RenderPresent(s_renderer);
	CountFrame();
}

bool Render_Screenshot(Frame frame, const char* path)
{
	SDL_Surface* surface;
	bool ok;

	if (!frame.pixels)
		return (false);
	surface = SDL_CreateSurfaceFrom((int)frame.width, (int)frame.height, SDL_PIXELFORMAT_RGBA32, (void*)frame.pixels,
									(int)(frame.width * 4));
	if (!surface)
		return (false);
	ok = SDL_SaveBMP(surface, path);
	SDL_DestroySurface(surface);
	return (ok);
}

const char* Render_BackendName(void)
{
	return (s_renderer ? SDL_GetRendererName(s_renderer) : "none");
}
