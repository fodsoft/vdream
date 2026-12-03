// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VFLASH_GPU_DXGI_H
#define VFLASH_GPU_DXGI_H

/* The graphics cards Windows knows about, for the Direct3D 11 and 12 back ends. dxgi.dll is
 * loaded by hand, so nothing is linked. The includer defines COBJMACROS and includes
 * <windows.h> and <dxgi.h> first. Everything is static. */

#define DXGI_MAX_ADAPTERS 16

typedef struct
{
	char name[160];
	UINT index; /* EnumAdapters1 index */
} DxgiAdapter;

typedef HRESULT(WINAPI* PFN_CreateDXGIFactory1)(const GUID* riid, void** factory);

static const GUID k_iidFactory1 = {0x770aae78, 0xf26f, 0x4dba, {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}};

static IDXGIFactory1* DxgiFactory(void)
{
	static HMODULE lib;
	PFN_CreateDXGIFactory1 create;
	IDXGIFactory1* factory = NULL;

	if (!lib)
		lib = LoadLibraryA("dxgi.dll");
	if (!lib)
		return NULL;
	create = (PFN_CreateDXGIFactory1)(void*)GetProcAddress(lib, "CreateDXGIFactory1");
	if (!create || FAILED(create(&k_iidFactory1, (void**)&factory)))
		return NULL;
	return factory;
}

/* Hardware adapters, in the order Windows lists them; software ones (the basic render driver) are left out. */
static int DxgiList(DxgiAdapter* out, int max)
{
	IDXGIFactory1* factory = DxgiFactory();
	int count			   = 0;

	if (!factory)
		return 0;
	for (UINT i = 0; count < max; i++)
	{
		IDXGIAdapter1* adapter = NULL;
		DXGI_ADAPTER_DESC1 desc;

		if (FAILED(IDXGIFactory1_EnumAdapters1(factory, i, &adapter)))
			break;
		if (SUCCEEDED(IDXGIAdapter1_GetDesc1(adapter, &desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
		{
			int dup = 0;

			WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, out[count].name, (int)sizeof(out[count].name), NULL,
								NULL);
			out[count].name[sizeof(out[count].name) - 1] = 0;
			out[count].index							 = i;
			for (int j = 0; j < count; j++)
			{
				if (!strncmp(out[j].name, out[count].name, strlen(out[count].name)))
					dup++;
			}
			if (dup)
			{
				size_t len = strlen(out[count].name);

				snprintf(out[count].name + len, sizeof(out[count].name) - len, " (%d)", dup + 1);
			}
			count++;
		}
		IDXGIAdapter1_Release(adapter);
	}
	IDXGIFactory1_Release(factory);
	return count;
}

/* The adapter at `index` (from DxgiList), to be released by the caller. */
static IDXGIAdapter1* DxgiOpen(UINT index)
{
	IDXGIFactory1* factory = DxgiFactory();
	IDXGIAdapter1* adapter = NULL;

	if (!factory)
		return NULL;
	if (FAILED(IDXGIFactory1_EnumAdapters1(factory, index, &adapter)))
		adapter = NULL;
	IDXGIFactory1_Release(factory);
	return adapter;
}

#endif
