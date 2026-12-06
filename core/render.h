// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef RENDER_H
#define RENDER_H

#include "core.h"

struct SDL_Window;

/* Presents frames through SDL_Renderer, which already provides the
 * Direct3D/Vulkan/OpenGL/Metal/software drivers, so there is no per-API code
 * here. Pixel-art and antialiasing filters live in scaler.h; the only filter
 * choice left here is how the display stretches the picture. */
bool Render_Init(struct SDL_Window* window, RenderBackend backend);
void Render_Shutdown(void);
void Render_SetFilter(ScreenFilter filter);
ScreenFilter Render_GetFilter(void);
void Render_SetAspect(AspectMode mode);
void Render_SetIntegerScale(bool enabled);
void Render_SetVSync(bool enabled);
/* `image` is what gets drawn (possibly an upscaled frame); `aspectW` x `aspectH`
 * are the machine's native frame size, which decides the shape. */
void Render_Present(Frame image, uint32_t aspectW, uint32_t aspectH);

/* Null video: shows nothing but the on-screen messages and the FPS counter. */
void Render_PresentBlank(void);

/* On-screen text, shown for a couple of seconds. */
void Render_Message(const char* format, ...);
void Render_ShowFps(bool show);
bool Render_GetShowFps(void);

/* Saves the frame as a BMP, untouched by filters. */
bool Render_Screenshot(Frame frame, const char* path);

bool Render_IsBackendAvailable(RenderBackend backend);
const char* Render_BackendName(void);

#endif
