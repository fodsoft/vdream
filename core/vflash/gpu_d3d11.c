// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "gpu_ge.h"

#ifndef _WIN32

const GpuGeBackend* GpuD3d11_Backend(void)
{
	return NULL;
}

#else

#	define COBJMACROS
#	include "gpu_cmd.h"
#	include "log.h"
#	include <d3d11.h>
#	include <dxgi.h>
#	include <stdio.h>
#	include "gpu_dxgi.h"
#	include "gpu_hlsl.h"

/* Direct3D 11 back end of the graphics engine's finer pass (see gpu_ge.h), written to
 * do exactly what gpu_gl.c does: the same targets, the same shader maths, the same
 * order of work. d3d11.dll, dxgi.dll and d3dcompiler_47.dll are loaded when the
 * renderer is chosen, so a machine without them just cannot select it.
 *
 * Differences from the OpenGL one that matter when reading the two side by side:
 *  - clip space has +y at the top of the texture, so the vertex shaders negate y; the
 *    pixel (x, y) is still the texel (x, y) in both;
 *  - integer render targets are cleared by drawing a rectangle (no float clear values);
 *  - the read-back copies into a staging texture band by band instead of packing to RGBA8;
 *  - the blend copy is CopySubresourceRegion instead of a framebuffer blit. */

typedef HRESULT(WINAPI* PFN_D3D11CreateDevice)(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL*,
											   UINT, UINT, ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);
typedef HRESULT(WINAPI* PFN_D3DCompileFn)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR,
										  LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

/* One constant buffer for every shader. The layout is the cbuffer below, 16 bytes a row. */
typedef struct
{
	float rect[4];
	float dim[2];
	uint32_t color;
	float depth;
	int32_t wm, hm, scale, blendOn;
	uint32_t blendK;
	int32_t needDst, filter, textured;
	int32_t litFog, fog;
	float fs, fe;
	uint32_t fogCol;
	int32_t a4444, k, smooth;
	int32_t org[2], uv[2];
	int32_t size[2];
	int32_t tint;
	uint32_t cw;
	int32_t t4444, da;
	uint32_t flat;
	float sz;
} Cb;

typedef char CbSizeCheck[sizeof(Cb) == 144 ? 1 : -1];

typedef struct
{
	int dim, scale;
	HMODULE d3d11, compiler;
	PFN_D3D11CreateDevice createDevice;
	PFN_D3DCompileFn compile;
	ID3D11Device* dev;
	ID3D11DeviceContext* ctx;
	ID3D11Texture2D *col[GPUGE_SLOTS], *abuf, *depth, *dstCopy, *aCopy, *back, *stage;
	ID3D11RenderTargetView *rtv[GPUGE_SLOTS], *artv;
	ID3D11DepthStencilView* dsv;
	ID3D11ShaderResourceView *dstSrv, *aSrv, *backSrv;
	ID3D11Texture2D* tex[GPUGE_TEXTURES];
	ID3D11ShaderResourceView* texSrv[GPUGE_TEXTURES];
	int texW[GPUGE_TEXTURES], texH[GPUGE_TEXTURES];
	ID3D11VertexShader *vsRect, *vsTri;
	ID3D11PixelShader *psRect, *psTri, *psSprite;
	ID3D11InputLayout* layout;
	ID3D11Buffer *cb, *vbo;
	size_t vboSize;
	ID3D11BlendState *bsAll, *bsRt0, *bsNone;
	ID3D11DepthStencilState *dss[3][2], *dssOff;
	ID3D11RasterizerState* rs;
	char device[160];
} D3d;

static D3d G;

#	define RELEASE(p)                                                                                                 \
		do                                                                                                             \
		{                                                                                                              \
			if (p)                                                                                                     \
				IUnknown_Release(p);                                                                                   \
			(p) = NULL;                                                                                                \
		} while (0)

/* ---- shaders ------------------------------------------------------------------------ */

static ID3DBlob* CompileShader(const char* const* parts, int n, const char* entry, const char* target)
{
	size_t len = 0, at = 0;
	char* src;
	ID3DBlob *code = NULL, *err = NULL;
	HRESULT hr;

	for (int i = 0; i < n; i++)
		len += strlen(parts[i]);
	src = (char*)malloc(len + 1);
	if (!src)
		return NULL;
	for (int i = 0; i < n; i++)
	{
		size_t l = strlen(parts[i]);

		memcpy(src + at, parts[i], l);
		at += l;
	}
	src[len] = 0;
	hr		 = G.compile(src, len, "vdream.hlsl", NULL, NULL, entry, target, 1u << 15, 0, &code, &err);
	free(src);
	if (FAILED(hr))
	{
		Log_Error("Gpu", "HLSL error in %s: %s", entry,
				  err ? (const char*)ID3D10Blob_GetBufferPointer(err) : "no message");
		RELEASE(err);
		return NULL;
	}
	RELEASE(err);
	return code;
}

static bool MakeShaders(void)
{
	const char* rect[]	 = {k_hlsl_common, k_hlsl_rect};
	const char* tri[]	 = {k_hlsl_common, k_hlsl_rect, k_hlsl_tri};
	const char* sprite[] = {k_hlsl_common, k_hlsl_rect, k_hlsl_tri, k_hlsl_sprite};
	ID3DBlob* vsRect	 = CompileShader(rect, 2, "VSRect", "vs_4_0");
	ID3DBlob* psRect	 = CompileShader(rect, 2, "PSRect", "ps_4_0");
	ID3DBlob* vsTri		 = CompileShader(tri, 3, "VSTri", "vs_4_0");
	ID3DBlob* psTri		 = CompileShader(tri, 3, "PSTri", "ps_4_0");
	ID3DBlob* psSprite	 = CompileShader(sprite, 4, "PSSprite", "ps_4_0");
	bool ok				 = vsRect && psRect && vsTri && psTri && psSprite;
	D3D11_INPUT_ELEMENT_DESC elements[8];

	if (ok)
	{
		ok = SUCCEEDED(ID3D11Device_CreateVertexShader(G.dev, ID3D10Blob_GetBufferPointer(vsRect),
													   ID3D10Blob_GetBufferSize(vsRect), NULL, &G.vsRect)) &&
			 SUCCEEDED(ID3D11Device_CreatePixelShader(G.dev, ID3D10Blob_GetBufferPointer(psRect),
													  ID3D10Blob_GetBufferSize(psRect), NULL, &G.psRect)) &&
			 SUCCEEDED(ID3D11Device_CreateVertexShader(G.dev, ID3D10Blob_GetBufferPointer(vsTri),
													   ID3D10Blob_GetBufferSize(vsTri), NULL, &G.vsTri)) &&
			 SUCCEEDED(ID3D11Device_CreatePixelShader(G.dev, ID3D10Blob_GetBufferPointer(psTri),
													  ID3D10Blob_GetBufferSize(psTri), NULL, &G.psTri)) &&
			 SUCCEEDED(ID3D11Device_CreatePixelShader(G.dev, ID3D10Blob_GetBufferPointer(psSprite),
													  ID3D10Blob_GetBufferSize(psSprite), NULL, &G.psSprite));
	}
	if (ok)
	{
		memset(elements, 0, sizeof(elements));
		for (UINT i = 0; i < 8; i++)
		{
			elements[i].SemanticName		 = "TEXCOORD";
			elements[i].SemanticIndex		 = i;
			elements[i].Format				 = DXGI_FORMAT_R32G32B32A32_FLOAT;
			elements[i].InputSlot			 = 0;
			elements[i].AlignedByteOffset	 = i * 16;
			elements[i].InputSlotClass		 = D3D11_INPUT_PER_INSTANCE_DATA;
			elements[i].InstanceDataStepRate = 1;
		}
		ok = SUCCEEDED(ID3D11Device_CreateInputLayout(G.dev, elements, 8, ID3D10Blob_GetBufferPointer(vsTri),
													  ID3D10Blob_GetBufferSize(vsTri), &G.layout));
	}
	RELEASE(vsRect);
	RELEASE(psRect);
	RELEASE(vsTri);
	RELEASE(psTri);
	RELEASE(psSprite);
	return ok;
}

/* ---- state objects ---------------------------------------------------------------------- */

static ID3D11BlendState* MakeBlend(UINT mask0, UINT mask1)
{
	D3D11_BLEND_DESC bd;
	ID3D11BlendState* bs = NULL;

	memset(&bd, 0, sizeof(bd));
	bd.IndependentBlendEnable = TRUE;
	for (int i = 0; i < 8; i++)
	{
		bd.RenderTarget[i].BlendEnable			 = FALSE;
		bd.RenderTarget[i].SrcBlend				 = D3D11_BLEND_ONE;
		bd.RenderTarget[i].DestBlend			 = D3D11_BLEND_ZERO;
		bd.RenderTarget[i].BlendOp				 = D3D11_BLEND_OP_ADD;
		bd.RenderTarget[i].SrcBlendAlpha		 = D3D11_BLEND_ONE;
		bd.RenderTarget[i].DestBlendAlpha		 = D3D11_BLEND_ZERO;
		bd.RenderTarget[i].BlendOpAlpha			 = D3D11_BLEND_OP_ADD;
		bd.RenderTarget[i].RenderTargetWriteMask = i == 0 ? mask0 : (i == 1 ? mask1 : 0);
	}
	if (FAILED(ID3D11Device_CreateBlendState(G.dev, &bd, &bs)))
		return NULL;
	return bs;
}

static ID3D11DepthStencilState* MakeDepth(bool enable, D3D11_COMPARISON_FUNC func, bool write)
{
	D3D11_DEPTH_STENCIL_DESC dd;
	ID3D11DepthStencilState* ds = NULL;

	memset(&dd, 0, sizeof(dd));
	dd.DepthEnable					= enable ? TRUE : FALSE;
	dd.DepthWriteMask				= write ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
	dd.DepthFunc					= func;
	dd.StencilEnable				= FALSE;
	dd.StencilReadMask				= 0xFF;
	dd.StencilWriteMask				= 0xFF;
	dd.FrontFace.StencilFailOp		= D3D11_STENCIL_OP_KEEP;
	dd.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
	dd.FrontFace.StencilPassOp		= D3D11_STENCIL_OP_KEEP;
	dd.FrontFace.StencilFunc		= D3D11_COMPARISON_ALWAYS;
	dd.BackFace						= dd.FrontFace;
	if (FAILED(ID3D11Device_CreateDepthStencilState(G.dev, &dd, &ds)))
		return NULL;
	return ds;
}

static bool MakeStates(void)
{
	static const D3D11_COMPARISON_FUNC funcs[3] = {D3D11_COMPARISON_LESS, D3D11_COMPARISON_LESS_EQUAL,
												   D3D11_COMPARISON_ALWAYS};
	D3D11_RASTERIZER_DESC rd;
	D3D11_BUFFER_DESC bd;
	D3D11_TEXTURE2D_DESC td;
	bool ok;

	G.bsAll	 = MakeBlend(D3D11_COLOR_WRITE_ENABLE_ALL, D3D11_COLOR_WRITE_ENABLE_ALL);
	G.bsRt0	 = MakeBlend(D3D11_COLOR_WRITE_ENABLE_ALL, 0);
	G.bsNone = MakeBlend(0, 0);
	ok		 = G.bsAll && G.bsRt0 && G.bsNone;
	for (int f = 0; f < 3 && ok; f++)
	{
		for (int w = 0; w < 2 && ok; w++)
		{
			G.dss[f][w] = MakeDepth(true, funcs[f], w != 0);
			ok			= G.dss[f][w] != NULL;
		}
	}
	G.dssOff = MakeDepth(false, D3D11_COMPARISON_ALWAYS, false);
	ok		 = ok && G.dssOff;

	memset(&rd, 0, sizeof(rd));
	rd.FillMode		   = D3D11_FILL_SOLID;
	rd.CullMode		   = D3D11_CULL_NONE;
	rd.DepthClipEnable = TRUE;
	rd.ScissorEnable   = TRUE;
	ok				   = ok && SUCCEEDED(ID3D11Device_CreateRasterizerState(G.dev, &rd, &G.rs));

	memset(&bd, 0, sizeof(bd));
	bd.ByteWidth	  = sizeof(Cb);
	bd.Usage		  = D3D11_USAGE_DYNAMIC;
	bd.BindFlags	  = D3D11_BIND_CONSTANT_BUFFER;
	bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	ok				  = ok && SUCCEEDED(ID3D11Device_CreateBuffer(G.dev, &bd, NULL, &G.cb));

	/* what a blend onto a pixel nothing has drawn yet mixes with: the guest's own 1024 x 1024 picture */
	memset(&td, 0, sizeof(td));
	td.Width			= 1024;
	td.Height			= 1024;
	td.MipLevels		= 1;
	td.ArraySize		= 1;
	td.Format			= DXGI_FORMAT_R16_UINT;
	td.SampleDesc.Count = 1;
	td.Usage			= D3D11_USAGE_DEFAULT;
	td.BindFlags		= D3D11_BIND_SHADER_RESOURCE;
	ok					= ok && SUCCEEDED(ID3D11Device_CreateTexture2D(G.dev, &td, NULL, &G.back)) &&
		 SUCCEEDED(ID3D11Device_CreateShaderResourceView(G.dev, (ID3D11Resource*)G.back, NULL, &G.backSrv));
	return ok;
}

/* ---- targets --------------------------------------------------------------------------- */

static ID3D11Texture2D* NewTexture(int w, int h, DXGI_FORMAT fmt, UINT bind, D3D11_USAGE usage, UINT cpu)
{
	D3D11_TEXTURE2D_DESC td;
	ID3D11Texture2D* t = NULL;

	memset(&td, 0, sizeof(td));
	td.Width			= (UINT)w;
	td.Height			= (UINT)h;
	td.MipLevels		= 1;
	td.ArraySize		= 1;
	td.Format			= fmt;
	td.SampleDesc.Count = 1;
	td.Usage			= usage;
	td.BindFlags		= bind;
	td.CPUAccessFlags	= cpu;
	if (FAILED(ID3D11Device_CreateTexture2D(G.dev, &td, NULL, &t)))
		return NULL;
	return t;
}

static void FreeTargets(void)
{
	ID3D11DeviceContext_ClearState(G.ctx);
	for (int i = 0; i < GPUGE_SLOTS; i++)
	{
		RELEASE(G.rtv[i]);
		RELEASE(G.col[i]);
	}
	RELEASE(G.artv);
	RELEASE(G.dsv);
	RELEASE(G.dstSrv);
	RELEASE(G.aSrv);
	RELEASE(G.abuf);
	RELEASE(G.depth);
	RELEASE(G.dstCopy);
	RELEASE(G.aCopy);
	RELEASE(G.stage);
}

static void SetScissor(int top)
{
	D3D11_RECT r;

	r.left	 = 0;
	r.top	 = top < 0 ? 0 : (top > G.dim ? G.dim : top);
	r.right	 = G.dim;
	r.bottom = G.dim;
	ID3D11DeviceContext_RSSetScissorRects(G.ctx, 1, &r);
}

/* func: 0 less, 1 less or equal, 2 always */
static void SetDepth(bool test, int func, bool write)
{
	ID3D11DeviceContext_OMSetDepthStencilState(G.ctx, test ? G.dss[func][write ? 1 : 0] : G.dssOff, 0);
}

static void UseTarget(int slot, ID3D11BlendState* blend)
{
	ID3D11RenderTargetView* rt[2] = {G.rtv[slot], G.artv};
	D3D11_VIEWPORT vp;

	vp.TopLeftX = 0.0f;
	vp.TopLeftY = 0.0f;
	vp.Width	= (float)G.dim;
	vp.Height	= (float)G.dim;
	vp.MinDepth = 0.0f;
	vp.MaxDepth = 1.0f;
	ID3D11DeviceContext_OMSetRenderTargets(G.ctx, 2, rt, G.dsv);
	ID3D11DeviceContext_RSSetViewports(G.ctx, 1, &vp);
	ID3D11DeviceContext_RSSetState(G.ctx, G.rs);
	ID3D11DeviceContext_OMSetBlendState(G.ctx, blend, NULL, 0xFFFFFFFFu);
}

static void SetCb(const Cb* cb)
{
	D3D11_MAPPED_SUBRESOURCE m;

	if (FAILED(ID3D11DeviceContext_Map(G.ctx, (ID3D11Resource*)G.cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
		return;
	memcpy(m.pData, cb, sizeof(*cb));
	ID3D11DeviceContext_Unmap(G.ctx, (ID3D11Resource*)G.cb, 0);
	ID3D11DeviceContext_VSSetConstantBuffers(G.ctx, 0, 1, &G.cb);
	ID3D11DeviceContext_PSSetConstantBuffers(G.ctx, 0, 1, &G.cb);
}

static void DrawQuad(const Cb* cb, ID3D11PixelShader* ps)
{
	SetCb(cb);
	ID3D11DeviceContext_IASetInputLayout(G.ctx, NULL);
	ID3D11DeviceContext_IASetPrimitiveTopology(G.ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
	ID3D11DeviceContext_VSSetShader(G.ctx, G.vsRect, NULL, 0);
	ID3D11DeviceContext_PSSetShader(G.ctx, ps, NULL, 0);
	ID3D11DeviceContext_Draw(G.ctx, 4, 0);
}

/* A rectangle of one colour over the whole target, depth test off (so depth and the alpha plane are left alone). */
static void ClearSlotD3d(int slot)
{
	Cb cb;

	memset(&cb, 0, sizeof(cb));
	UseTarget(slot, G.bsRt0);
	SetScissor(0);
	SetDepth(false, 2, false);
	cb.rect[2] = (float)G.dim;
	cb.rect[3] = (float)G.dim;
	cb.dim[0]  = (float)G.dim;
	cb.dim[1]  = (float)G.dim;
	cb.color   = 0x8000u;
	cb.depth   = 1e30f;
	DrawQuad(&cb, G.psRect);
}

static void ClearPlanesD3d(void)
{
	const float zero[4] = {0.0f, 0.0f, 0.0f, 0.0f};

	ID3D11DeviceContext_ClearRenderTargetView(G.ctx, G.artv, zero);
	ID3D11DeviceContext_ClearDepthStencilView(G.ctx, G.dsv, D3D11_CLEAR_DEPTH, 1.0f, 0);
}

static bool MakeTargets(int scale)
{
	const int dim = 1024 * scale;
	D3D11_DEPTH_STENCIL_VIEW_DESC dv;

	FreeTargets();
	G.scale	  = scale;
	G.dim	  = dim;
	G.abuf	  = NewTexture(dim, dim, DXGI_FORMAT_R8_UINT, D3D11_BIND_RENDER_TARGET, D3D11_USAGE_DEFAULT, 0);
	G.depth	  = NewTexture(dim, dim, DXGI_FORMAT_D32_FLOAT, D3D11_BIND_DEPTH_STENCIL, D3D11_USAGE_DEFAULT, 0);
	G.dstCopy = NewTexture(dim, dim, DXGI_FORMAT_R16_UINT, D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0);
	G.aCopy	  = NewTexture(dim, dim, DXGI_FORMAT_R8_UINT, D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0);
	/* read-back goes through bands of this many rows */
	G.stage = NewTexture(dim, 256, DXGI_FORMAT_R16_UINT, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ);
	if (!G.abuf || !G.depth || !G.dstCopy || !G.aCopy || !G.stage)
	{
		Log_Error("Gpu", "Direct3D 11: no memory for the targets of x%d", scale);
		return false;
	}
	for (int i = 0; i < GPUGE_SLOTS; i++)
	{
		G.col[i] = NewTexture(dim, dim, DXGI_FORMAT_R16_UINT, D3D11_BIND_RENDER_TARGET, D3D11_USAGE_DEFAULT, 0);
		if (!G.col[i] || FAILED(ID3D11Device_CreateRenderTargetView(G.dev, (ID3D11Resource*)G.col[i], NULL, &G.rtv[i])))
		{
			Log_Error("Gpu", "Direct3D 11: no memory for the targets of x%d", scale);
			return false;
		}
	}
	memset(&dv, 0, sizeof(dv));
	dv.Format		 = DXGI_FORMAT_D32_FLOAT;
	dv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
	if (FAILED(ID3D11Device_CreateRenderTargetView(G.dev, (ID3D11Resource*)G.abuf, NULL, &G.artv)) ||
		FAILED(ID3D11Device_CreateDepthStencilView(G.dev, (ID3D11Resource*)G.depth, &dv, &G.dsv)) ||
		FAILED(ID3D11Device_CreateShaderResourceView(G.dev, (ID3D11Resource*)G.dstCopy, NULL, &G.dstSrv)) ||
		FAILED(ID3D11Device_CreateShaderResourceView(G.dev, (ID3D11Resource*)G.aCopy, NULL, &G.aSrv)))
	{
		Log_Error("Gpu", "Direct3D 11: the views of x%d could not be made", scale);
		return false;
	}
	for (int i = 0; i < GPUGE_SLOTS; i++)
		ClearSlotD3d(i);
	ClearPlanesD3d();
	return true;
}

/* ---- drawing -------------------------------------------------------------------------- */

static void CopyRegion(int slot, int x0, int y0, int x1, int y1, bool alphaToo)
{
	D3D11_BOX box;

	if (x0 < 0)
		x0 = 0;
	if (y0 < 0)
		y0 = 0;
	if (x1 > G.dim)
		x1 = G.dim;
	if (y1 > G.dim)
		y1 = G.dim;
	if (x1 <= x0 || y1 <= y0)
		return;
	box.left   = (UINT)x0;
	box.top	   = (UINT)y0;
	box.front  = 0;
	box.right  = (UINT)x1;
	box.bottom = (UINT)y1;
	box.back   = 1;
	ID3D11DeviceContext_CopySubresourceRegion(G.ctx, (ID3D11Resource*)G.dstCopy, 0, (UINT)x0, (UINT)y0, 0,
											  (ID3D11Resource*)G.col[slot], 0, &box);
	if (alphaToo)
		ID3D11DeviceContext_CopySubresourceRegion(G.ctx, (ID3D11Resource*)G.aCopy, 0, (UINT)x0, (UINT)y0, 0,
												  (ID3D11Resource*)G.abuf, 0, &box);
}

static void BindTextures(int id)
{
	ID3D11ShaderResourceView* srv[4] = {NULL, G.dstSrv, G.backSrv, G.aSrv};

	if (id >= 0 && id < GPUGE_TEXTURES)
		srv[0] = G.texSrv[id];
	ID3D11DeviceContext_PSSetShaderResources(G.ctx, 0, 4, srv);
}

static void UnbindTextures(void)
{
	ID3D11ShaderResourceView* none[4] = {NULL, NULL, NULL, NULL};

	ID3D11DeviceContext_PSSetShaderResources(G.ctx, 0, 4, none);
}

static void DoFill(const GpuFill* f)
{
	Cb cb;

	if (f->x1 <= f->x0 || f->y1 <= f->y0)
		return;
	memset(&cb, 0, sizeof(cb));
	UseTarget(f->slot, G.bsAll);
	SetScissor(f->top);
	SetDepth(true, 2, true);
	cb.rect[0] = (float)f->x0;
	cb.rect[1] = (float)f->y0;
	cb.rect[2] = (float)f->x1;
	cb.rect[3] = (float)f->y1;
	cb.dim[0]  = (float)G.dim;
	cb.dim[1]  = (float)G.dim;
	cb.color   = f->color & 0xFFFFu;
	cb.depth   = 1e30f;
	DrawQuad(&cb, G.psRect);
}

static void DoDepthFill(int x0, int y0, int x1, int y1, float depth)
{
	Cb cb;

	if (x1 <= x0 || y1 <= y0)
		return;
	memset(&cb, 0, sizeof(cb));
	UseTarget(0, G.bsNone);
	SetScissor(0);
	SetDepth(true, 2, true);
	cb.rect[0] = (float)x0;
	cb.rect[1] = (float)y0;
	cb.rect[2] = (float)x1;
	cb.rect[3] = (float)y1;
	cb.dim[0]  = (float)G.dim;
	cb.dim[1]  = (float)G.dim;
	cb.depth   = depth;
	DrawQuad(&cb, G.psRect);
}

static void SetBlendFields(Cb* cb, int on, uint32_t k, int needDst, int scale)
{
	cb->blendOn = on;
	cb->blendK	= k;
	cb->needDst = needDst;
	cb->scale	= scale;
}

static void DoSprite(const GpuSprite* s)
{
	Cb cb;
	bool need = s->need_dst || s->da;

	if (s->x1 <= s->x0 || s->y1 <= s->y0)
		return;
	if (need)
		CopyRegion(s->slot, s->x0, s->y0, s->x1, s->y1, s->da != 0);
	memset(&cb, 0, sizeof(cb));
	UseTarget(s->slot, G.bsAll);
	SetScissor(s->top);
	if (s->sdepth)
		SetDepth(true, s->zenable ? 1 : 2, true);
	else
		SetDepth(false, 2, false);
	BindTextures(s->tex);
	cb.wm = s->wm;
	cb.hm = s->hm;
	SetBlendFields(&cb, s->blend_on, s->blend_k, need, s->scale);
	cb.dim[0]	= (float)G.dim;
	cb.dim[1]	= (float)G.dim;
	cb.rect[0]	= (float)s->x0;
	cb.rect[1]	= (float)s->y0;
	cb.rect[2]	= (float)s->x1;
	cb.rect[3]	= (float)s->y1;
	cb.org[0]	= s->ox;
	cb.org[1]	= s->oy;
	cb.k		= s->scale;
	cb.uv[0]	= s->u0;
	cb.uv[1]	= s->v0;
	cb.size[0]	= s->w;
	cb.size[1]	= s->h;
	cb.textured = s->tex >= 0;
	cb.smooth	= s->smooth;
	cb.tint		= s->tint;
	cb.cw		= s->cw;
	cb.t4444	= s->t4444;
	cb.da		= s->da;
	cb.flat		= s->flat;
	cb.sz		= s->sz;
	DrawQuad(&cb, G.psSprite);
	UnbindTextures();
}

static void DrawInstances(const float* tris, int count)
{
	const UINT stride = GPUGE_TRI_FLOATS * (UINT)sizeof(float);
	const UINT offset = 0;
	size_t bytes	  = (size_t)count * (size_t)stride;
	D3D11_MAPPED_SUBRESOURCE m;

	if (bytes > G.vboSize)
	{
		D3D11_BUFFER_DESC bd;
		size_t want = G.vboSize ? G.vboSize : (size_t)1 << 20;

		while (want < bytes)
			want *= 2;
		RELEASE(G.vbo);
		memset(&bd, 0, sizeof(bd));
		bd.ByteWidth	  = (UINT)want;
		bd.Usage		  = D3D11_USAGE_DYNAMIC;
		bd.BindFlags	  = D3D11_BIND_VERTEX_BUFFER;
		bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		if (FAILED(ID3D11Device_CreateBuffer(G.dev, &bd, NULL, &G.vbo)))
		{
			G.vboSize = 0;
			return;
		}
		G.vboSize = want;
	}
	if (FAILED(ID3D11DeviceContext_Map(G.ctx, (ID3D11Resource*)G.vbo, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
		return;
	memcpy(m.pData, tris, bytes);
	ID3D11DeviceContext_Unmap(G.ctx, (ID3D11Resource*)G.vbo, 0);
	ID3D11DeviceContext_IASetInputLayout(G.ctx, G.layout);
	ID3D11DeviceContext_IASetVertexBuffers(G.ctx, 0, 1, &G.vbo, &stride, &offset);
	ID3D11DeviceContext_IASetPrimitiveTopology(G.ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
	ID3D11DeviceContext_VSSetShader(G.ctx, G.vsTri, NULL, 0);
	ID3D11DeviceContext_PSSetShader(G.ctx, G.psTri, NULL, 0);
	ID3D11DeviceContext_DrawInstanced(G.ctx, 4, (UINT)count, 0, 0);
}

static void DoTris(const GpuTriState* st, const float* tris, int count)
{
	Cb cb;
	int start = 0;

	if (count <= 0)
		return;
	memset(&cb, 0, sizeof(cb));
	cb.dim[0] = (float)G.dim;
	cb.dim[1] = (float)G.dim;
	cb.wm	  = st->wm;
	cb.hm	  = st->hm;
	SetBlendFields(&cb, st->blend_on, st->blend_k, st->need_dst, st->scale);
	cb.filter	= st->filter;
	cb.textured = st->tex >= 0;
	cb.litFog	= st->litfog;
	cb.fog		= st->fog;
	cb.fs		= st->fs;
	cb.fe		= st->fe;
	cb.fogCol	= st->fogcol;
	cb.a4444	= st->a4444;
	if (!st->need_dst)
	{
		UseTarget(st->slot, G.bsAll);
		SetScissor(st->top);
		SetDepth(st->ztest || st->zwrite, st->ztest ? 0 : 2, st->zwrite != 0);
		BindTextures(st->tex);
		SetCb(&cb);
		DrawInstances(tris, count);
		UnbindTextures();
		return;
	}
	/* Blending reads what is already there: triangles that cannot touch each other go in one
	 * draw after one copy of their boxes, anything overlapping starts a new draw. */
	while (start < count)
	{
		int end = start, bx0 = 0x7FFFFFFF, by0 = 0x7FFFFFFF, bx1 = -1, by1 = -1;
		double sum = 0;

		while (end < count && end - start < 64)
		{
			const float* b = tris + (size_t)end * GPUGE_TRI_FLOATS + 28;
			int x0 = (int)b[0], y0 = (int)b[1], x1 = (int)b[2], y1 = (int)b[3];
			bool hit = false;

			for (int j = start; j < end && !hit; j++)
			{
				const float* o = tris + (size_t)j * GPUGE_TRI_FLOATS + 28;

				hit = x0 < (int)o[2] && (int)o[0] < x1 && y0 < (int)o[3] && (int)o[1] < y1;
			}
			if (hit)
				break;
			{
				int nx0 = x0 < bx0 ? x0 : bx0, ny0 = y0 < by0 ? y0 : by0, nx1 = x1 > bx1 ? x1 : bx1,
					ny1	   = y1 > by1 ? y1 : by1;
				double own = (double)(x1 - x0) * (double)(y1 - y0);

				if (end > start && (double)(nx1 - nx0) * (double)(ny1 - ny0) > 4.0 * (sum + own) + 4096.0)
					break;
				bx0 = nx0;
				by0 = ny0;
				bx1 = nx1;
				by1 = ny1;
				sum += own;
			}
			end++;
		}
		if (end == start)
			end = start + 1;
		CopyRegion(st->slot, bx0, by0, bx1, by1, false);
		UseTarget(st->slot, G.bsAll);
		SetScissor(st->top);
		SetDepth(st->ztest || st->zwrite, st->ztest ? 0 : 2, st->zwrite != 0);
		BindTextures(st->tex);
		SetCb(&cb);
		DrawInstances(tris + (size_t)start * GPUGE_TRI_FLOATS, end - start);
		UnbindTextures();
		start = end;
	}
}

static void DoTexture(int id, int w, int h, const uint8_t* rgba)
{
	if (id < 0 || id >= GPUGE_TEXTURES)
		return;
	if (!G.tex[id] || G.texW[id] != w || G.texH[id] != h)
	{
		RELEASE(G.texSrv[id]);
		RELEASE(G.tex[id]);
		G.tex[id] = NewTexture(w, h, DXGI_FORMAT_R8G8B8A8_UINT, D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0);
		if (!G.tex[id] ||
			FAILED(ID3D11Device_CreateShaderResourceView(G.dev, (ID3D11Resource*)G.tex[id], NULL, &G.texSrv[id])))
		{
			RELEASE(G.texSrv[id]);
			RELEASE(G.tex[id]);
			return;
		}
		G.texW[id] = w;
		G.texH[id] = h;
	}
	ID3D11DeviceContext_UpdateSubresource(G.ctx, (ID3D11Resource*)G.tex[id], 0, NULL, rgba, (UINT)w * 4, 0);
}

static void DoBackdrop(int x0, int y0, int w, int h, const uint16_t* px)
{
	D3D11_BOX box;

	if (w <= 0 || h <= 0 || x0 < 0 || y0 < 0 || x0 + w > 1024 || y0 + h > 1024)
		return;
	box.left   = (UINT)x0;
	box.top	   = (UINT)y0;
	box.front  = 0;
	box.right  = (UINT)(x0 + w);
	box.bottom = (UINT)(y0 + h);
	box.back   = 1;
	ID3D11DeviceContext_UpdateSubresource(G.ctx, (ID3D11Resource*)G.back, 0, &box, px, (UINT)w * 2, 0);
}

static void DoRead(int slot, uint16_t* dst, int row0, int row1, int col0, int col1)
{
	if (row0 < 0)
		row0 = 0;
	if (row1 > G.dim)
		row1 = G.dim;
	if (col0 < 0)
		col0 = 0;
	if (col1 > G.dim)
		col1 = G.dim;
	if (row1 <= row0 || col1 <= col0 || !dst)
		return;
	for (int r = row0; r < row1; r += 256)
	{
		int n = row1 - r < 256 ? row1 - r : 256;
		D3D11_BOX box;
		D3D11_MAPPED_SUBRESOURCE m;

		box.left   = (UINT)col0;
		box.top	   = (UINT)r;
		box.front  = 0;
		box.right  = (UINT)col1;
		box.bottom = (UINT)(r + n);
		box.back   = 1;
		ID3D11DeviceContext_CopySubresourceRegion(G.ctx, (ID3D11Resource*)G.stage, 0, 0, 0, 0,
												  (ID3D11Resource*)G.col[slot], 0, &box);
		if (FAILED(ID3D11DeviceContext_Map(G.ctx, (ID3D11Resource*)G.stage, 0, D3D11_MAP_READ, 0, &m)))
			return;
		for (int y = 0; y < n; y++)
			memcpy(dst + (size_t)(r + y) * (size_t)G.dim + (size_t)col0, (const uint8_t*)m.pData + (size_t)y * m.RowPitch,
				   (size_t)(col1 - col0) * 2);
		ID3D11DeviceContext_Unmap(G.ctx, (ID3D11Resource*)G.stage, 0);
	}
}

/* ---- device -------------------------------------------------------------------------------- */

static void Teardown(void)
{
	if (G.ctx)
	{
		ID3D11DeviceContext_ClearState(G.ctx);
		FreeTargets();
	}
	for (int i = 0; i < GPUGE_TEXTURES; i++)
	{
		RELEASE(G.texSrv[i]);
		RELEASE(G.tex[i]);
	}
	RELEASE(G.backSrv);
	RELEASE(G.back);
	RELEASE(G.vbo);
	RELEASE(G.cb);
	RELEASE(G.layout);
	RELEASE(G.vsRect);
	RELEASE(G.vsTri);
	RELEASE(G.psRect);
	RELEASE(G.psTri);
	RELEASE(G.psSprite);
	RELEASE(G.bsAll);
	RELEASE(G.bsRt0);
	RELEASE(G.bsNone);
	for (int f = 0; f < 3; f++)
	{
		for (int w = 0; w < 2; w++)
			RELEASE(G.dss[f][w]);
	}
	RELEASE(G.dssOff);
	RELEASE(G.rs);
	if (G.ctx)
		ID3D11DeviceContext_Flush(G.ctx);
	RELEASE(G.ctx);
	RELEASE(G.dev);
	memset(&G, 0, sizeof(G));
}

static const D3D_FEATURE_LEVEL k_levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
											 D3D_FEATURE_LEVEL_10_0};

static HRESULT CreateOn(PFN_D3D11CreateDevice create, IDXGIAdapter1* adapter, ID3D11Device** dev,
						ID3D11DeviceContext** ctx)
{
	D3D_FEATURE_LEVEL got;
	HRESULT hr = create((IDXGIAdapter*)adapter, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, k_levels, 4, D3D11_SDK_VERSION, dev,
						&got, ctx);

	/* a system without Direct3D 11.1 refuses a list that names it */
	if (FAILED(hr))
		hr = create((IDXGIAdapter*)adapter, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, k_levels + 1, 3, D3D11_SDK_VERSION, dev,
					&got, ctx);
	return hr;
}

static bool LoadLibs(void)
{
	if (G.createDevice && G.compile)
		return true;
	G.d3d11	   = LoadLibraryA("d3d11.dll");
	G.compiler = LoadLibraryA("d3dcompiler_47.dll");
	if (!G.d3d11 || !G.compiler)
		return false;
	G.createDevice = (PFN_D3D11CreateDevice)(void*)GetProcAddress(G.d3d11, "D3D11CreateDevice");
	G.compile	   = (PFN_D3DCompileFn)(void*)GetProcAddress(G.compiler, "D3DCompile");
	return G.createDevice && G.compile;
}

static bool OpsInit(GpuGeApi api, int device)
{
	DxgiAdapter list[DXGI_MAX_ADAPTERS];
	int n = DxgiList(list, DXGI_MAX_ADAPTERS);
	IDXGIAdapter1* adapter;

	(void)api;
	if (n < 1 || device < 0 || device >= n || !LoadLibs())
		return false;
	adapter = DxgiOpen(list[device].index);
	if (!adapter)
		return false;
	if (FAILED(CreateOn(G.createDevice, adapter, &G.dev, &G.ctx)))
	{
		IDXGIAdapter1_Release(adapter);
		Log_Error("Gpu", "Direct3D 11 could not start on %s", list[device].name);
		return false;
	}
	IDXGIAdapter1_Release(adapter);
	snprintf(G.device, sizeof(G.device), "%s", list[device].name);
	if (!MakeShaders() || !MakeStates())
	{
		Log_Error("Gpu", "Direct3D 11: shaders or state objects could not be made");
		return false;
	}
	return true;
}

static void OpsShutdown(void)
{
	Teardown();
}

static bool OpsScale(int scale)
{
	return MakeTargets(scale);
}

static void OpsClearSlot(int slot)
{
	ClearSlotD3d(slot);
}

static void OpsClearPlanes(void)
{
	ClearPlanesD3d();
}

static const GpuCmdOps k_ops = {OpsInit, OpsShutdown, OpsScale, OpsClearSlot, OpsClearPlanes, DoTexture, DoBackdrop,
								DoFill,	 DoDepthFill, DoSprite, DoTris,		  DoRead,		  NULL};

/* ---- public ---------------------------------------------------------------------------------- */

static int s_found = -1;
static char s_names[DXGI_MAX_ADAPTERS][160];

/* Cards that can really run Direct3D 11, looked for once (a test device per card is not free). */
static int ScanAdapters(void)
{
	DxgiAdapter list[DXGI_MAX_ADAPTERS];
	int n;
	int count = 0;

	if (s_found >= 0)
		return s_found;
	if (!LoadLibs())
		return s_found = 0;
	n = DxgiList(list, DXGI_MAX_ADAPTERS);
	for (int i = 0; i < n; i++)
	{
		IDXGIAdapter1* adapter = DxgiOpen(list[i].index);
		HRESULT hr;

		if (!adapter)
			continue;
		hr = CreateOn(G.createDevice, adapter, NULL, NULL);
		IDXGIAdapter1_Release(adapter);
		if (SUCCEEDED(hr))
			snprintf(s_names[count++], sizeof(s_names[0]), "%s", list[i].name);
	}
	return s_found = count;
}

static int D3d11_ListAdapters(GpuGeApi api, char* out, size_t size)
{
	size_t used = 0;
	int n;

	if (out && size)
		out[0] = 0;
	if (api != GPUGE_API_D3D11)
		return 0;
	n = ScanAdapters();
	for (int i = 0; i < n && out && size; i++)
	{
		int w = snprintf(out + used, used < size ? size - used : 0, "%s\n", s_names[i]);

		if (w > 0 && used + (size_t)w < size)
			used += (size_t)w;
	}
	return n;
}

static bool D3d11_Open(GpuGeApi api, const char* adapter)
{
	char list[4096];
	int count, index;

	if (api != GPUGE_API_D3D11)
		return false;
	GpuCmd_Close();
	count = D3d11_ListAdapters(api, list, sizeof(list));
	if (count < 1)
		return false;
	index = GpuCmd_FindAdapter(list, count, adapter);
	/* the list holds only cards that work, so its index is not DxgiList's: look the name up again */
	{
		DxgiAdapter all[DXGI_MAX_ADAPTERS];
		int n	   = DxgiList(all, DXGI_MAX_ADAPTERS);
		int wanted = index >= 0 ? index : 0;
		int device = -1;

		for (int i = 0; i < n; i++)
		{
			if (!strcmp(all[i].name, s_names[wanted]))
				device = i;
		}
		if (device < 0)
			return false;
		if (!GpuCmd_Start(&k_ops, api, device))
			return false;
	}
	Log_Info("Gpu", "Direct3D 11 renderer on %s", G.device);
	return true;
}

static const char* D3d11_DeviceName(void)
{
	return GpuCmd_IsOpen() ? G.device : "";
}

static const GpuGeBackend k_backend = {D3d11_ListAdapters, D3d11_Open,		GpuCmd_Close,	  GpuCmd_IsOpen,
									   D3d11_DeviceName,   GpuCmd_SetScale, GpuCmd_ClearSlot, GpuCmd_ClearPlanes,
									   GpuCmd_Texture,	   GpuCmd_Backdrop, GpuCmd_Fill,	  GpuCmd_DepthFill,
									   GpuCmd_Sprite,	   GpuCmd_Tris,		GpuCmd_Sync,	  GpuCmd_Read,
									   GpuCmd_Flush};

const GpuGeBackend* GpuD3d11_Backend(void)
{
	return &k_backend;
}

#endif
