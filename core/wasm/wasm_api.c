// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

/* Flat C surface of the core for JavaScript (the WebAssembly build). It only
 * wraps core.h with plain integers and pointers, so cwrap / ccall can call it:
 * no struct returns, no callbacks. A page keeps the game file in the module's
 * virtual file system (FS.writeFile) and passes its path. */
#include "core.h"
#include <emscripten/emscripten.h>
#include <stdint.h>

EMSCRIPTEN_KEEPALIVE int vd_open(int console, const char* path, int homebrew)
{
	Console used = (Console)console;

	Core_SetDataDir("/");
	Core_SetHomebrew(homebrew != 0);
	return (int)Core_OpenGameAuto((Console)console, path, true, true, &used);
}

EMSCRIPTEN_KEEPALIVE int vd_boot_bios(void)
{
	if (!Core_Init(CONSOLE_VFLASH))
		return (int)CORE_ERR_NO_CONSOLE;
	return (int)Core_BootBios(NULL);
}

EMSCRIPTEN_KEEPALIVE const char* vd_status_text(int status)
{
	return Core_StatusText((CoreStatus)status);
}

EMSCRIPTEN_KEEPALIVE void vd_set_bios(int console, const char* path, int use)
{
	Core_SetBiosConfig((Console)console, path, use != 0);
}

EMSCRIPTEN_KEEPALIVE void vd_run_frame(void)
{
	Core_RunFrame();
}

/* The finished picture: RGBA8, vd_frame_width() x vd_frame_height(). */
EMSCRIPTEN_KEEPALIVE const uint32_t* vd_frame_pixels(void)
{
	return Core_GetFrame().pixels;
}
EMSCRIPTEN_KEEPALIVE int vd_frame_width(void)
{
	return (int)Core_GetFrame().width;
}
EMSCRIPTEN_KEEPALIVE int vd_frame_height(void)
{
	return (int)Core_GetFrame().height;
}

/* Interleaved signed 16-bit stereo; returns the frames written. */
EMSCRIPTEN_KEEPALIVE int vd_audio(int16_t* out, int maxFrames)
{
	return (int)Core_GetAudio(out, (uint32_t)maxFrames);
}
EMSCRIPTEN_KEEPALIVE int vd_sample_rate(void)
{
	return (int)Core_GetSampleRate();
}
EMSCRIPTEN_KEEPALIVE double vd_frame_rate(void)
{
	return Core_GetFrameRate();
}

EMSCRIPTEN_KEEPALIVE void vd_input(int port, unsigned mask)
{
	Core_SetInputPort((uint32_t)port, mask);
}
EMSCRIPTEN_KEEPALIVE void vd_reset(void)
{
	Core_Reset();
}
EMSCRIPTEN_KEEPALIVE void vd_shutdown(void)
{
	Core_Shutdown();
}
EMSCRIPTEN_KEEPALIVE const char* vd_fault(void)
{
	return Core_GetFault();
}
EMSCRIPTEN_KEEPALIVE void vd_resolution(int k)
{
	Core_SetInternalResolution((uint32_t)k);
}
EMSCRIPTEN_KEEPALIVE void vd_free_cam(int on)
{
	Core_FreeCamEnable(on != 0);
}

/* The module is driven from JavaScript; nothing runs on start. */
int main(void)
{
	return 0;
}
