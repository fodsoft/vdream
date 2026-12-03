// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VIDEO_H
#define VIDEO_H

#include "core.h"

#ifdef __cplusplus
extern "C"
{
#endif

	/* Double-buffered RGBA8 target shared by every system. The system draws into
	 * the back buffer and publishes it with EndFrame; hosts read the front one.
	 * The buffers are sized for the largest picture any console produces. */
	void Video_Init(uint32_t maxWidth, uint32_t maxHeight);
	void Video_Shutdown(void);

	/* The picture size can change between frames (V.Flash does). Rows are packed
	 * at the current width, so the size must be set before drawing a frame. */
	void Video_SetSize(uint32_t width, uint32_t height);

	void Video_BeginFrame(void);
	void Video_EndFrame(void);
	Frame Video_GetFrame(void);

	/* Renders one frame out of every (skip + 1). Skipped frames still emulate
	 * fully, only the pixel work is dropped. */
	void Video_SetFrameSkip(uint32_t skip);
	uint32_t Video_GetFrameSkip(void);

	/* Null output: no frame is ever rendered or published (the systems see the
	 * same thing as a skipped frame, so emulation is unaffected). */
	void Video_SetNull(bool enable);

	/* Polled by the systems while drawing so a skipped frame costs nothing. */
	bool Video_ShouldRender(void);
	uint32_t* Video_GetLine(uint16_t line);

#ifdef __cplusplus
}
#endif

#endif
