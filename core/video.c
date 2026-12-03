// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "video.h"
#include "platform.h"
#include "threads.h"
#include <stdlib.h>
#include <string.h>

static uint32_t* s_back;
static uint32_t* s_front;
static uint32_t s_capacity; /* pixels per buffer */
static uint32_t s_width;
static uint32_t s_height;
static uint32_t s_frontWidth;
static uint32_t s_frontHeight;
static SpinLock s_lock;
static uint32_t s_skip;
static uint32_t s_counter;
static bool s_render = true;
static bool s_null;

typedef struct
{
	const uint32_t* src;
	uint32_t* dst;
	uint32_t width;
} PublishJob;

static void PublishRows(uint32_t begin, uint32_t end, void* user)
{
	const PublishJob* job = (const PublishJob*)user;
	size_t first		  = (size_t)begin * job->width;
	size_t last			  = (size_t)end * job->width;

	for (size_t i = first; i < last; i++)
		job->dst[i] = job->src[i] | 0xFF000000u;
}

void Video_Init(uint32_t maxWidth, uint32_t maxHeight)
{
	Video_Shutdown();
	s_capacity = maxWidth * maxHeight;
	s_back	   = (uint32_t*)calloc(s_capacity, sizeof(uint32_t));
	s_front	   = (uint32_t*)calloc(s_capacity, sizeof(uint32_t));
	s_skip	   = 0;
	s_counter  = 0;
	s_render   = true;
	Video_SetSize(320, 240);
	s_frontWidth  = s_width;
	s_frontHeight = s_height;
}

void Video_Shutdown(void)
{
	free(s_back);
	free(s_front);
	s_back	   = NULL;
	s_front	   = NULL;
	s_capacity = 0;
	s_width	   = 0;
	s_height   = 0;
}

void Video_SetSize(uint32_t width, uint32_t height)
{
	if (width == 0 || height == 0 || width * height > s_capacity)
		return;
	s_width	 = width;
	s_height = height;
}

void Video_BeginFrame(void)
{
	s_render = (s_counter == 0) && !s_null;
}

void Video_EndFrame(void)
{
	if (s_render && s_back && s_front)
	{
		SpinLock_Lock(&s_lock);
		/* Frames are published opaque. The systems leave alpha at 0 for
		 * "nothing drawn" and 255 for sprites, and both hosts blend by alpha
		 * over black while the scaler filters compare and interpolate whole
		 * 32-bit pixels: that dirtied every edge. */
		{
			PublishJob job = {s_back, s_front, s_width};

			Threads_ParallelFor(s_height, 64, PublishRows, &job);
		}
		s_frontWidth  = s_width;
		s_frontHeight = s_height;
		SpinLock_Unlock(&s_lock);
	}
	if (++s_counter > s_skip)
		s_counter = 0;
}

Frame Video_GetFrame(void)
{
	Frame frame;

	SpinLock_Lock(&s_lock);

	frame.pixels = s_front;
	frame.width	 = s_frontWidth;
	frame.height = s_frontHeight;
	SpinLock_Unlock(&s_lock);
	return (frame);
}

void Video_SetFrameSkip(uint32_t skip)
{
	s_skip	  = skip;
	s_counter = 0;
}

uint32_t Video_GetFrameSkip(void)
{
	return (s_skip);
}

void Video_SetNull(bool enable)
{
	s_null = enable;
}

bool Video_ShouldRender(void)
{
	return (s_render);
}

uint32_t* Video_GetLine(uint16_t line)
{
	if (!s_back || line >= s_height)
		return (NULL);
	return (s_back + (size_t)line * s_width);
}
