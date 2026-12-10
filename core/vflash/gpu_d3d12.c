// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "gpu_ge.h"

#if !defined(_WIN32) || !defined(__has_include)
#	define GPUD3D12_NONE 1
#elif !__has_include(<d3d12.h>)
#	define GPUD3D12_NONE 1
#endif

#ifdef GPUD3D12_NONE

const GpuGeBackend* GpuD3d12_Backend(void)
{
	return NULL;
}

#else

#	define COBJMACROS
#	include "gpu_cmd.h"
#	include "log.h"
#	include <d3d12.h>
#	include <dxgi.h>
#	include <stdio.h>
#	include "gpu_dxgi.h"
#	include "gpu_hlsl.h"

/* Direct3D 12 back end of the graphics engine's finer pass (see gpu_ge.h). The shaders, the
 * targets and the order of work are those of gpu_d3d11.c; what changes is how Direct3D 12 wants
 * things done:
 *  - the commands of one batch are recorded into one list and executed, and waited for, when the
 *    batch ends (GpuCmdOps.flush), so every upload and every constant can live in one upload ring
 *    that is rewound after the wait;
 *  - the 144 bytes of constants are root constants, so there is no constant buffer to manage;
 *  - resources stay in one state (render target, shader resource, depth write) and are moved
 *    only around the copies. */

typedef HRESULT(WINAPI* PFN_D3D12CreateDeviceFn)(IUnknown*, D3D_FEATURE_LEVEL, const GUID*, void**);
typedef HRESULT(WINAPI* PFN_D3D12SerializeRootSignatureFn)(const D3D12_ROOT_SIGNATURE_DESC*, D3D_ROOT_SIGNATURE_VERSION,
														   ID3DBlob**, ID3DBlob**);
typedef HRESULT(WINAPI* PFN_D3DCompileFn)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR,
										  LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

static const GUID k_iidDevice	= {0x189819f1, 0x1db6, 0x4b57, {0xbe, 0x54, 0x18, 0x21, 0x33, 0x9b, 0x85, 0xf7}};
static const GUID k_iidQueue	= {0x0ec870a6, 0x5d7e, 0x4c22, {0x8c, 0xfc, 0x5b, 0xaa, 0xe0, 0x76, 0x16, 0xed}};
static const GUID k_iidAlloc	= {0x6102dee4, 0xaf59, 0x4b09, {0xb9, 0x99, 0xb4, 0x4d, 0x73, 0xf0, 0x9b, 0x24}};
static const GUID k_iidList		= {0x5b160d0f, 0xac1b, 0x4185, {0x8b, 0xa8, 0xb3, 0xae, 0x42, 0xa5, 0xa4, 0x55}};
static const GUID k_iidFence	= {0x0a753dcf, 0xc4d8, 0x4b91, {0xad, 0xf6, 0xbe, 0x5a, 0x60, 0xd9, 0x5a, 0x76}};
static const GUID k_iidResource = {0x696442be, 0xa72e, 0x4059, {0xbc, 0x79, 0x5b, 0x5c, 0x98, 0x04, 0x0f, 0xad}};
static const GUID k_iidHeap		= {0x8efb471d, 0x616c, 0x4f49, {0x90, 0xf7, 0x12, 0x7b, 0xb7, 0x63, 0xfa, 0x51}};
static const GUID k_iidRoot		= {0xc54a6b66, 0x72df, 0x4ee8, {0x8b, 0xe5, 0xa9, 0x46, 0xa1, 0x42, 0x92, 0x14}};
static const GUID k_iidPipeline = {0x765a30f3, 0xf624, 0x4c6f, {0xa8, 0x28, 0xac, 0xe9, 0x48, 0x62, 0x24, 0x45}};

/* The constants, 144 bytes: the cbuffer of gpu_hlsl.h field for field. */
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

enum
{
	SH_RECT,
	SH_TRI,
	SH_SPRITE,
	SH_COUNT
};
enum
{
	MASK_ALL,
	MASK_RT0,
	MASK_NONE,
	MASK_COUNT
};
/* depth state: func * 2 + write for the three tests, then "off" */
#	define DS_OFF 6
#	define DS_COUNT 7
#	define SRV_DST 0
#	define SRV_BACK 1
#	define SRV_ACP 2
#	define SRV_NULL 3
#	define SRV_TEX 4
#	define SRV_TOTAL (SRV_TEX + GPUGE_TEXTURES)
#	define RING_BYTES ((size_t)64 << 20)
#	define BAND 256

typedef struct
{
	int dim, scale;
	HMODULE lib, compiler;
	PFN_D3D12CreateDeviceFn createDevice;
	PFN_D3D12SerializeRootSignatureFn serialize;
	PFN_D3DCompileFn compile;
	ID3D12Device* dev;
	ID3D12CommandQueue* queue;
	ID3D12CommandAllocator* alloc;
	ID3D12GraphicsCommandList* list;
	ID3D12Fence* fence;
	HANDLE event;
	UINT64 fenceValue;
	bool recording;
	ID3D12RootSignature* root;
	ID3D12DescriptorHeap *rtvHeap, *dsvHeap, *srvHeap;
	UINT rtvInc, srvInc;
	ID3D12Resource *col[GPUGE_SLOTS], *abuf, *depth, *dstCopy, *aCopy, *back, *ring, *readback;
	uint8_t* ringPtr;
	size_t ringAt;
	size_t readbackSize;
	ID3D12Resource* tex[GPUGE_TEXTURES];
	int texW[GPUGE_TEXTURES], texH[GPUGE_TEXTURES];
	ID3DBlob *vs[SH_COUNT], *ps[SH_COUNT];
	ID3D12PipelineState* pso[SH_COUNT][MASK_COUNT][DS_COUNT];
	char device[160];
} D12;

static D12 G;

#	define RELEASE(p)                                                                                                 \
		do                                                                                                             \
		{                                                                                                              \
			if (p)                                                                                                     \
				IUnknown_Release(p);                                                                                   \
			(p) = NULL;                                                                                                \
		} while (0)

/* ---- small helpers ------------------------------------------------------------------------- */

/* Both calls return a structure. The C headers declare them as returning it by value, but the
 * Microsoft ABI hands such results back through a hidden pointer that follows `this` (what the C++
 * compiler does), so they are called through the table with that signature. */
typedef D3D12_CPU_DESCRIPTOR_HANDLE*(STDMETHODCALLTYPE* HeapStartCpuFn)(ID3D12DescriptorHeap*,
																		D3D12_CPU_DESCRIPTOR_HANDLE*);
typedef D3D12_GPU_DESCRIPTOR_HANDLE*(STDMETHODCALLTYPE* HeapStartGpuFn)(ID3D12DescriptorHeap*,
																		D3D12_GPU_DESCRIPTOR_HANDLE*);

static D3D12_CPU_DESCRIPTOR_HANDLE HeapCpu(ID3D12DescriptorHeap* heap)
{
	D3D12_CPU_DESCRIPTOR_HANDLE h;

	((HeapStartCpuFn)(void*)heap->lpVtbl->GetCPUDescriptorHandleForHeapStart)(heap, &h);
	return h;
}

static D3D12_GPU_DESCRIPTOR_HANDLE HeapGpu(ID3D12DescriptorHeap* heap)
{
	D3D12_GPU_DESCRIPTOR_HANDLE h;

	((HeapStartGpuFn)(void*)heap->lpVtbl->GetGPUDescriptorHandleForHeapStart)(heap, &h);
	return h;
}

static D3D12_CPU_DESCRIPTOR_HANDLE RtvAt(int i)
{
	D3D12_CPU_DESCRIPTOR_HANDLE h = HeapCpu(G.rtvHeap);

	h.ptr += (SIZE_T)i * G.rtvInc;
	return h;
}

static D3D12_CPU_DESCRIPTOR_HANDLE SrvCpu(int i)
{
	D3D12_CPU_DESCRIPTOR_HANDLE h = HeapCpu(G.srvHeap);

	h.ptr += (SIZE_T)i * G.srvInc;
	return h;
}

static D3D12_GPU_DESCRIPTOR_HANDLE SrvGpu(int i)
{
	D3D12_GPU_DESCRIPTOR_HANDLE h = HeapGpu(G.srvHeap);

	h.ptr += (UINT64)i * G.srvInc;
	return h;
}

static void MakeSrv(ID3D12Resource* res, DXGI_FORMAT fmt, int index)
{
	D3D12_SHADER_RESOURCE_VIEW_DESC sd;

	memset(&sd, 0, sizeof(sd));
	sd.Format				   = fmt;
	sd.ViewDimension		   = D3D12_SRV_DIMENSION_TEXTURE2D;
	sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	sd.Texture2D.MipLevels	   = 1;
	ID3D12Device_CreateShaderResourceView(G.dev, res, &sd, SrvCpu(index));
}

static ID3D12Resource* NewResource(D3D12_HEAP_TYPE heap, D3D12_RESOURCE_DIMENSION dim, UINT64 w, UINT h,
								   DXGI_FORMAT fmt, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state,
								   const D3D12_CLEAR_VALUE* clear)
{
	D3D12_HEAP_PROPERTIES hp;
	D3D12_RESOURCE_DESC rd;
	ID3D12Resource* r = NULL;

	memset(&hp, 0, sizeof(hp));
	hp.Type				= heap;
	hp.CreationNodeMask = 1;
	hp.VisibleNodeMask	= 1;
	memset(&rd, 0, sizeof(rd));
	rd.Dimension		= dim;
	rd.Width			= w;
	rd.Height			= h;
	rd.DepthOrArraySize = 1;
	rd.MipLevels		= 1;
	rd.Format			= fmt;
	rd.SampleDesc.Count = 1;
	rd.Layout = dim == D3D12_RESOURCE_DIMENSION_BUFFER ? D3D12_TEXTURE_LAYOUT_ROW_MAJOR : D3D12_TEXTURE_LAYOUT_UNKNOWN;
	rd.Flags  = flags;
	if (FAILED(ID3D12Device_CreateCommittedResource(G.dev, &hp, D3D12_HEAP_FLAG_NONE, &rd, state, clear, &k_iidResource,
													(void**)&r)))
		return NULL;
	return r;
}

static ID3D12Resource* NewTexture(int w, int h, DXGI_FORMAT fmt, D3D12_RESOURCE_FLAGS flags,
								  D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* clear)
{
	return NewResource(D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_DIMENSION_TEXTURE2D, (UINT64)w, (UINT)h, fmt, flags,
					   state, clear);
}

static void Barrier(ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to)
{
	D3D12_RESOURCE_BARRIER b;

	memset(&b, 0, sizeof(b));
	b.Type					 = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
	b.Transition.pResource	 = r;
	b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
	b.Transition.StateBefore = from;
	b.Transition.StateAfter	 = to;
	ID3D12GraphicsCommandList_ResourceBarrier(G.list, 1, &b);
}

static void WaitIdle(void)
{
	G.fenceValue++;
	ID3D12CommandQueue_Signal(G.queue, G.fence, G.fenceValue);
	if (ID3D12Fence_GetCompletedValue(G.fence) < G.fenceValue)
	{
		ID3D12Fence_SetEventOnCompletion(G.fence, G.fenceValue, G.event);
		WaitForSingleObject(G.event, INFINITE);
	}
}

static bool BeginList(void)
{
	ID3D12DescriptorHeap* heaps[1];

	if (G.recording)
		return true;
	if (FAILED(ID3D12CommandAllocator_Reset(G.alloc)) || FAILED(ID3D12GraphicsCommandList_Reset(G.list, G.alloc, NULL)))
		return false;
	heaps[0] = G.srvHeap;
	ID3D12GraphicsCommandList_SetDescriptorHeaps(G.list, 1, heaps);
	ID3D12GraphicsCommandList_SetGraphicsRootSignature(G.list, G.root);
	G.ringAt	= 0;
	G.recording = true;
	return true;
}

/* Executes what was recorded and waits for it. */
static void EndList(void)
{
	ID3D12CommandList* lists[1];

	if (!G.recording)
		return;
	G.recording = false;
	if (FAILED(ID3D12GraphicsCommandList_Close(G.list)))
		return;
	lists[0] = (ID3D12CommandList*)G.list;
	ID3D12CommandQueue_ExecuteCommandLists(G.queue, 1, lists);
	WaitIdle();
}

/* Room in the upload ring. A full ring ends the list, so call this before setting any state. */
static size_t RingAlloc(size_t size, size_t align)
{
	size_t at;

	/* the ring starts over with each list, so there has to be one before anything is handed out */
	if (size > RING_BYTES || !BeginList())
		return (size_t)-1;
	at = (G.ringAt + align - 1) & ~(align - 1);
	if (at + size > RING_BYTES)
	{
		EndList();
		if (!BeginList())
			return (size_t)-1;
		at = 0;
	}
	G.ringAt = at + size;
	return at;
}

/* ---- shaders and pipelines ------------------------------------------------------------------- */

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

	G.vs[SH_RECT]	= CompileShader(rect, 2, "VSRect", "vs_5_0");
	G.ps[SH_RECT]	= CompileShader(rect, 2, "PSRect", "ps_5_0");
	G.vs[SH_TRI]	= CompileShader(tri, 3, "VSTri", "vs_5_0");
	G.ps[SH_TRI]	= CompileShader(tri, 3, "PSTri", "ps_5_0");
	G.vs[SH_SPRITE] = G.vs[SH_RECT];
	G.ps[SH_SPRITE] = CompileShader(sprite, 4, "PSSprite", "ps_5_0");
	if (G.vs[SH_SPRITE])
		IUnknown_AddRef(G.vs[SH_SPRITE]);
	return G.vs[SH_RECT] && G.ps[SH_RECT] && G.vs[SH_TRI] && G.ps[SH_TRI] && G.ps[SH_SPRITE];
}

static bool MakeRoot(void)
{
	D3D12_DESCRIPTOR_RANGE range[2];
	D3D12_ROOT_PARAMETER param[3];
	D3D12_ROOT_SIGNATURE_DESC rd;
	ID3DBlob *blob = NULL, *err = NULL;
	HRESULT hr;

	memset(range, 0, sizeof(range));
	memset(param, 0, sizeof(param));
	/* t0: the game's texture. t1..t3: the copy of the target, the guest's picture, the copy of the alpha plane. */
	range[0].RangeType						   = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
	range[0].NumDescriptors					   = 1;
	range[0].BaseShaderRegister				   = 0;
	range[0].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
	range[1].RangeType						   = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
	range[1].NumDescriptors					   = 3;
	range[1].BaseShaderRegister				   = 1;
	range[1].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

	param[0].ParameterType						 = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
	param[0].Constants.ShaderRegister			 = 0;
	param[0].Constants.Num32BitValues			 = (UINT)(sizeof(Cb) / 4);
	param[0].ShaderVisibility					 = D3D12_SHADER_VISIBILITY_ALL;
	param[1].ParameterType						 = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	param[1].DescriptorTable.NumDescriptorRanges = 1;
	param[1].DescriptorTable.pDescriptorRanges	 = &range[0];
	param[1].ShaderVisibility					 = D3D12_SHADER_VISIBILITY_PIXEL;
	param[2].ParameterType						 = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	param[2].DescriptorTable.NumDescriptorRanges = 1;
	param[2].DescriptorTable.pDescriptorRanges	 = &range[1];
	param[2].ShaderVisibility					 = D3D12_SHADER_VISIBILITY_PIXEL;

	memset(&rd, 0, sizeof(rd));
	rd.NumParameters = 3;
	rd.pParameters	 = param;
	rd.Flags		 = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
	hr				 = G.serialize(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err);
	if (FAILED(hr))
	{
		Log_Error("Gpu", "Direct3D 12 root signature: %s",
				  err ? (const char*)ID3D10Blob_GetBufferPointer(err) : "no message");
		RELEASE(err);
		return false;
	}
	RELEASE(err);
	hr = ID3D12Device_CreateRootSignature(G.dev, 0, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob),
										  &k_iidRoot, (void**)&G.root);
	RELEASE(blob);
	return SUCCEEDED(hr);
}

static ID3D12PipelineState* GetPso(int shader, int mask, int ds)
{
	static const D3D12_COMPARISON_FUNC funcs[3] = {D3D12_COMPARISON_FUNC_LESS, D3D12_COMPARISON_FUNC_LESS_EQUAL,
												   D3D12_COMPARISON_FUNC_ALWAYS};
	D3D12_GRAPHICS_PIPELINE_STATE_DESC pd;
	D3D12_INPUT_ELEMENT_DESC elements[8];
	ID3D12PipelineState** slot = &G.pso[shader][mask][ds];

	if (*slot)
		return *slot;
	memset(&pd, 0, sizeof(pd));
	pd.pRootSignature					 = G.root;
	pd.VS.pShaderBytecode				 = ID3D10Blob_GetBufferPointer(G.vs[shader]);
	pd.VS.BytecodeLength				 = ID3D10Blob_GetBufferSize(G.vs[shader]);
	pd.PS.pShaderBytecode				 = ID3D10Blob_GetBufferPointer(G.ps[shader]);
	pd.PS.BytecodeLength				 = ID3D10Blob_GetBufferSize(G.ps[shader]);
	pd.BlendState.IndependentBlendEnable = TRUE;
	for (int i = 0; i < 8; i++)
	{
		D3D12_RENDER_TARGET_BLEND_DESC* rt = &pd.BlendState.RenderTarget[i];

		rt->BlendEnable			  = FALSE;
		rt->LogicOpEnable		  = FALSE;
		rt->SrcBlend			  = D3D12_BLEND_ONE;
		rt->DestBlend			  = D3D12_BLEND_ZERO;
		rt->BlendOp				  = D3D12_BLEND_OP_ADD;
		rt->SrcBlendAlpha		  = D3D12_BLEND_ONE;
		rt->DestBlendAlpha		  = D3D12_BLEND_ZERO;
		rt->BlendOpAlpha		  = D3D12_BLEND_OP_ADD;
		rt->LogicOp				  = D3D12_LOGIC_OP_NOOP;
		rt->RenderTargetWriteMask = 0;
	}
	if (mask == MASK_ALL)
	{
		pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
		pd.BlendState.RenderTarget[1].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
	}
	else if (mask == MASK_RT0)
		pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
	pd.SampleMask					   = 0xFFFFFFFFu;
	pd.RasterizerState.FillMode		   = D3D12_FILL_MODE_SOLID;
	pd.RasterizerState.CullMode		   = D3D12_CULL_MODE_NONE;
	pd.RasterizerState.DepthClipEnable = TRUE;
	pd.DepthStencilState.DepthEnable   = ds != DS_OFF;
	pd.DepthStencilState.DepthWriteMask =
		(ds != DS_OFF && (ds & 1)) ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
	pd.DepthStencilState.DepthFunc					  = ds == DS_OFF ? D3D12_COMPARISON_FUNC_ALWAYS : funcs[ds >> 1];
	pd.DepthStencilState.StencilReadMask			  = 0xFF;
	pd.DepthStencilState.StencilWriteMask			  = 0xFF;
	pd.DepthStencilState.FrontFace.StencilFailOp	  = D3D12_STENCIL_OP_KEEP;
	pd.DepthStencilState.FrontFace.StencilDepthFailOp = D3D12_STENCIL_OP_KEEP;
	pd.DepthStencilState.FrontFace.StencilPassOp	  = D3D12_STENCIL_OP_KEEP;
	pd.DepthStencilState.FrontFace.StencilFunc		  = D3D12_COMPARISON_FUNC_ALWAYS;
	pd.DepthStencilState.BackFace					  = pd.DepthStencilState.FrontFace;
	if (shader == SH_TRI)
	{
		memset(elements, 0, sizeof(elements));
		for (UINT i = 0; i < 8; i++)
		{
			elements[i].SemanticName		 = "TEXCOORD";
			elements[i].SemanticIndex		 = i;
			elements[i].Format				 = DXGI_FORMAT_R32G32B32A32_FLOAT;
			elements[i].AlignedByteOffset	 = i * 16;
			elements[i].InputSlotClass		 = D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA;
			elements[i].InstanceDataStepRate = 1;
		}
		pd.InputLayout.pInputElementDescs = elements;
		pd.InputLayout.NumElements		  = 8;
	}
	pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
	pd.NumRenderTargets		 = 2;
	pd.RTVFormats[0]		 = DXGI_FORMAT_R16_UINT;
	pd.RTVFormats[1]		 = DXGI_FORMAT_R8_UINT;
	pd.DSVFormat			 = DXGI_FORMAT_D32_FLOAT;
	pd.SampleDesc.Count		 = 1;
	if (FAILED(ID3D12Device_CreateGraphicsPipelineState(G.dev, &pd, &k_iidPipeline, (void**)slot)))
	{
		Log_Error("Gpu", "Direct3D 12: a pipeline state could not be made");
		*slot = NULL;
	}
	return *slot;
}

/* ---- targets ------------------------------------------------------------------------------------ */

static void FreeTargets(void)
{
	EndList();
	for (int i = 0; i < GPUGE_SLOTS; i++)
		RELEASE(G.col[i]);
	RELEASE(G.abuf);
	RELEASE(G.depth);
	RELEASE(G.dstCopy);
	RELEASE(G.aCopy);
	RELEASE(G.readback);
}

/* True when a pipeline was bound; `top` rows are scissored away. */
static bool Prepare(int shader, int mask, int ds, const Cb* cb, int texId)
{
	ID3D12PipelineState* p = GetPso(shader, mask, ds);

	if (!p)
		return false;
	ID3D12GraphicsCommandList_SetPipelineState(G.list, p);
	ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstants(G.list, 0, (UINT)(sizeof(Cb) / 4), cb, 0);
	ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(
		G.list, 1, SrvGpu(texId >= 0 && texId < GPUGE_TEXTURES && G.tex[texId] ? SRV_TEX + texId : SRV_NULL));
	ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(G.list, 2, SrvGpu(SRV_DST));
	return true;
}

static void UseTarget(int slot, int top)
{
	D3D12_CPU_DESCRIPTOR_HANDLE rt[2];
	D3D12_CPU_DESCRIPTOR_HANDLE dsv = HeapCpu(G.dsvHeap);
	D3D12_VIEWPORT vp;
	D3D12_RECT sc;

	rt[0]		= RtvAt(slot);
	rt[1]		= RtvAt(GPUGE_SLOTS);
	vp.TopLeftX = 0.0f;
	vp.TopLeftY = 0.0f;
	vp.Width	= (float)G.dim;
	vp.Height	= (float)G.dim;
	vp.MinDepth = 0.0f;
	vp.MaxDepth = 1.0f;
	sc.left		= 0;
	sc.top		= top < 0 ? 0 : (top > G.dim ? G.dim : top);
	sc.right	= G.dim;
	sc.bottom	= G.dim;
	ID3D12GraphicsCommandList_OMSetRenderTargets(G.list, 2, rt, FALSE, &dsv);
	ID3D12GraphicsCommandList_RSSetViewports(G.list, 1, &vp);
	ID3D12GraphicsCommandList_RSSetScissorRects(G.list, 1, &sc);
	ID3D12GraphicsCommandList_IASetPrimitiveTopology(G.list, D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
}

static void DrawQuad(int shader, int mask, int ds, const Cb* cb, int texId)
{
	if (!Prepare(shader, mask, ds, cb, texId))
		return;
	ID3D12GraphicsCommandList_DrawInstanced(G.list, 4, 1, 0, 0);
}

static void ClearSlotD12(int slot)
{
	Cb cb;

	if (!BeginList())
		return;
	memset(&cb, 0, sizeof(cb));
	UseTarget(slot, 0);
	cb.rect[2] = (float)G.dim;
	cb.rect[3] = (float)G.dim;
	cb.dim[0]  = (float)G.dim;
	cb.dim[1]  = (float)G.dim;
	cb.color   = 0x8000u;
	cb.depth   = 1e30f;
	DrawQuad(SH_RECT, MASK_RT0, DS_OFF, &cb, -1);
}

static void ClearPlanesD12(void)
{
	const float zero[4] = {0.0f, 0.0f, 0.0f, 0.0f};

	if (!BeginList())
		return;
	ID3D12GraphicsCommandList_ClearRenderTargetView(G.list, RtvAt(GPUGE_SLOTS), zero, 0, NULL);
	ID3D12GraphicsCommandList_ClearDepthStencilView(G.list, HeapCpu(G.dsvHeap), D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0,
													NULL);
}

static bool MakeTargets(int scale)
{
	const int dim = 1024 * scale;
	D3D12_CLEAR_VALUE dc;
	size_t pitch;

	FreeTargets();
	G.scale = scale;
	G.dim	= dim;
	memset(&dc, 0, sizeof(dc));
	dc.Format			  = DXGI_FORMAT_D32_FLOAT;
	dc.DepthStencil.Depth = 1.0f;
	G.abuf				  = NewTexture(dim, dim, DXGI_FORMAT_R8_UINT, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
									   D3D12_RESOURCE_STATE_RENDER_TARGET, NULL);
	G.depth				  = NewTexture(dim, dim, DXGI_FORMAT_D32_FLOAT, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL,
									   D3D12_RESOURCE_STATE_DEPTH_WRITE, &dc);
	G.dstCopy			  = NewTexture(dim, dim, DXGI_FORMAT_R16_UINT, D3D12_RESOURCE_FLAG_NONE,
									   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, NULL);
	G.aCopy				  = NewTexture(dim, dim, DXGI_FORMAT_R8_UINT, D3D12_RESOURCE_FLAG_NONE,
									   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, NULL);
	pitch				  = ((size_t)dim * 2 + 255) & ~(size_t)255;
	G.readbackSize		  = pitch * BAND;
	G.readback			  = NewResource(D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_DIMENSION_BUFFER, G.readbackSize, 1,
										DXGI_FORMAT_UNKNOWN, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST, NULL);
	if (!G.abuf || !G.depth || !G.dstCopy || !G.aCopy || !G.readback)
	{
		Log_Error("Gpu", "Direct3D 12: no memory for the targets of x%d", scale);
		return false;
	}
	for (int i = 0; i < GPUGE_SLOTS; i++)
	{
		G.col[i] = NewTexture(dim, dim, DXGI_FORMAT_R16_UINT, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
							  D3D12_RESOURCE_STATE_RENDER_TARGET, NULL);
		if (!G.col[i])
		{
			Log_Error("Gpu", "Direct3D 12: no memory for the targets of x%d", scale);
			return false;
		}
		ID3D12Device_CreateRenderTargetView(G.dev, G.col[i], NULL, RtvAt(i));
	}
	ID3D12Device_CreateRenderTargetView(G.dev, G.abuf, NULL, RtvAt(GPUGE_SLOTS));
	ID3D12Device_CreateDepthStencilView(G.dev, G.depth, NULL, HeapCpu(G.dsvHeap));
	MakeSrv(G.dstCopy, DXGI_FORMAT_R16_UINT, SRV_DST);
	MakeSrv(G.aCopy, DXGI_FORMAT_R8_UINT, SRV_ACP);
	for (int i = 0; i < GPUGE_SLOTS; i++)
		ClearSlotD12(i);
	ClearPlanesD12();
	EndList();
	return true;
}

/* ---- drawing -------------------------------------------------------------------------------------- */

static void CopyRegion(int slot, int x0, int y0, int x1, int y1, bool alphaToo)
{
	D3D12_TEXTURE_COPY_LOCATION dst, src;
	D3D12_BOX box;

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
	memset(&dst, 0, sizeof(dst));
	memset(&src, 0, sizeof(src));
	dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
	src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
	Barrier(G.col[slot], D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
	Barrier(G.dstCopy, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
	dst.pResource = G.dstCopy;
	src.pResource = G.col[slot];
	ID3D12GraphicsCommandList_CopyTextureRegion(G.list, &dst, (UINT)x0, (UINT)y0, 0, &src, &box);
	Barrier(G.col[slot], D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
	Barrier(G.dstCopy, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
	if (alphaToo)
	{
		Barrier(G.abuf, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
		Barrier(G.aCopy, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
		dst.pResource = G.aCopy;
		src.pResource = G.abuf;
		ID3D12GraphicsCommandList_CopyTextureRegion(G.list, &dst, (UINT)x0, (UINT)y0, 0, &src, &box);
		Barrier(G.abuf, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
		Barrier(G.aCopy, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
	}
}

static void DoFill(const GpuFill* f)
{
	Cb cb;

	if (f->x1 <= f->x0 || f->y1 <= f->y0 || !BeginList())
		return;
	memset(&cb, 0, sizeof(cb));
	UseTarget(f->slot, f->top);
	cb.rect[0] = (float)f->x0;
	cb.rect[1] = (float)f->y0;
	cb.rect[2] = (float)f->x1;
	cb.rect[3] = (float)f->y1;
	cb.dim[0]  = (float)G.dim;
	cb.dim[1]  = (float)G.dim;
	cb.color   = f->color & 0xFFFFu;
	cb.depth   = 1e30f;
	DrawQuad(SH_RECT, MASK_ALL, 2 * 2 + 1, &cb, -1);
}

static void DoDepthFill(int x0, int y0, int x1, int y1, float depth)
{
	Cb cb;

	if (x1 <= x0 || y1 <= y0 || !BeginList())
		return;
	memset(&cb, 0, sizeof(cb));
	UseTarget(0, 0);
	cb.rect[0] = (float)x0;
	cb.rect[1] = (float)y0;
	cb.rect[2] = (float)x1;
	cb.rect[3] = (float)y1;
	cb.dim[0]  = (float)G.dim;
	cb.dim[1]  = (float)G.dim;
	cb.depth   = depth;
	DrawQuad(SH_RECT, MASK_NONE, 2 * 2 + 1, &cb, -1);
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
	int ds;

	if (s->x1 <= s->x0 || s->y1 <= s->y0 || !BeginList())
		return;
	if (need)
		CopyRegion(s->slot, s->x0, s->y0, s->x1, s->y1, s->da != 0);
	memset(&cb, 0, sizeof(cb));
	UseTarget(s->slot, s->top);
	ds	  = s->sdepth ? (s->zenable ? 1 : 2) * 2 + 1 : DS_OFF;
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
	DrawQuad(SH_SPRITE, MASK_ALL, ds, &cb, s->tex);
}

/* One draw of up to a few thousand triangles; the blend copy of their boxes (if any) comes first. */
static void DrawChunk(const GpuTriState* st, const Cb* cb, const float* tris, int count, const int* box)
{
	const size_t stride = GPUGE_TRI_FLOATS * sizeof(float);
	size_t off			= RingAlloc((size_t)count * stride, 16);
	D3D12_VERTEX_BUFFER_VIEW vb;
	int ds;

	if (off == (size_t)-1 || !BeginList())
		return;
	memcpy(G.ringPtr + off, tris, (size_t)count * stride);
	if (box)
		CopyRegion(st->slot, box[0], box[1], box[2], box[3], false);
	UseTarget(st->slot, st->top);
	ds = (st->ztest || st->zwrite) ? (st->ztest ? 0 : 2) * 2 + (st->zwrite ? 1 : 0) : DS_OFF;
	if (!Prepare(SH_TRI, MASK_ALL, ds, cb, st->tex))
		return;
	vb.BufferLocation = ID3D12Resource_GetGPUVirtualAddress(G.ring) + off;
	vb.SizeInBytes	  = (UINT)((size_t)count * stride);
	vb.StrideInBytes  = (UINT)stride;
	ID3D12GraphicsCommandList_IASetVertexBuffers(G.list, 0, 1, &vb);
	ID3D12GraphicsCommandList_DrawInstanced(G.list, 4, (UINT)count, 0, 0);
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
		while (start < count)
		{
			int n = count - start < 8192 ? count - start : 8192;

			DrawChunk(st, &cb, tris + (size_t)start * GPUGE_TRI_FLOATS, n, NULL);
			start += n;
		}
		return;
	}
	/* Blending reads what is already there: triangles that cannot touch each other go in one
	 * draw after one copy of their boxes, anything overlapping starts a new draw. */
	while (start < count)
	{
		int end = start, bx0 = 0x7FFFFFFF, by0 = 0x7FFFFFFF, bx1 = -1, by1 = -1;
		double sum = 0;
		int box[4];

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
		box[0] = bx0;
		box[1] = by0;
		box[2] = bx1;
		box[3] = by1;
		DrawChunk(st, &cb, tris + (size_t)start * GPUGE_TRI_FLOATS, end - start, box);
		start = end;
	}
}

/* Rows of `rowBytes` bytes into the ring, each starting on the 256-byte pitch D3D12 wants; returns the ring offset. */
static size_t StageRows(const uint8_t* src, int rows, size_t rowBytes, size_t* pitch)
{
	size_t p   = (rowBytes + 255) & ~(size_t)255;
	size_t off = RingAlloc(p * (size_t)rows, 512);

	*pitch = p;
	if (off == (size_t)-1)
		return off;
	for (int y = 0; y < rows; y++)
		memcpy(G.ringPtr + off + (size_t)y * p, src + (size_t)y * rowBytes, rowBytes);
	return off;
}

static void CopyUp(ID3D12Resource* dst, DXGI_FORMAT fmt, int x0, int y0, int w, int h, size_t off, size_t pitch)
{
	D3D12_TEXTURE_COPY_LOCATION dl, sl;

	memset(&dl, 0, sizeof(dl));
	memset(&sl, 0, sizeof(sl));
	dl.pResource						  = dst;
	dl.Type								  = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
	sl.pResource						  = G.ring;
	sl.Type								  = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
	sl.PlacedFootprint.Offset			  = off;
	sl.PlacedFootprint.Footprint.Format	  = fmt;
	sl.PlacedFootprint.Footprint.Width	  = (UINT)w;
	sl.PlacedFootprint.Footprint.Height	  = (UINT)h;
	sl.PlacedFootprint.Footprint.Depth	  = 1;
	sl.PlacedFootprint.Footprint.RowPitch = (UINT)pitch;
	Barrier(dst, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
	ID3D12GraphicsCommandList_CopyTextureRegion(G.list, &dl, (UINT)x0, (UINT)y0, 0, &sl, NULL);
	Barrier(dst, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
}

static void DoTexture(int id, int w, int h, const uint8_t* rgba)
{
	size_t pitch, off;

	if (id < 0 || id >= GPUGE_TEXTURES)
		return;
	if (!G.tex[id] || G.texW[id] != w || G.texH[id] != h)
	{
		/* the old one may still be named by recorded draws: finish them first */
		EndList();
		RELEASE(G.tex[id]);
		G.tex[id] = NewTexture(w, h, DXGI_FORMAT_R8G8B8A8_UINT, D3D12_RESOURCE_FLAG_NONE,
							   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, NULL);
		if (!G.tex[id])
		{
			MakeSrv(NULL, DXGI_FORMAT_R8G8B8A8_UINT, SRV_TEX + id);
			return;
		}
		G.texW[id] = w;
		G.texH[id] = h;
		MakeSrv(G.tex[id], DXGI_FORMAT_R8G8B8A8_UINT, SRV_TEX + id);
	}
	off = StageRows(rgba, h, (size_t)w * 4, &pitch);
	if (off == (size_t)-1 || !BeginList())
		return;
	CopyUp(G.tex[id], DXGI_FORMAT_R8G8B8A8_UINT, 0, 0, w, h, off, pitch);
}

static void DoBackdrop(int x0, int y0, int w, int h, const uint16_t* px)
{
	size_t pitch, off;

	if (w <= 0 || h <= 0 || x0 < 0 || y0 < 0 || x0 + w > 1024 || y0 + h > 1024)
		return;
	off = StageRows((const uint8_t*)px, h, (size_t)w * 2, &pitch);
	if (off == (size_t)-1 || !BeginList())
		return;
	CopyUp(G.back, DXGI_FORMAT_R16_UINT, x0, y0, w, h, off, pitch);
}

static void DoRead(int slot, uint16_t* dst, int row0, int row1, int col0, int col1)
{
	size_t pitch = ((size_t)G.dim * 2 + 255) & ~(size_t)255;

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
	for (int r = row0; r < row1; r += BAND)
	{
		int n = row1 - r < BAND ? row1 - r : BAND;
		D3D12_TEXTURE_COPY_LOCATION dl, sl;
		D3D12_BOX box;
		D3D12_RANGE range;
		void* data = NULL;

		if (!BeginList())
			return;
		memset(&dl, 0, sizeof(dl));
		memset(&sl, 0, sizeof(sl));
		dl.pResource						  = G.readback;
		dl.Type								  = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
		dl.PlacedFootprint.Footprint.Format	  = DXGI_FORMAT_R16_UINT;
		dl.PlacedFootprint.Footprint.Width	  = (UINT)(col1 - col0);
		dl.PlacedFootprint.Footprint.Height	  = (UINT)n;
		dl.PlacedFootprint.Footprint.Depth	  = 1;
		dl.PlacedFootprint.Footprint.RowPitch = (UINT)pitch;
		sl.pResource						  = G.col[slot];
		sl.Type								  = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
		box.left							  = (UINT)col0;
		box.top								  = (UINT)r;
		box.front							  = 0;
		box.right							  = (UINT)col1;
		box.bottom							  = (UINT)(r + n);
		box.back							  = 1;
		Barrier(G.col[slot], D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
		ID3D12GraphicsCommandList_CopyTextureRegion(G.list, &dl, 0, 0, 0, &sl, &box);
		Barrier(G.col[slot], D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
		EndList();
		range.Begin = 0;
		range.End	= pitch * (size_t)n;
		if (FAILED(ID3D12Resource_Map(G.readback, 0, &range, &data)) || !data)
			return;
		for (int y = 0; y < n; y++)
			memcpy(dst + (size_t)(r + y) * (size_t)G.dim + (size_t)col0, (const uint8_t*)data + (size_t)y * pitch,
				   (size_t)(col1 - col0) * 2);
		range.Begin = 0;
		range.End	= 0;
		ID3D12Resource_Unmap(G.readback, 0, &range);
	}
}

/* ---- device ---------------------------------------------------------------------------------------- */

static void Teardown(void)
{
	if (G.queue && G.fence && G.event)
	{
		EndList();
		WaitIdle();
	}
	FreeTargets();
	for (int i = 0; i < GPUGE_TEXTURES; i++)
		RELEASE(G.tex[i]);
	RELEASE(G.back);
	if (G.ring && G.ringPtr)
		ID3D12Resource_Unmap(G.ring, 0, NULL);
	RELEASE(G.ring);
	for (int s = 0; s < SH_COUNT; s++)
	{
		for (int m = 0; m < MASK_COUNT; m++)
		{
			for (int d = 0; d < DS_COUNT; d++)
				RELEASE(G.pso[s][m][d]);
		}
		RELEASE(G.vs[s]);
		RELEASE(G.ps[s]);
	}
	RELEASE(G.root);
	RELEASE(G.rtvHeap);
	RELEASE(G.dsvHeap);
	RELEASE(G.srvHeap);
	RELEASE(G.list);
	RELEASE(G.alloc);
	RELEASE(G.fence);
	if (G.event)
		CloseHandle(G.event);
	RELEASE(G.queue);
	RELEASE(G.dev);
	memset(&G, 0, sizeof(G));
}

static ID3D12DescriptorHeap* NewHeap(D3D12_DESCRIPTOR_HEAP_TYPE type, UINT count, bool visible)
{
	D3D12_DESCRIPTOR_HEAP_DESC hd;
	ID3D12DescriptorHeap* heap = NULL;

	memset(&hd, 0, sizeof(hd));
	hd.Type			  = type;
	hd.NumDescriptors = count;
	hd.Flags		  = visible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
	if (FAILED(ID3D12Device_CreateDescriptorHeap(G.dev, &hd, &k_iidHeap, (void**)&heap)))
		return NULL;
	return heap;
}

static bool LoadLibs(void)
{
	if (G.createDevice && G.serialize && G.compile)
		return true;
	G.lib	   = LoadLibraryA("d3d12.dll");
	G.compiler = LoadLibraryA("d3dcompiler_47.dll");
	if (!G.lib || !G.compiler)
		return false;
	G.createDevice = (PFN_D3D12CreateDeviceFn)(void*)GetProcAddress(G.lib, "D3D12CreateDevice");
	G.serialize	   = (PFN_D3D12SerializeRootSignatureFn)(void*)GetProcAddress(G.lib, "D3D12SerializeRootSignature");
	G.compile	   = (PFN_D3DCompileFn)(void*)GetProcAddress(G.compiler, "D3DCompile");
	return G.createDevice && G.serialize && G.compile;
}

static bool OpsInit(GpuGeApi api, int device)
{
	DxgiAdapter list[DXGI_MAX_ADAPTERS];
	int n = DxgiList(list, DXGI_MAX_ADAPTERS);
	IDXGIAdapter1* adapter;
	D3D12_COMMAND_QUEUE_DESC qd;
	D3D12_RANGE none = {0, 0};
	HRESULT hr;

	(void)api;
	if (n < 1 || device < 0 || device >= n || !LoadLibs())
		return false;
	adapter = DxgiOpen(list[device].index);
	if (!adapter)
		return false;
	hr = G.createDevice((IUnknown*)adapter, D3D_FEATURE_LEVEL_11_0, &k_iidDevice, (void**)&G.dev);
	IDXGIAdapter1_Release(adapter);
	if (FAILED(hr))
	{
		Log_Error("Gpu", "Direct3D 12 could not start on %s", list[device].name);
		return false;
	}
	snprintf(G.device, sizeof(G.device), "%s", list[device].name);
	memset(&qd, 0, sizeof(qd));
	qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
	if (FAILED(ID3D12Device_CreateCommandQueue(G.dev, &qd, &k_iidQueue, (void**)&G.queue)) ||
		FAILED(ID3D12Device_CreateCommandAllocator(G.dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &k_iidAlloc,
												   (void**)&G.alloc)) ||
		FAILED(ID3D12Device_CreateCommandList(G.dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, G.alloc, NULL, &k_iidList,
											  (void**)&G.list)) ||
		FAILED(ID3D12Device_CreateFence(G.dev, 0, D3D12_FENCE_FLAG_NONE, &k_iidFence, (void**)&G.fence)))
	{
		Log_Error("Gpu", "Direct3D 12: the command objects could not be made");
		return false;
	}
	ID3D12GraphicsCommandList_Close(G.list);
	G.event = CreateEventA(NULL, FALSE, FALSE, NULL);
	if (!G.event)
		return false;
	G.rtvInc  = ID3D12Device_GetDescriptorHandleIncrementSize(G.dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
	G.srvInc  = ID3D12Device_GetDescriptorHandleIncrementSize(G.dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
	G.rtvHeap = NewHeap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, GPUGE_SLOTS + 1, false);
	G.dsvHeap = NewHeap(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1, false);
	G.srvHeap = NewHeap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, SRV_TOTAL, true);
	if (!G.rtvHeap || !G.dsvHeap || !G.srvHeap)
		return false;
	G.ring = NewResource(D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_DIMENSION_BUFFER, RING_BYTES, 1, DXGI_FORMAT_UNKNOWN,
						 D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ, NULL);
	if (!G.ring || FAILED(ID3D12Resource_Map(G.ring, 0, &none, (void**)&G.ringPtr)))
	{
		Log_Error("Gpu", "Direct3D 12: the upload buffer could not be made");
		return false;
	}
	/* what a blend onto a pixel nothing has drawn yet mixes with: the guest's own 1024 x 1024 picture */
	G.back = NewTexture(1024, 1024, DXGI_FORMAT_R16_UINT, D3D12_RESOURCE_FLAG_NONE,
						D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, NULL);
	if (!G.back)
		return false;
	MakeSrv(G.back, DXGI_FORMAT_R16_UINT, SRV_BACK);
	for (int i = SRV_NULL; i < SRV_TOTAL; i++)
		MakeSrv(NULL, DXGI_FORMAT_R8G8B8A8_UINT, i);
	/* the destination and alpha copies get their views when the targets are made; until then they are empty */
	MakeSrv(NULL, DXGI_FORMAT_R16_UINT, SRV_DST);
	MakeSrv(NULL, DXGI_FORMAT_R8_UINT, SRV_ACP);
	if (!MakeShaders() || !MakeRoot())
	{
		Log_Error("Gpu", "Direct3D 12: shaders or the root signature could not be made");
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
	ClearSlotD12(slot);
}

static void OpsClearPlanes(void)
{
	ClearPlanesD12();
}

static void OpsFlush(void)
{
	EndList();
}

static const GpuCmdOps k_ops = {OpsInit, OpsShutdown, OpsScale, OpsClearSlot, OpsClearPlanes, DoTexture, DoBackdrop,
								DoFill,	 DoDepthFill, DoSprite, DoTris,		  DoRead,		  OpsFlush};

/* ---- public ----------------------------------------------------------------------------------------- */

static int s_found = -1;
static char s_names[DXGI_MAX_ADAPTERS][160];

/* Cards that can really run Direct3D 12 (feature level 11_0), looked for once. */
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
		hr = G.createDevice((IUnknown*)adapter, D3D_FEATURE_LEVEL_11_0, &k_iidDevice, NULL);
		IDXGIAdapter1_Release(adapter);
		if (SUCCEEDED(hr))
			snprintf(s_names[count++], sizeof(s_names[0]), "%s", list[i].name);
	}
	return s_found = count;
}

static int D3d12_ListAdapters(GpuGeApi api, char* out, size_t size)
{
	size_t used = 0;
	int n;

	if (out && size)
		out[0] = 0;
	if (api != GPUGE_API_D3D12)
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

static bool D3d12_Open(GpuGeApi api, const char* adapter)
{
	char list[4096];
	DxgiAdapter all[DXGI_MAX_ADAPTERS];
	int count, index, n, device = -1;

	if (api != GPUGE_API_D3D12)
		return false;
	GpuCmd_Close();
	count = D3d12_ListAdapters(api, list, sizeof(list));
	if (count < 1)
		return false;
	index = GpuCmd_FindAdapter(list, count, adapter);
	n	  = DxgiList(all, DXGI_MAX_ADAPTERS);
	for (int i = 0; i < n; i++)
	{
		if (!strcmp(all[i].name, s_names[index >= 0 ? index : 0]))
			device = i;
	}
	if (device < 0 || !GpuCmd_Start(&k_ops, api, device))
		return false;
	Log_Info("Gpu", "Direct3D 12 renderer on %s", G.device);
	return true;
}

static const char* D3d12_DeviceName(void)
{
	return GpuCmd_IsOpen() ? G.device : "";
}

static const GpuGeBackend k_backend = {D3d12_ListAdapters, D3d12_Open,		GpuCmd_Close,	  GpuCmd_IsOpen,
									   D3d12_DeviceName,   GpuCmd_SetScale, GpuCmd_ClearSlot, GpuCmd_ClearPlanes,
									   GpuCmd_Texture,	   GpuCmd_Backdrop, GpuCmd_Fill,	  GpuCmd_DepthFill,
									   GpuCmd_Sprite,	   GpuCmd_Tris,		GpuCmd_Sync,	  GpuCmd_Read,
									   GpuCmd_Flush};

const GpuGeBackend* GpuD3d12_Backend(void)
{
	return &k_backend;
}

#endif
