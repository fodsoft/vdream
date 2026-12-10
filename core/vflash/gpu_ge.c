// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "gpu_ge.h"

static const GpuGeBackend* s_be;

static const GpuGeBackend* BackendOf(GpuGeApi api)
{
	switch (api)
	{
		case GPUGE_API_OPENGL:
		case GPUGE_API_GLES:
			return GpuGl_Backend();
		case GPUGE_API_VULKAN:
			return GpuVk_Backend();
		case GPUGE_API_D3D11:
			return GpuD3d11_Backend();
		case GPUGE_API_D3D12:
			return GpuD3d12_Backend();
		default:
			return NULL;
	}
}

int GpuGe_ListAdapters(GpuGeApi api, char* out, size_t size)
{
	const GpuGeBackend* be = BackendOf(api);

	if (out && size)
		out[0] = 0;
	return be ? be->list_adapters(api, out, size) : 0;
}

bool GpuGe_Open(GpuGeApi api, const char* adapter)
{
	const GpuGeBackend* be = BackendOf(api);

	GpuGe_Close();
	if (!be || !be->open(api, adapter))
		return false;
	s_be = be;
	return true;
}

void GpuGe_Close(void)
{
	const GpuGeBackend* be = s_be;

	s_be = NULL;
	if (be)
		be->close();
}

bool GpuGe_IsOpen(void)
{
	return s_be && s_be->is_open();
}

const char* GpuGe_DeviceName(void)
{
	return s_be ? s_be->device_name() : "";
}

bool GpuGe_SetScale(int scale)
{
	return s_be && s_be->set_scale(scale);
}

void GpuGe_ClearSlot(int slot)
{
	if (s_be)
		s_be->clear_slot(slot);
}

void GpuGe_ClearPlanes(void)
{
	if (s_be)
		s_be->clear_planes();
}

void GpuGe_Texture(int id, int w, int h, const uint8_t* rgba)
{
	if (s_be)
		s_be->texture(id, w, h, rgba);
}

void GpuGe_Backdrop(int x0, int y0, int w, int h, const uint16_t* px)
{
	if (s_be)
		s_be->backdrop(x0, y0, w, h, px);
}

void GpuGe_Fill(const GpuFill* f)
{
	if (s_be)
		s_be->fill(f);
}

void GpuGe_DepthFill(int x0, int y0, int x1, int y1, float depth)
{
	if (s_be)
		s_be->depth_fill(x0, y0, x1, y1, depth);
}

void GpuGe_Sprite(const GpuSprite* s)
{
	if (s_be)
		s_be->sprite(s);
}

void GpuGe_Tris(const GpuTriState* st, const float* tris, int count)
{
	if (s_be)
		s_be->tris(st, tris, count);
}

void GpuGe_Flush(void)
{
	if (s_be && s_be->flush)
		s_be->flush();
}

void GpuGe_Sync(void)
{
	if (s_be)
		s_be->sync();
}

void GpuGe_Read(int slot, uint16_t* dst, int row0, int row1, int col0, int col1)
{
	if (s_be)
		s_be->read(slot, dst, row0, row1, col0, col1);
}
