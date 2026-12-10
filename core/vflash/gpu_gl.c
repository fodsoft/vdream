// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "gpu_ge.h"
#include "log.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int GpuGl_ListAdapters(GpuGeApi api, char* out, size_t size);
static bool GpuGl_Open(GpuGeApi api, const char* adapter);
static void GpuGl_Close(void);
static bool GpuGl_IsOpen(void);
static const char* GpuGl_DeviceName(void);
static bool GpuGl_SetScale(int scale);
static void GpuGl_ClearSlot(int slot);
static void GpuGl_ClearPlanes(void);
static void GpuGl_Texture(int id, int w, int h, const uint8_t* rgba);
static void GpuGl_Backdrop(int x0, int y0, int w, int h, const uint16_t* px);
static void GpuGl_Fill(const GpuFill* f);
static void GpuGl_DepthFill(int x0, int y0, int x1, int y1, float depth);
static void GpuGl_Sprite(const GpuSprite* s);
static void GpuGl_Tris(const GpuTriState* st, const float* tris, int count);
static void GpuGl_Sync(void);
static void GpuGl_Flush(void);
static void GpuGl_Read(int slot, uint16_t* dst, int row0, int row1, int col0, int col1);

/* OpenGL / OpenGL ES back end of the graphics engine's finer pass (see
 * gpu_ge.h). Nothing here is linked at build time: the context comes from EGL
 * (Linux, BSD, Android) or WGL (Windows), loaded when the renderer is chosen,
 * and every GL function is looked up by name, so a machine without a driver
 * simply cannot select the renderer.
 *
 * All GL calls happen on one thread that owns the context. The engine thread
 * fills a command buffer; a full buffer, GpuGl_Sync and GpuGl_Read hand it
 * over. */

#if defined(__EMSCRIPTEN__) || defined(__APPLE__)
#	define GPUGL_NONE 1
#elif defined(_WIN32)
#	define GPUGL_WGL 1
#	define WIN32_LEAN_AND_MEAN
#	include <windows.h>
#	define GL_CALL __stdcall
#else
#	define GPUGL_EGL 1
#	include <dlfcn.h>
#	include <pthread.h>
#	define GL_CALL
#endif

#ifndef GPUGL_NONE

/* ---- OpenGL ---------------------------------------------------------------- */

#define GL_TEXTURE_2D 0x0DE1
#define GL_RGBA 0x1908
#define GL_RGBA8 0x8058
#define GL_RGBA8UI 0x8D7C
#define GL_RGBA_INTEGER 0x8D99
#define GL_R16UI 0x8234
#define GL_R8UI 0x8232
#define GL_RED_INTEGER 0x8D94
#define GL_UNSIGNED_SHORT 0x1403
#define GL_UNSIGNED_BYTE 0x1401
#define GL_DEPTH_COMPONENT32F 0x8CAC
#define GL_DEPTH_COMPONENT 0x1902
#define GL_FLOAT 0x1406
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_NEAREST 0x2600
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_FRAMEBUFFER 0x8D40
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_COLOR_ATTACHMENT1 0x8CE1
#define GL_DEPTH_ATTACHMENT 0x8D00
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_COLOR 0x1800
#define GL_DEPTH 0x1801
#define GL_COLOR_BUFFER_BIT 0x4000
#define GL_VERTEX_SHADER 0x8B31
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_INFO_LOG_LENGTH 0x8B84
#define GL_ARRAY_BUFFER 0x8892
#define GL_STREAM_DRAW 0x88E0
#define GL_TRIANGLE_STRIP 0x0005
#define GL_DEPTH_TEST 0x0B71
#define GL_SCISSOR_TEST 0x0C11
#define GL_ALWAYS 0x0207
#define GL_LESS 0x0201
#define GL_LEQUAL 0x0203
#define GL_TEXTURE0 0x84C0
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_PACK_ALIGNMENT 0x0D05
#define GL_PACK_ROW_LENGTH 0x0D02
#define GL_NONE 0
#define GL_RENDERER 0x1F01
#define GL_NO_ERROR 0

#define GL_FUNCS(X) \
	X(const unsigned char*, GetString, (unsigned)) \
	X(unsigned, CreateShader, (unsigned)) \
	X(void, ShaderSource, (unsigned, int, const char* const*, const int*)) \
	X(void, CompileShader, (unsigned)) \
	X(void, GetShaderiv, (unsigned, unsigned, int*)) \
	X(void, GetShaderInfoLog, (unsigned, int, int*, char*)) \
	X(unsigned, CreateProgram, (void)) \
	X(void, AttachShader, (unsigned, unsigned)) \
	X(void, LinkProgram, (unsigned)) \
	X(void, GetProgramiv, (unsigned, unsigned, int*)) \
	X(void, GetProgramInfoLog, (unsigned, int, int*, char*)) \
	X(void, UseProgram, (unsigned)) \
	X(void, DeleteShader, (unsigned)) \
	X(void, DeleteProgram, (unsigned)) \
	X(int, GetUniformLocation, (unsigned, const char*)) \
	X(void, Uniform1i, (int, int)) \
	X(void, Uniform1f, (int, float)) \
	X(void, Uniform2i, (int, int, int)) \
	X(void, Uniform2f, (int, float, float)) \
	X(void, Uniform4f, (int, float, float, float, float)) \
	X(void, Uniform1ui, (int, unsigned)) \
	X(void, GenTextures, (int, unsigned*)) \
	X(void, BindTexture, (unsigned, unsigned)) \
	X(void, TexImage2D, (unsigned, int, int, int, int, int, unsigned, unsigned, const void*)) \
	X(void, TexSubImage2D, (unsigned, int, int, int, int, int, unsigned, unsigned, const void*)) \
	X(void, TexParameteri, (unsigned, unsigned, int)) \
	X(void, DeleteTextures, (int, const unsigned*)) \
	X(void, ActiveTexture, (unsigned)) \
	X(void, PixelStorei, (unsigned, int)) \
	X(void, GenFramebuffers, (int, unsigned*)) \
	X(void, BindFramebuffer, (unsigned, unsigned)) \
	X(void, FramebufferTexture2D, (unsigned, unsigned, unsigned, unsigned, int)) \
	X(void, DrawBuffers, (int, const unsigned*)) \
	X(unsigned, CheckFramebufferStatus, (unsigned)) \
	X(void, DeleteFramebuffers, (int, const unsigned*)) \
	X(void, ClearBufferuiv, (unsigned, int, const unsigned*)) \
	X(void, ClearBufferfv, (unsigned, int, const float*)) \
	X(void, BlitFramebuffer, (int, int, int, int, int, int, int, int, unsigned, unsigned)) \
	X(void, ReadBuffer, (unsigned)) \
	X(void, GenVertexArrays, (int, unsigned*)) \
	X(void, BindVertexArray, (unsigned)) \
	X(void, GenBuffers, (int, unsigned*)) \
	X(void, BindBuffer, (unsigned, unsigned)) \
	X(void, BufferData, (unsigned, ptrdiff_t, const void*, unsigned)) \
	X(void, DeleteBuffers, (int, const unsigned*)) \
	X(void, DeleteVertexArrays, (int, const unsigned*)) \
	X(void, EnableVertexAttribArray, (unsigned)) \
	X(void, VertexAttribPointer, (unsigned, int, unsigned, unsigned char, int, const void*)) \
	X(void, VertexAttribDivisor, (unsigned, unsigned)) \
	X(void, DrawArraysInstanced, (unsigned, int, int, int)) \
	X(void, DrawArrays, (unsigned, int, int)) \
	X(void, Viewport, (int, int, int, int)) \
	X(void, Scissor, (int, int, int, int)) \
	X(void, Enable, (unsigned)) \
	X(void, Disable, (unsigned)) \
	X(void, DepthFunc, (unsigned)) \
	X(void, DepthMask, (unsigned char)) \
	X(void, ColorMask, (unsigned char, unsigned char, unsigned char, unsigned char)) \
	X(void, ReadPixels, (int, int, int, int, unsigned, unsigned, void*)) \
	X(void, Finish, (void)) \
	X(unsigned, GetError, (void))

#define GL_DECL(ret, name, args) ret(GL_CALL* name) args;
static struct
{
	GL_FUNCS(GL_DECL)
} gl;
#undef GL_DECL

/* ---- context ----------------------------------------------------------------- */

typedef void* (*ProcLoader)(const char*);
static ProcLoader s_proc;

static bool LoadGl(void)
{
	bool ok = true;

#define GL_LOAD(ret, name, args) \
	gl.name = (ret(GL_CALL*) args)s_proc("gl" #name); \
	if (!gl.name) \
	{ \
		Log_Warn("Gpu", "OpenGL function gl%s is missing", #name); \
		ok = false; \
	}
	GL_FUNCS(GL_LOAD)
#undef GL_LOAD
	return ok;
}

#ifdef GPUGL_EGL

#define EGL_NONE 0x3038
#define EGL_RENDERABLE_TYPE 0x3040
#define EGL_OPENGL_BIT 0x0008
#define EGL_OPENGL_ES3_BIT 0x0040
#define EGL_SURFACE_TYPE 0x3033
#define EGL_PBUFFER_BIT 0x0001
#define EGL_OPENGL_API 0x30A2
#define EGL_OPENGL_ES_API 0x30A0
#define EGL_CONTEXT_MAJOR_VERSION 0x3098
#define EGL_CONTEXT_MINOR_VERSION 0x30FB
#define EGL_CONTEXT_OPENGL_PROFILE_MASK 0x30FD
#define EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT 0x0001
#define EGL_PLATFORM_DEVICE_EXT 0x313F
#define EGL_WIDTH 0x3057
#define EGL_HEIGHT 0x3056
#define EGL_MAX_DEVICES 16

static struct
{
	void* lib;
	void* (*GetProcAddress)(const char*);
	void* (*GetDisplay)(void*);
	unsigned (*Initialize)(void*, int*, int*);
	unsigned (*Terminate)(void*);
	unsigned (*BindAPI)(unsigned);
	unsigned (*ChooseConfig)(void*, const int*, void**, int, int*);
	void* (*CreateContext)(void*, void*, void*, const int*);
	unsigned (*DestroyContext)(void*, void*);
	unsigned (*MakeCurrent)(void*, void*, void*, void*);
	void* (*CreatePbufferSurface)(void*, void*, const int*);
	unsigned (*DestroySurface)(void*, void*);
	void* (*GetPlatformDisplayEXT)(unsigned, void*, const int*);
	unsigned (*QueryDevicesEXT)(int, void**, int*);
} egl;

static struct
{
	void* dpy;
	void* ctx;
	void* surf;
} s_egl;

static bool EglLoad(void)
{
	if (egl.lib)
		return true;
	egl.lib = dlopen("libEGL.so.1", RTLD_NOW | RTLD_LOCAL);
	if (!egl.lib)
		egl.lib = dlopen("libEGL.so", RTLD_NOW | RTLD_LOCAL);
	if (!egl.lib)
		return false;
#define EGL_SYM(field, name) *(void**)&egl.field = dlsym(egl.lib, name)
	EGL_SYM(GetProcAddress, "eglGetProcAddress");
	EGL_SYM(GetDisplay, "eglGetDisplay");
	EGL_SYM(Initialize, "eglInitialize");
	EGL_SYM(Terminate, "eglTerminate");
	EGL_SYM(BindAPI, "eglBindAPI");
	EGL_SYM(ChooseConfig, "eglChooseConfig");
	EGL_SYM(CreateContext, "eglCreateContext");
	EGL_SYM(DestroyContext, "eglDestroyContext");
	EGL_SYM(MakeCurrent, "eglMakeCurrent");
	EGL_SYM(CreatePbufferSurface, "eglCreatePbufferSurface");
	EGL_SYM(DestroySurface, "eglDestroySurface");
#undef EGL_SYM
	if (!egl.GetProcAddress || !egl.GetDisplay || !egl.Initialize || !egl.BindAPI || !egl.ChooseConfig ||
		!egl.CreateContext || !egl.MakeCurrent)
	{
		dlclose(egl.lib);
		memset(&egl, 0, sizeof(egl));
		return false;
	}
	*(void**)&egl.GetPlatformDisplayEXT = egl.GetProcAddress("eglGetPlatformDisplayEXT");
	*(void**)&egl.QueryDevicesEXT		= egl.GetProcAddress("eglQueryDevicesEXT");
	return true;
}

static void* s_glLib;
static void* s_glLibs[2];

static void* EglProc(const char* name)
{
	void* p = egl.GetProcAddress(name);

	if (!p && s_glLib)
		p = dlsym(s_glLib, name);
	if (!p)
		p = dlsym(egl.lib, name);
	return p;
}

/* Number of devices EGL can open (0 when it cannot list them: the default display is then used). */
static int EglDeviceCount(void** devs)
{
	int n = 0;

	if (!egl.QueryDevicesEXT || !egl.GetPlatformDisplayEXT)
		return 0;
	if (!egl.QueryDevicesEXT(EGL_MAX_DEVICES, devs, &n) || n < 0)
		return 0;
	return n;
}

static void CtxDestroy(void)
{
	if (s_egl.dpy)
	{
		egl.MakeCurrent(s_egl.dpy, NULL, NULL, NULL);
		if (s_egl.surf)
			egl.DestroySurface(s_egl.dpy, s_egl.surf);
		if (s_egl.ctx)
			egl.DestroyContext(s_egl.dpy, s_egl.ctx);
		egl.Terminate(s_egl.dpy);
	}
	memset(&s_egl, 0, sizeof(s_egl));
}

/* Makes a context of `api` current on this thread, on device `index` (-1 = the default display). */
static bool CtxCreate(GpuGeApi api, int index)
{
	void* devs[EGL_MAX_DEVICES];
	int major = 0, minor = 0, count = 0;
	void* cfg = NULL;
	int ncfg  = 0;
	int cfgAttr[] = {EGL_RENDERABLE_TYPE, api == GPUGE_API_OPENGL ? EGL_OPENGL_BIT : EGL_OPENGL_ES3_BIT,
					 EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE};
	int ctxAttr[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 0, EGL_CONTEXT_OPENGL_PROFILE_MASK,
					 EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
	int esAttr[]  = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE};

	if (!EglLoad())
		return false;
	if (index >= 0)
	{
		count = EglDeviceCount(devs);
		if (index < count)
			s_egl.dpy = egl.GetPlatformDisplayEXT(EGL_PLATFORM_DEVICE_EXT, devs[index], NULL);
	}
	if (!s_egl.dpy)
		s_egl.dpy = egl.GetDisplay(NULL);
	if (!s_egl.dpy || !egl.Initialize(s_egl.dpy, &major, &minor))
	{
		memset(&s_egl, 0, sizeof(s_egl));
		return false;
	}
	ctxAttr[3] = 3; /* 3.3 core */
	if (!egl.BindAPI(api == GPUGE_API_OPENGL ? EGL_OPENGL_API : EGL_OPENGL_ES_API))
	{
		CtxDestroy();
		return false;
	}
	if (!egl.ChooseConfig(s_egl.dpy, cfgAttr, &cfg, 1, &ncfg) || ncfg < 1)
	{
		CtxDestroy();
		return false;
	}
	if (api == GPUGE_API_OPENGL)
	{
		ctxAttr[1] = 3;
		ctxAttr[3] = 3;
		s_egl.ctx  = egl.CreateContext(s_egl.dpy, cfg, NULL, ctxAttr);
	}
	else
		s_egl.ctx = egl.CreateContext(s_egl.dpy, cfg, NULL, esAttr);
	if (!s_egl.ctx)
	{
		CtxDestroy();
		return false;
	}
	/* no window: a context without a surface, or a 1 x 1 pbuffer where that is not allowed */
	if (!egl.MakeCurrent(s_egl.dpy, NULL, NULL, s_egl.ctx))
	{
		int pb[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};

		s_egl.surf = egl.CreatePbufferSurface ? egl.CreatePbufferSurface(s_egl.dpy, cfg, pb) : NULL;
		if (!s_egl.surf || !egl.MakeCurrent(s_egl.dpy, s_egl.surf, s_egl.surf, s_egl.ctx))
		{
			CtxDestroy();
			return false;
		}
	}
	if (!s_glLibs[api])
		s_glLibs[api] = dlopen(api == GPUGE_API_OPENGL ? "libGL.so.1" : "libGLESv2.so.2", RTLD_NOW | RTLD_LOCAL);
	s_glLib = s_glLibs[api];
	s_proc = EglProc;
	return true;
}

static int CtxDeviceCount(void)
{
	void* devs[EGL_MAX_DEVICES];
	int n;

	if (!EglLoad())
		return 0;
	n = EglDeviceCount(devs);
	return n > 0 ? n : 1;
}

#endif /* GPUGL_EGL */

#ifdef GPUGL_WGL

/* opengl32 and gdi32 are loaded by hand too, so the build links nothing extra. */
typedef HGLRC(WINAPI* PFN_wglCreateContextAttribsARB)(HDC, HGLRC, const int*);

static struct
{
	HWND wnd;
	HDC dc;
	HGLRC rc;
	HMODULE lib, gdi;
	HGLRC(WINAPI* CreateContext)(HDC);
	BOOL(WINAPI* DeleteContext)(HGLRC);
	BOOL(WINAPI* MakeCurrent)(HDC, HGLRC);
	PROC(WINAPI* GetProc)(LPCSTR);
	int(WINAPI* ChoosePixelFormat)(HDC, const PIXELFORMATDESCRIPTOR*);
	BOOL(WINAPI* SetPixelFormat)(HDC, int, const PIXELFORMATDESCRIPTOR*);
} s_wgl;

static void* WglProc(const char* name)
{
	void* p = s_wgl.GetProc ? (void*)s_wgl.GetProc(name) : NULL;

	if (!p || p == (void*)1 || p == (void*)2 || p == (void*)3 || p == (void*)-1)
		p = s_wgl.lib ? (void*)GetProcAddress(s_wgl.lib, name) : NULL;
	return p;
}

static void CtxDestroy(void)
{
	if (s_wgl.MakeCurrent)
		s_wgl.MakeCurrent(NULL, NULL);
	if (s_wgl.rc && s_wgl.DeleteContext)
		s_wgl.DeleteContext(s_wgl.rc);
	if (s_wgl.dc && s_wgl.wnd)
		ReleaseDC(s_wgl.wnd, s_wgl.dc);
	if (s_wgl.wnd)
		DestroyWindow(s_wgl.wnd);
	s_wgl.rc  = NULL;
	s_wgl.dc  = NULL;
	s_wgl.wnd = NULL;
}

/* The driver picks the card (Windows' own graphics settings decide per program). */
static bool CtxCreate(GpuGeApi api, int index)
{
	WNDCLASSA wc;
	PIXELFORMATDESCRIPTOR pfd;
	HGLRC legacy;
	PFN_wglCreateContextAttribsARB create;
	int pf;
	int attr[] = {0x2091, 3, 0x2092, api == GPUGE_API_OPENGL ? 3 : 0, 0x9126, api == GPUGE_API_OPENGL ? 0x1 : 0x4, 0};

	(void)index;
	if (!s_wgl.lib)
	{
		s_wgl.lib = LoadLibraryA("opengl32.dll");
		s_wgl.gdi = LoadLibraryA("gdi32.dll");
		if (!s_wgl.lib || !s_wgl.gdi)
			return false;
		*(void**)&s_wgl.CreateContext	  = (void*)GetProcAddress(s_wgl.lib, "wglCreateContext");
		*(void**)&s_wgl.DeleteContext	  = (void*)GetProcAddress(s_wgl.lib, "wglDeleteContext");
		*(void**)&s_wgl.MakeCurrent		  = (void*)GetProcAddress(s_wgl.lib, "wglMakeCurrent");
		*(void**)&s_wgl.GetProc			  = (void*)GetProcAddress(s_wgl.lib, "wglGetProcAddress");
		*(void**)&s_wgl.ChoosePixelFormat = (void*)GetProcAddress(s_wgl.gdi, "ChoosePixelFormat");
		*(void**)&s_wgl.SetPixelFormat	  = (void*)GetProcAddress(s_wgl.gdi, "SetPixelFormat");
	}
	if (!s_wgl.CreateContext || !s_wgl.DeleteContext || !s_wgl.MakeCurrent || !s_wgl.GetProc ||
		!s_wgl.ChoosePixelFormat || !s_wgl.SetPixelFormat)
		return false;
	memset(&wc, 0, sizeof(wc));
	wc.lpfnWndProc	 = DefWindowProcA;
	wc.hInstance	 = GetModuleHandleA(NULL);
	wc.lpszClassName = "VDreamGpuContext";
	RegisterClassA(&wc); /* fails harmlessly when it already exists */
	s_wgl.wnd = CreateWindowExA(0, wc.lpszClassName, "", WS_OVERLAPPED, 0, 0, 1, 1, NULL, NULL, wc.hInstance, NULL);
	if (!s_wgl.wnd)
		return false;
	s_wgl.dc = GetDC(s_wgl.wnd);
	memset(&pfd, 0, sizeof(pfd));
	pfd.nSize		= sizeof(pfd);
	pfd.nVersion	= 1;
	pfd.dwFlags		= PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
	pfd.iPixelType	= PFD_TYPE_RGBA;
	pfd.cColorBits	= 32;
	pfd.cDepthBits	= 24;
	pfd.iLayerType	= PFD_MAIN_PLANE;
	pf				= s_wgl.ChoosePixelFormat(s_wgl.dc, &pfd);
	if (!pf || !s_wgl.SetPixelFormat(s_wgl.dc, pf, &pfd))
	{
		CtxDestroy();
		return false;
	}
	legacy = s_wgl.CreateContext(s_wgl.dc);
	if (!legacy || !s_wgl.MakeCurrent(s_wgl.dc, legacy))
	{
		if (legacy)
			s_wgl.DeleteContext(legacy);
		CtxDestroy();
		return false;
	}
	create = (PFN_wglCreateContextAttribsARB)(void*)s_wgl.GetProc("wglCreateContextAttribsARB");
	if (create)
		s_wgl.rc = create(s_wgl.dc, NULL, attr);
	s_wgl.MakeCurrent(NULL, NULL);
	s_wgl.DeleteContext(legacy);
	if (!s_wgl.rc || !s_wgl.MakeCurrent(s_wgl.dc, s_wgl.rc))
	{
		CtxDestroy();
		return false;
	}
	s_proc = WglProc;
	return true;
}

static int CtxDeviceCount(void)
{
	return 1;
}

#endif /* GPUGL_WGL */

/* ---- threads ------------------------------------------------------------------ */

#ifdef _WIN32
typedef CRITICAL_SECTION Mutex;
typedef CONDITION_VARIABLE Cond;
typedef HANDLE ThreadHandle;
#	define MUTEX_INIT(m) InitializeCriticalSection(m)
#	define MUTEX_LOCK(m) EnterCriticalSection(m)
#	define MUTEX_UNLOCK(m) LeaveCriticalSection(m)
#	define COND_INIT(c) InitializeConditionVariable(c)
#	define COND_WAIT(c, m) SleepConditionVariableCS(c, m, INFINITE)
#	define COND_BROADCAST(c) WakeAllConditionVariable(c)
#	define THREAD_RET DWORD WINAPI
#	define THREAD_RETURN 0
typedef DWORD(WINAPI* ThreadFn)(void*);
static bool ThreadStart(ThreadHandle* t, ThreadFn fn, void* arg)
{
	*t = CreateThread(NULL, 0, fn, arg, 0, NULL);
	return *t != NULL;
}
static void ThreadJoin(ThreadHandle t)
{
	WaitForSingleObject(t, INFINITE);
	CloseHandle(t);
}
#else
typedef pthread_mutex_t Mutex;
typedef pthread_cond_t Cond;
typedef pthread_t ThreadHandle;
#	define MUTEX_INIT(m) pthread_mutex_init(m, NULL)
#	define MUTEX_LOCK(m) pthread_mutex_lock(m)
#	define MUTEX_UNLOCK(m) pthread_mutex_unlock(m)
#	define COND_INIT(c) pthread_cond_init(c, NULL)
#	define COND_WAIT(c, m) pthread_cond_wait(c, m)
#	define COND_BROADCAST(c) pthread_cond_broadcast(c)
#	define THREAD_RET void*
#	define THREAD_RETURN NULL
typedef void* (*ThreadFn)(void*);
static bool ThreadStart(ThreadHandle* t, ThreadFn fn, void* arg)
{
	return pthread_create(t, NULL, fn, arg) == 0;
}
static void ThreadJoin(ThreadHandle t)
{
	pthread_join(t, NULL);
}
#endif

/* ---- the GL side ---------------------------------------------------------------- */

typedef struct
{
	unsigned id;
} Prog;

typedef struct
{
	GpuGeApi api;
	int dim, scale;
	unsigned col[GPUGE_SLOTS], fbo[GPUGE_SLOTS];
	unsigned abuf, depth, dstCopy, aCopy, copyFbo, back, packTex, packFbo, vao, vbo;
	unsigned tex[GPUGE_TEXTURES];
	int texW[GPUGE_TEXTURES], texH[GPUGE_TEXTURES];
	Prog tri, rect, sprite, pack;
	char device[160];
	size_t vboSize;
	bool ready;
} Gl;

static Gl G;

static const char* Header(void)
{
	return G.api == GPUGE_API_GLES ? "#version 300 es\nprecision highp float;\nprecision highp int;\n"
									 "precision highp usampler2D;\nprecision highp sampler2D;\n"
								   : "#version 330 core\n";
}

static unsigned Compile(unsigned type, const char* body, const char* extra)
{
	unsigned sh		  = gl.CreateShader(type);
	const char* src[] = {Header(), extra, body};
	int ok			  = 0;

	gl.ShaderSource(sh, 3, src, NULL);
	gl.CompileShader(sh);
	gl.GetShaderiv(sh, GL_COMPILE_STATUS, &ok);
	if (!ok)
	{
		char log[2048];

		log[0] = 0;
		gl.GetShaderInfoLog(sh, sizeof(log), NULL, log);
		Log_Error("Gpu", "Shader error: %s", log);
		gl.DeleteShader(sh);
		return 0;
	}
	return sh;
}

static bool Link(Prog* p, const char* vs, const char* fs, const char* fcommon)
{
	unsigned v = Compile(GL_VERTEX_SHADER, vs, ""), f = Compile(GL_FRAGMENT_SHADER, fs, fcommon);
	int ok = 0;

	if (!v || !f)
		return false;
	p->id = gl.CreateProgram();
	gl.AttachShader(p->id, v);
	gl.AttachShader(p->id, f);
	gl.LinkProgram(p->id);
	gl.DeleteShader(v);
	gl.DeleteShader(f);
	gl.GetProgramiv(p->id, GL_LINK_STATUS, &ok);
	if (!ok)
	{
		char log[2048];

		log[0] = 0;
		gl.GetProgramInfoLog(p->id, sizeof(log), NULL, log);
		Log_Error("Gpu", "Shader link error: %s", log);
		return false;
	}
	return true;
}

/* Depth is kept as log2(1 + z) / 128, which keeps the relative precision of a float
 * over the whole range the engine uses; z >= 1e29 is "far" (1.0). */
static const char* k_common =
	"uniform highp usampler2D uTex;\n"
	"uniform highp usampler2D uDst;\n"
	"uniform highp usampler2D uBack;\n"
	"uniform highp usampler2D uAcp;\n"
	"uniform int uWm;\n"
	"uniform int uHm;\n"
	"uniform int uScale;\n"
	"uniform int uBlendOn;\n"
	"uniform uint uBlendK;\n"
	"uniform int uNeedDst;\n"
	"float zmap(float z)\n"
	"{\n"
	"	return z >= 1e29 ? 1.0 : log2(1.0 + max(z, 0.0)) * (1.0 / 128.0);\n"
	"}\n"
	"uint chan(uint c, int k)\n"
	"{\n"
	"	return (c >> uint(5 * k)) & 31u;\n"
	"}\n"
	"uint fetch(int u, int v)\n"
	"{\n"
	"	uvec4 t = texelFetch(uTex, ivec2(u & uWm, v & uHm), 0);\n"
	"	return t.r | (t.g << 5) | (t.b << 10) | (t.a << 16);\n"
	"}\n"
	"uint mix4(uint c0, uint c1, uint c2, uint c3, float du, float dv)\n"
	"{\n"
	"	if (c0 == 0u || c1 == 0u || c2 == 0u || c3 == 0u)\n"
	"	{\n"
	"		int i = (du >= 0.5 ? 1 : 0) + 2 * (dv >= 0.5 ? 1 : 0);\n"
	"		return i == 0 ? c0 : (i == 1 ? c1 : (i == 2 ? c2 : c3));\n"
	"	}\n"
	"	float w0 = (1.0 - du) * (1.0 - dv), w1 = du * (1.0 - dv), w2 = (1.0 - du) * dv, w3 = du * dv;\n"
	"	uint o = 0u;\n"
	"	for (int k = 0; k < 3; k++)\n"
	"	{\n"
	"		float acc = w0 * float(chan(c0, k));\n"
	"		acc += w1 * float(chan(c1, k));\n"
	"		acc += w2 * float(chan(c2, k));\n"
	"		acc += w3 * float(chan(c3, k));\n"
	"		o |= uint(acc + 0.5) << uint(5 * k);\n"
	"	}\n"
	"	float al = w0 * float((c0 >> 16) & 31u);\n"
	"	al += w1 * float((c1 >> 16) & 31u);\n"
	"	al += w2 * float((c2 >> 16) & 31u);\n"
	"	al += w3 * float((c3 >> 16) & 31u);\n"
	"	return o | (uint(al + 0.5) << 16);\n"
	"}\n"
	"uint blendpx(uint dst, uint c)\n"
	"{\n"
	"	int al = int((c >> 16) & 31u);\n"
	"	if (al == 0 || al > 16)\n"
	"		al = 16;\n"
	"	bool on = uBlendOn != 0;\n"
	"	if (al == 16 && (!on || uBlendK == 0xFFFFFFu))\n"
	"		return c & 0xFFFFu;\n"
	"	uint r = 0u;\n"
	"	for (int k = 0; k < 3; k++)\n"
	"	{\n"
	"		int f = al * 255 * 16;\n"
	"		if (on)\n"
	"			f = al * int((uBlendK >> uint(8 * k)) & 255u) * 16;\n"
	"		int a = int((dst >> uint(5 * k)) & 31u), b = int((c >> uint(5 * k)) & 31u);\n"
	"		r |= uint((b * f + a * (16 * 255 * 16 - f)) / (16 * 255 * 16)) << uint(5 * k);\n"
	"	}\n"
	"	return r;\n"
	"}\n"
	"uint dstpx(ivec2 p)\n"
	"{\n"
	"	uint d = texelFetch(uDst, p, 0).r;\n"
	"	if ((d & 0x8000u) != 0u)\n"
	"		d = texelFetch(uBack, p / uScale, 0).r;\n"
	"	return d;\n"
	"}\n"
	"layout(location = 0) out uint oC;\n"
	"layout(location = 1) out uint oA;\n";

static const char* k_vs_rect =
	"uniform vec4 uRect;\n"
	"uniform vec2 uDim;\n"
	"void main()\n"
	"{\n"
	"	vec2 c = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));\n"
	"	vec2 px = mix(uRect.xy, uRect.zw, c);\n"
	"	gl_Position = vec4(px / uDim * 2.0 - 1.0, 0.0, 1.0);\n"
	"}\n";

static const char* k_fs_rect =
	"uniform uint uColor;\n"
	"uniform float uDepth;\n"
	"void main()\n"
	"{\n"
	"	oC = uColor;\n"
	"	oA = 0u;\n"
	"	gl_FragDepth = zmap(uDepth);\n"
	"}\n";

/* One triangle per instance: eight vec4.
 *  0: ax ay bx by   1: cx cy 1/za 1/zb   2: 1/zc ua ub uc   3: va vb vc 1/area
 *  4: la.xyz lb.x   5: lb.yz lc.xy       6: lc.z colour -  -   7: box x0 y0 x1 y1 (pixels, exclusive end)
 * u and v are in texels, divided by z; l is the light divided by z. */
static const char* k_vs_tri =
	"layout(location = 0) in vec4 a0;\n"
	"layout(location = 1) in vec4 a1;\n"
	"layout(location = 2) in vec4 a2;\n"
	"layout(location = 3) in vec4 a3;\n"
	"layout(location = 4) in vec4 a4;\n"
	"layout(location = 5) in vec4 a5;\n"
	"layout(location = 6) in vec4 a6;\n"
	"layout(location = 7) in vec4 a7;\n"
	"uniform vec2 uDim;\n"
	"flat out vec4 v0;\n"
	"flat out vec4 v1;\n"
	"flat out vec4 v2;\n"
	"flat out vec4 v3;\n"
	"flat out vec4 v4;\n"
	"flat out vec4 v5;\n"
	"flat out vec4 v6;\n"
	"void main()\n"
	"{\n"
	"	vec2 c = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));\n"
	"	vec2 px = mix(a7.xy, a7.zw, c);\n"
	"	gl_Position = vec4(px / uDim * 2.0 - 1.0, 0.0, 1.0);\n"
	"	v0 = a0; v1 = a1; v2 = a2; v3 = a3; v4 = a4; v5 = a5; v6 = a6;\n"
	"}\n";

static const char* k_fs_tri =
	"flat in vec4 v0;\n"
	"flat in vec4 v1;\n"
	"flat in vec4 v2;\n"
	"flat in vec4 v3;\n"
	"flat in vec4 v4;\n"
	"flat in vec4 v5;\n"
	"flat in vec4 v6;\n"
	"uniform int uFilter;\n"
	"uniform int uTextured;\n"
	"uniform int uLitFog;\n"
	"uniform int uFog;\n"
	"uniform float uFs;\n"
	"uniform float uFe;\n"
	"uniform uint uFogCol;\n"
	"uniform int uA4444;\n"
	"float edge(vec2 a, vec2 b, vec2 c)\n"
	"{\n"
	"	return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);\n"
	"}\n"
	"uint shade(uint col, vec3 l, float z)\n"
	"{\n"
	"	float f = 0.0;\n"
	"	if (uFog != 0)\n"
	"		f = clamp((z - uFs) / (uFe - uFs), 0.0, 1.0);\n"
	"	if (l.x >= 1.0 && l.y >= 1.0 && l.z >= 1.0 && f == 0.0)\n"
	"		return col;\n"
	"	uint o = col & ~0x7FFFu;\n"
	"	for (int k = 0; k < 3; k++)\n"
	"	{\n"
	"		float c = float(chan(col, k)) * l[k];\n"
	"		float fc = uFogCol > 0xFFFFu ? float((uFogCol >> uint(8 * k)) & 255u) / 255.0 * 31.0\n"
	"								   : float(chan(uFogCol, k));\n"
	"		c = c * (1.0 - f) + fc * f;\n"
	"		o |= uint(c + 0.5) << uint(5 * k);\n"
	"	}\n"
	"	return o;\n"
	"}\n"
	"void main()\n"
	"{\n"
	"	vec2 p = gl_FragCoord.xy;\n"
	"	vec2 A = v0.xy, B = v0.zw, C = v1.xy;\n"
	"	float rarea = v3.w;\n"
	"	float w0 = edge(B, C, p) * rarea;\n"
	"	float w1 = edge(C, A, p) * rarea;\n"
	"	float w2 = 1.0 - w0 - w1;\n"
	"	if (w0 < 0.0 || w1 < 0.0 || w2 < 0.0)\n"
	"		discard;\n"
	"	float z = 1.0 / (w0 * v1.z + w1 * v1.w + w2 * v2.x);\n"
	"	uint col;\n"
	"	if (uTextured != 0)\n"
	"	{\n"
	"		float fu = (w0 * v2.y + w1 * v2.z + w2 * v2.w) * z;\n"
	"		float fv = (w0 * v3.x + w1 * v3.y + w2 * v3.z) * z;\n"
	"		if (uFilter == 0)\n"
	"			col = fetch(int(floor(fu)), int(floor(fv)));\n"
	"		else\n"
	"		{\n"
	"			fu -= 0.5;\n"
	"			fv -= 0.5;\n"
	"			int iu = int(floor(fu)), iv = int(floor(fv));\n"
	"			float du = fu - float(iu), dv = fv - float(iv);\n"
	"			col = mix4(fetch(iu, iv), fetch(iu + 1, iv), fetch(iu, iv + 1), fetch(iu + 1, iv + 1), du, dv);\n"
	"		}\n"
	"		if (col == 0u)\n"
	"			discard;\n"
	"	}\n"
	"	else\n"
	"		col = uint(v6.y) | 0x100000u;\n"
	"	if (uLitFog != 0)\n"
	"	{\n"
	"		vec3 l = vec3(w0 * v4.x + w1 * v4.w + w2 * v5.z, w0 * v4.y + w1 * v5.x + w2 * v5.w,\n"
	"					  w0 * v4.z + w1 * v5.y + w2 * v6.x) * z;\n"
	"		col = shade(col, l, z);\n"
	"	}\n"
	"	ivec2 q = ivec2(gl_FragCoord.xy);\n"
	"	uint outc = col & 0xFFFFu;\n"
	"	if (uNeedDst != 0)\n"
	"		outc = blendpx(dstpx(q), col);\n"
	"	oC = outc;\n"
	"	oA = (uTextured != 0 && uA4444 != 0) ? ((col >> 16) & 31u) : 0u;\n"
	"	gl_FragDepth = zmap(z);\n"
	"}\n";

static const char* k_fs_sprite =
	"uniform ivec2 uOrg;\n"
	"uniform int uK;\n"
	"uniform ivec2 uUV;\n"
	"uniform ivec2 uSize;\n"
	"uniform int uTextured;\n"
	"uniform int uSmooth;\n"
	"uniform int uTint;\n"
	"uniform uint uCw;\n"
	"uniform int uT4444;\n"
	"uniform int uDa;\n"
	"uniform uint uFlat;\n"
	"uniform float uSz;\n"
	"uint texel(int x, int y)\n"
	"{\n"
	"	return fetch(uUV.x + x, uUV.y + y);\n"
	"}\n"
	"void main()\n"
	"{\n"
	"	ivec2 q = ivec2(gl_FragCoord.xy);\n"
	"	ivec2 h = q - uOrg;\n"
	"	ivec2 t = h / uK;\n"
	"	uint c;\n"
	"	gl_FragDepth = zmap(uSz);\n"
	"	if (uTextured == 0)\n"
	"		c = uFlat;\n"
	"	else\n"
	"	{\n"
	"		c = texel(t.x, t.y);\n"
	"		if (uSmooth != 0 && c != 0u)\n"
	"		{\n"
	"			float fx = (float(h.x % uK) + 0.5) / float(uK) - 0.5;\n"
	"			float fy = (float(h.y % uK) + 0.5) / float(uK) - 0.5;\n"
	"			int ox = fx < 0.0 ? 0 : 1, oy = fy < 0.0 ? 0 : 1;\n"
	"			int x0 = clamp(t.x + ox - 1, 0, uSize.x - 1), x1 = clamp(t.x + ox, 0, uSize.x - 1);\n"
	"			int y0 = clamp(t.y + oy - 1, 0, uSize.y - 1), y1 = clamp(t.y + oy, 0, uSize.y - 1);\n"
	"			c = mix4(texel(x0, y0), texel(x1, y0), texel(x0, y1), texel(x1, y1), fx < 0.0 ? fx + 1.0 : fx,\n"
	"					 fy < 0.0 ? fy + 1.0 : fy);\n"
	"		}\n"
	"	}\n"
	"	if (c == 0u)\n"
	"		discard;\n"
	"	uint dstraw = 0u;\n"
	"	uint a = 0u;\n"
	"	if (uDa != 0)\n"
	"	{\n"
	"		dstraw = texelFetch(uDst, q, 0).r;\n"
	"		a = texelFetch(uAcp, q, 0).r;\n"
	"		if (a == 0u)\n"
	"		{\n"
	"			oC = dstraw;\n"
	"			oA = 0u;\n"
	"			return;\n"
	"		}\n"
	"		c = (c & 0x7FFFu) | (a << 16);\n"
	"	}\n"
	"	if (uTint != 0)\n"
	"	{\n"
	"		uint o = c & ~0x7FFFu;\n"
	"		for (int k = 0; k < 3; k++)\n"
	"			o |= (chan(c, k) * ((uCw >> uint(8 * k)) & 255u) / 255u) << uint(5 * k);\n"
	"		c = o;\n"
	"	}\n"
	"	oC = uNeedDst != 0 ? blendpx(dstpx(q), c) : (c & 0xFFFFu);\n"
	"	oA = uDa != 0 ? a : (uT4444 != 0 ? ((c >> 16) & 31u) : 0u);\n"
	"}\n";

static const char* k_fs_pack =
	"uniform highp usampler2D uSrc;\n"
	"out vec4 oP;\n"
	"void main()\n"
	"{\n"
	"	ivec2 q = ivec2(gl_FragCoord.xy);\n"
	"	uint lo = texelFetch(uSrc, ivec2(q.x * 2, q.y), 0).r;\n"
	"	uint hi = texelFetch(uSrc, ivec2(q.x * 2 + 1, q.y), 0).r;\n"
	"	oP = vec4(float(lo & 255u), float(lo >> 8), float(hi & 255u), float(hi >> 8)) / 255.0;\n"
	"}\n";

static unsigned NewTexture(unsigned fmt, int w, int h, unsigned format, unsigned type)
{
	unsigned t = 0;

	gl.GenTextures(1, &t);
	gl.BindTexture(GL_TEXTURE_2D, t);
	gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	gl.TexImage2D(GL_TEXTURE_2D, 0, (int)fmt, w, h, 0, format, type, NULL);
	return t;
}

static void FreeTargets(void)
{
	for (int i = 0; i < GPUGE_SLOTS; i++)
	{
		if (G.fbo[i])
			gl.DeleteFramebuffers(1, &G.fbo[i]);
		if (G.col[i])
			gl.DeleteTextures(1, &G.col[i]);
		G.fbo[i] = G.col[i] = 0;
	}
	unsigned* ts[] = {&G.abuf, &G.depth, &G.dstCopy, &G.aCopy, &G.packTex};

	for (size_t i = 0; i < sizeof(ts) / sizeof(ts[0]); i++)
	{
		if (*ts[i])
			gl.DeleteTextures(1, ts[i]);
		*ts[i] = 0;
	}
	if (G.copyFbo)
		gl.DeleteFramebuffers(1, &G.copyFbo);
	if (G.packFbo)
		gl.DeleteFramebuffers(1, &G.packFbo);
	G.copyFbo = G.packFbo = 0;
}

static void ClearSlotGl(int slot)
{
	const unsigned undrawn[4] = {0x8000u, 0, 0, 0};

	gl.BindFramebuffer(GL_FRAMEBUFFER, G.fbo[slot]);
	gl.Disable(GL_SCISSOR_TEST);
	gl.ColorMask(1, 1, 1, 1);
	gl.ClearBufferuiv(GL_COLOR, 0, undrawn);
}

static void ClearPlanesGl(void)
{
	const unsigned zero[4] = {0, 0, 0, 0};
	const float far_	   = 1.0f;

	gl.BindFramebuffer(GL_FRAMEBUFFER, G.fbo[0]);
	gl.Disable(GL_SCISSOR_TEST);
	gl.ColorMask(1, 1, 1, 1);
	gl.ClearBufferuiv(GL_COLOR, 1, zero);
	gl.DepthMask(1);
	gl.ClearBufferfv(GL_DEPTH, 0, &far_);
}

static bool MakeTargets(int scale)
{
	const unsigned bufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
	const unsigned bufA[2] = {GL_NONE, GL_COLOR_ATTACHMENT1};
	const unsigned bufC[2] = {GL_COLOR_ATTACHMENT0, GL_NONE};
	int dim				   = 1024 * scale;

	FreeTargets();
	G.scale = scale;
	G.dim	= dim;
	G.abuf	= NewTexture(GL_R8UI, dim, dim, GL_RED_INTEGER, GL_UNSIGNED_BYTE);
	G.depth = NewTexture(GL_DEPTH_COMPONENT32F, dim, dim, GL_DEPTH_COMPONENT, GL_FLOAT);
	for (int i = 0; i < GPUGE_SLOTS; i++)
	{
		G.col[i] = NewTexture(GL_R16UI, dim, dim, GL_RED_INTEGER, GL_UNSIGNED_SHORT);
		gl.GenFramebuffers(1, &G.fbo[i]);
		gl.BindFramebuffer(GL_FRAMEBUFFER, G.fbo[i]);
		gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, G.col[i], 0);
		gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, G.abuf, 0);
		gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, G.depth, 0);
		gl.DrawBuffers(2, bufs);
		if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
		{
			Log_Error("Gpu", "Render target for x%d is not complete", scale);
			return false;
		}
	}
	G.dstCopy = NewTexture(GL_R16UI, dim, dim, GL_RED_INTEGER, GL_UNSIGNED_SHORT);
	G.aCopy	  = NewTexture(GL_R8UI, dim, dim, GL_RED_INTEGER, GL_UNSIGNED_BYTE);
	gl.GenFramebuffers(1, &G.copyFbo);
	gl.BindFramebuffer(GL_FRAMEBUFFER, G.copyFbo);
	gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, G.dstCopy, 0);
	gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, G.aCopy, 0);
	gl.DrawBuffers(2, bufC);
	(void)bufA;
	if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
	{
		Log_Error("Gpu", "Copy target for x%d is not complete", scale);
		return false;
	}
	G.packTex = NewTexture(GL_RGBA8, dim / 2, dim, GL_RGBA, GL_UNSIGNED_BYTE);
	gl.GenFramebuffers(1, &G.packFbo);
	gl.BindFramebuffer(GL_FRAMEBUFFER, G.packFbo);
	gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, G.packTex, 0);
	if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
	{
		Log_Error("Gpu", "Read-back target for x%d is not complete", scale);
		return false;
	}
	for (int i = 0; i < GPUGE_SLOTS; i++)
		ClearSlotGl(i);
	ClearPlanesGl();
	return true;
}

static bool InitGl(void)
{
	const unsigned char* r;
	unsigned zero[4] = {0, 0, 0, 0};

	if (!LoadGl())
		return false;
	r = gl.GetString(GL_RENDERER);
	snprintf(G.device, sizeof(G.device), "%s", r ? (const char*)r : "OpenGL");
	if (!Link(&G.rect, k_vs_rect, k_fs_rect, k_common) || !Link(&G.tri, k_vs_tri, k_fs_tri, k_common) ||
		!Link(&G.sprite, k_vs_rect, k_fs_sprite, k_common) || !Link(&G.pack, k_vs_rect, k_fs_pack, ""))
		return false;
	gl.GenVertexArrays(1, &G.vao);
	gl.BindVertexArray(G.vao);
	gl.GenBuffers(1, &G.vbo);
	gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
	gl.PixelStorei(GL_PACK_ALIGNMENT, 1);
	G.back = NewTexture(GL_R16UI, 1024, 1024, GL_RED_INTEGER, GL_UNSIGNED_SHORT);
	for (int i = 0; i < GPUGE_TEXTURES; i++)
		G.tex[i] = 0;
	(void)zero;
	return true;
}

static void SetSamplers(unsigned prog)
{
	gl.UseProgram(prog);
	gl.Uniform1i(gl.GetUniformLocation(prog, "uTex"), 0);
	gl.Uniform1i(gl.GetUniformLocation(prog, "uDst"), 1);
	gl.Uniform1i(gl.GetUniformLocation(prog, "uBack"), 2);
	gl.Uniform1i(gl.GetUniformLocation(prog, "uAcp"), 3);
}

#define UNI(prog, name) gl.GetUniformLocation((prog), name)

static void BindPlanes(int slot, bool needDst, bool needAcp)
{
	(void)slot;
	(void)needAcp;
	if (needDst)
	{
		gl.ActiveTexture(GL_TEXTURE0 + 1);
		gl.BindTexture(GL_TEXTURE_2D, G.dstCopy);
		gl.ActiveTexture(GL_TEXTURE0 + 2);
		gl.BindTexture(GL_TEXTURE_2D, G.back);
		gl.ActiveTexture(GL_TEXTURE0 + 3);
		gl.BindTexture(GL_TEXTURE_2D, G.aCopy);
	}
}

/* Copies the part of a target a blending draw is about to read. */
static void CopyRegion(int slot, int x0, int y0, int x1, int y1, bool alphaToo)
{
	const unsigned c0[2] = {GL_COLOR_ATTACHMENT0, GL_NONE};
	const unsigned c1[2] = {GL_NONE, GL_COLOR_ATTACHMENT1};

	gl.Disable(GL_SCISSOR_TEST);
	gl.BindFramebuffer(GL_READ_FRAMEBUFFER, G.fbo[slot]);
	gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, G.copyFbo);
	gl.ReadBuffer(GL_COLOR_ATTACHMENT0);
	gl.DrawBuffers(2, c0);
	gl.BlitFramebuffer(x0, y0, x1, y1, x0, y0, x1, y1, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	if (alphaToo)
	{
		gl.ReadBuffer(GL_COLOR_ATTACHMENT1);
		gl.DrawBuffers(2, c1);
		gl.BlitFramebuffer(x0, y0, x1, y1, x0, y0, x1, y1, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	}
	gl.ReadBuffer(GL_COLOR_ATTACHMENT0);
}

static void SetDepth(bool test, unsigned func, bool write)
{
	if (!test)
	{
		gl.Disable(GL_DEPTH_TEST);
		return;
	}
	gl.Enable(GL_DEPTH_TEST);
	gl.DepthFunc(func);
	gl.DepthMask(write ? 1 : 0);
}

static void Scissor(int top, int dim)
{
	gl.Enable(GL_SCISSOR_TEST);
	gl.Scissor(0, top, dim, dim - top > 0 ? dim - top : 0);
}

static void UseTarget(int slot)
{
	const unsigned bufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};

	gl.BindFramebuffer(GL_FRAMEBUFFER, G.fbo[slot]);
	gl.DrawBuffers(2, bufs);
	gl.Viewport(0, 0, G.dim, G.dim);
	gl.ColorMask(1, 1, 1, 1);
}

static void DoFill(const GpuFill* f)
{
	unsigned p = G.rect.id;

	if (f->x1 <= f->x0 || f->y1 <= f->y0)
		return;
	UseTarget(f->slot);
	Scissor(f->top, G.dim);
	SetDepth(true, GL_ALWAYS, true);
	gl.UseProgram(p);
	gl.Uniform2f(UNI(p, "uDim"), (float)G.dim, (float)G.dim);
	gl.Uniform4f(UNI(p, "uRect"), (float)f->x0, (float)f->y0, (float)f->x1, (float)f->y1);
	gl.Uniform1ui(UNI(p, "uColor"), f->color & 0xFFFFu);
	gl.Uniform1f(UNI(p, "uDepth"), 1e30f);
	gl.DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void DoDepthFill(int x0, int y0, int x1, int y1, float depth)
{
	unsigned p = G.rect.id;

	if (x1 <= x0 || y1 <= y0)
		return;
	UseTarget(0);
	gl.ColorMask(0, 0, 0, 0);
	gl.Disable(GL_SCISSOR_TEST);
	SetDepth(true, GL_ALWAYS, true);
	gl.UseProgram(p);
	gl.Uniform2f(UNI(p, "uDim"), (float)G.dim, (float)G.dim);
	gl.Uniform4f(UNI(p, "uRect"), (float)x0, (float)y0, (float)x1, (float)y1);
	gl.Uniform1ui(UNI(p, "uColor"), 0);
	gl.Uniform1f(UNI(p, "uDepth"), depth);
	gl.DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	gl.ColorMask(1, 1, 1, 1);
}

static void SetBlendUniforms(unsigned p, int on, uint32_t k, int needDst, int scale)
{
	gl.Uniform1i(UNI(p, "uBlendOn"), on);
	gl.Uniform1ui(UNI(p, "uBlendK"), k);
	gl.Uniform1i(UNI(p, "uNeedDst"), needDst);
	gl.Uniform1i(UNI(p, "uScale"), scale);
}

static void BindTex(int id, int wm, int hm, unsigned p)
{
	gl.ActiveTexture(GL_TEXTURE0);
	if (id >= 0 && id < GPUGE_TEXTURES && G.tex[id])
		gl.BindTexture(GL_TEXTURE_2D, G.tex[id]);
	gl.Uniform1i(UNI(p, "uWm"), wm);
	gl.Uniform1i(UNI(p, "uHm"), hm);
}

static void DoSprite(const GpuSprite* s)
{
	unsigned p = G.sprite.id;
	bool need  = s->need_dst || s->da;

	if (s->x1 <= s->x0 || s->y1 <= s->y0)
		return;
	if (need)
		CopyRegion(s->slot, s->x0, s->y0, s->x1, s->y1, s->da != 0);
	UseTarget(s->slot);
	Scissor(s->top, G.dim);
	if (s->sdepth)
		SetDepth(true, s->zenable ? GL_LEQUAL : GL_ALWAYS, true);
	else
		SetDepth(false, 0, false);
	SetSamplers(p);
	BindPlanes(s->slot, need, s->da != 0);
	BindTex(s->tex, s->wm, s->hm, p);
	SetBlendUniforms(p, s->blend_on, s->blend_k, need, s->scale);
	gl.Uniform2f(UNI(p, "uDim"), (float)G.dim, (float)G.dim);
	gl.Uniform4f(UNI(p, "uRect"), (float)s->x0, (float)s->y0, (float)s->x1, (float)s->y1);
	gl.Uniform2i(UNI(p, "uOrg"), s->ox, s->oy);
	gl.Uniform1i(UNI(p, "uK"), s->scale);
	gl.Uniform2i(UNI(p, "uUV"), s->u0, s->v0);
	gl.Uniform2i(UNI(p, "uSize"), s->w, s->h);
	gl.Uniform1i(UNI(p, "uTextured"), s->tex >= 0);
	gl.Uniform1i(UNI(p, "uSmooth"), s->smooth);
	gl.Uniform1i(UNI(p, "uTint"), s->tint);
	gl.Uniform1ui(UNI(p, "uCw"), s->cw);
	gl.Uniform1i(UNI(p, "uT4444"), s->t4444);
	gl.Uniform1i(UNI(p, "uDa"), s->da);
	gl.Uniform1ui(UNI(p, "uFlat"), s->flat);
	gl.Uniform1f(UNI(p, "uSz"), s->sz);
	gl.DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void DrawInstances(const float* tris, int count)
{
	const int stride = GPUGE_TRI_FLOATS * (int)sizeof(float);
	size_t bytes	 = (size_t)count * (size_t)stride;

	gl.BindBuffer(GL_ARRAY_BUFFER, G.vbo);
	gl.BufferData(GL_ARRAY_BUFFER, (ptrdiff_t)bytes, tris, GL_STREAM_DRAW);
	for (unsigned i = 0; i < 8; i++)
	{
		gl.EnableVertexAttribArray(i);
		gl.VertexAttribPointer(i, 4, GL_FLOAT, 0, stride, (const void*)(uintptr_t)(i * 16));
		gl.VertexAttribDivisor(i, 1);
	}
	gl.DrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, count);
}

static void DoTris(const GpuTriState* st, const float* tris, int count)
{
	unsigned p = G.tri.id;
	int start  = 0;

	if (count <= 0)
		return;
	UseTarget(st->slot);
	Scissor(st->top, G.dim);
	SetDepth(st->ztest || st->zwrite, st->ztest ? GL_LESS : GL_ALWAYS, st->zwrite != 0);
	if (!st->ztest && !st->zwrite)
		SetDepth(false, 0, false);
	SetSamplers(p);
	BindPlanes(st->slot, st->need_dst != 0, false);
	BindTex(st->tex, st->wm, st->hm, p);
	SetBlendUniforms(p, st->blend_on, st->blend_k, st->need_dst, st->scale);
	gl.Uniform2f(UNI(p, "uDim"), (float)G.dim, (float)G.dim);
	gl.Uniform1i(UNI(p, "uFilter"), st->filter);
	gl.Uniform1i(UNI(p, "uTextured"), st->tex >= 0);
	gl.Uniform1i(UNI(p, "uLitFog"), st->litfog);
	gl.Uniform1i(UNI(p, "uFog"), st->fog);
	gl.Uniform1f(UNI(p, "uFs"), st->fs);
	gl.Uniform1f(UNI(p, "uFe"), st->fe);
	gl.Uniform1ui(UNI(p, "uFogCol"), st->fogcol);
	gl.Uniform1i(UNI(p, "uA4444"), st->a4444);
	if (!st->need_dst)
	{
		DrawInstances(tris, count);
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
		if (bx0 < 0)
			bx0 = 0;
		if (by0 < 0)
			by0 = 0;
		if (bx1 > G.dim)
			bx1 = G.dim;
		if (by1 > G.dim)
			by1 = G.dim;
		if (bx1 > bx0 && by1 > by0)
			CopyRegion(st->slot, bx0, by0, bx1, by1, false);
		UseTarget(st->slot);
		Scissor(st->top, G.dim);
		DrawInstances(tris + (size_t)start * GPUGE_TRI_FLOATS, end - start);
		start = end;
	}
}

static void DoTexture(int id, int w, int h, const uint8_t* rgba)
{
	if (id < 0 || id >= GPUGE_TEXTURES)
		return;
	if (!G.tex[id] || G.texW[id] != w || G.texH[id] != h)
	{
		if (G.tex[id])
			gl.DeleteTextures(1, &G.tex[id]);
		G.tex[id]  = NewTexture(GL_RGBA8UI, w, h, GL_RGBA_INTEGER, GL_UNSIGNED_BYTE);
		G.texW[id] = w;
		G.texH[id] = h;
	}
	gl.ActiveTexture(GL_TEXTURE0);
	gl.BindTexture(GL_TEXTURE_2D, G.tex[id]);
	gl.TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA_INTEGER, GL_UNSIGNED_BYTE, rgba);
}

static void DoBackdrop(int x0, int y0, int w, int h, const uint16_t* px)
{
	if (w <= 0 || h <= 0 || x0 < 0 || y0 < 0 || x0 + w > 1024 || y0 + h > 1024)
		return;
	gl.ActiveTexture(GL_TEXTURE0 + 2);
	gl.BindTexture(GL_TEXTURE_2D, G.back);
	gl.TexSubImage2D(GL_TEXTURE_2D, 0, x0, y0, w, h, GL_RED_INTEGER, GL_UNSIGNED_SHORT, px);
}

static void DoRead(int slot, uint16_t* dst, int row0, int row1, int col0, int col1)
{
	unsigned p = G.pack.id;
	int half0, half1;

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
	half0 = col0 / 2;
	half1 = (col1 + 1) / 2;
	gl.BindFramebuffer(GL_FRAMEBUFFER, G.packFbo);
	gl.Viewport(0, 0, G.dim / 2, G.dim);
	gl.Disable(GL_SCISSOR_TEST);
	gl.Disable(GL_DEPTH_TEST);
	gl.ColorMask(1, 1, 1, 1);
	gl.UseProgram(p);
	gl.Uniform1i(UNI(p, "uSrc"), 0);
	gl.ActiveTexture(GL_TEXTURE0);
	gl.BindTexture(GL_TEXTURE_2D, G.col[slot]);
	gl.Uniform2f(UNI(p, "uDim"), (float)(G.dim / 2), (float)G.dim);
	gl.Uniform4f(UNI(p, "uRect"), (float)half0, (float)row0, (float)half1, (float)row1);
	gl.DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	gl.ReadBuffer(GL_COLOR_ATTACHMENT0);
	gl.PixelStorei(GL_PACK_ROW_LENGTH, G.dim / 2);
	gl.ReadPixels(half0, row0, half1 - half0, row1 - row0, GL_RGBA, GL_UNSIGNED_BYTE,
				  dst + (size_t)row0 * (size_t)G.dim + (size_t)half0 * 2);
	gl.PixelStorei(GL_PACK_ROW_LENGTH, 0);
}

/* ---- command queue --------------------------------------------------------------- */

enum
{
	CMD_SCALE = 1,
	CMD_CLEARSLOT,
	CMD_CLEARPLANES,
	CMD_TEXTURE,
	CMD_BACKDROP,
	CMD_FILL,
	CMD_DEPTHFILL,
	CMD_SPRITE,
	CMD_TRIS,
	CMD_READ,
	CMD_QUIT
};

typedef struct
{
	uint8_t* p;
	size_t len, cap;
} Buf;

#define QN 4
#define FLUSH_BYTES (1u << 20)

static struct
{
	Mutex m;
	Cond work, done;
	Buf q[QN];
	int head, count;
	Buf freeBuf[QN + 2];
	int nfree;
	uint64_t submitted, finished;
	bool quit, inited, initOk, started, ctxFailed;
	ThreadHandle th;
	GpuGeApi api;
	int device;
	Buf cur;
} Q;

static void Exec(const uint8_t* p, size_t len)
{
	size_t at = 0;

	while (at + 8 <= len)
	{
		uint32_t cmd, size;
		const uint8_t* d;

		memcpy(&cmd, p + at, 4);
		memcpy(&size, p + at + 4, 4);
		d = p + at + 8;
		at += 8 + size;
		switch (cmd)
		{
			case CMD_SCALE:
			{
				int s;

				memcpy(&s, d, sizeof(s));
				if (!MakeTargets(s))
					G.ready = false;
				else
					G.ready = true;
				break;
			}
			case CMD_CLEARSLOT:
			{
				int s;

				memcpy(&s, d, sizeof(s));
				if (G.ready && s >= 0 && s < GPUGE_SLOTS)
					ClearSlotGl(s);
				break;
			}
			case CMD_CLEARPLANES:
				if (G.ready)
					ClearPlanesGl();
				break;
			case CMD_TEXTURE:
			{
				int hdr[3];

				memcpy(hdr, d, sizeof(hdr));
				DoTexture(hdr[0], hdr[1], hdr[2], d + sizeof(hdr));
				break;
			}
			case CMD_BACKDROP:
			{
				int hdr[4];

				memcpy(hdr, d, sizeof(hdr));
				DoBackdrop(hdr[0], hdr[1], hdr[2], hdr[3], (const uint16_t*)(d + sizeof(hdr)));
				break;
			}
			case CMD_FILL:
			{
				GpuFill f;

				memcpy(&f, d, sizeof(f));
				if (G.ready)
					DoFill(&f);
				break;
			}
			case CMD_DEPTHFILL:
			{
				struct
				{
					int x0, y0, x1, y1;
					float z;
				} a;

				memcpy(&a, d, sizeof(a));
				if (G.ready)
					DoDepthFill(a.x0, a.y0, a.x1, a.y1, a.z);
				break;
			}
			case CMD_SPRITE:
			{
				GpuSprite s;

				memcpy(&s, d, sizeof(s));
				if (G.ready)
					DoSprite(&s);
				break;
			}
			case CMD_TRIS:
			{
				GpuTriState st;
				int n;

				memcpy(&st, d, sizeof(st));
				memcpy(&n, d + sizeof(st), sizeof(n));
				if (G.ready)
					DoTris(&st, (const float*)(d + sizeof(st) + 8), n);
				break;
			}
			case CMD_READ:
			{
				struct
				{
					int slot, r0, r1, c0, c1;
					uint16_t* dst;
				} a;

				memcpy(&a, d, sizeof(a));
				if (G.ready)
					DoRead(a.slot, a.dst, a.r0, a.r1, a.c0, a.c1);
				break;
			}
			default:
				break;
		}
	}
}

static THREAD_RET GlThread(void* arg)
{
	(void)arg;
	bool ok = CtxCreate(Q.api, Q.device) && InitGl();

	MUTEX_LOCK(&Q.m);
	Q.initOk = ok;
	Q.inited = true;
	COND_BROADCAST(&Q.done);
	MUTEX_UNLOCK(&Q.m);
	if (!ok)
	{
		if (s_proc)
			CtxDestroy();
		return THREAD_RETURN;
	}
	for (;;)
	{
		Buf b;

		MUTEX_LOCK(&Q.m);
		while (!Q.count && !Q.quit)
			COND_WAIT(&Q.work, &Q.m);
		if (!Q.count && Q.quit)
		{
			MUTEX_UNLOCK(&Q.m);
			break;
		}
		b		= Q.q[Q.head];
		Q.head	= (Q.head + 1) % QN;
		Q.count--;
		MUTEX_UNLOCK(&Q.m);
		Exec(b.p, b.len);
		b.len = 0;
		MUTEX_LOCK(&Q.m);
		if (Q.nfree < QN + 2)
			Q.freeBuf[Q.nfree++] = b;
		else
			free(b.p);
		Q.finished++;
		COND_BROADCAST(&Q.done);
		MUTEX_UNLOCK(&Q.m);
	}
	/* everything the context owns goes with it */
	CtxDestroy();
	memset(&G, 0, sizeof(G));
	return THREAD_RETURN;
}

static void Submit(void)
{
	if (!Q.cur.len)
		return;
	MUTEX_LOCK(&Q.m);
	while (Q.count == QN)
		COND_WAIT(&Q.done, &Q.m);
	Q.q[(Q.head + Q.count) % QN] = Q.cur;
	Q.count++;
	Q.submitted++;
	COND_BROADCAST(&Q.work);
	if (Q.nfree)
		Q.cur = Q.freeBuf[--Q.nfree];
	else
		memset(&Q.cur, 0, sizeof(Q.cur));
	MUTEX_UNLOCK(&Q.m);
}

static void* Emit(uint32_t cmd, size_t size)
{
	size_t total = 8 + ((size + 7) & ~(size_t)7);
	uint32_t sz	 = (uint32_t)((size + 7) & ~(size_t)7);
	uint8_t* d;

	if (Q.cur.len + total > Q.cur.cap)
	{
		size_t cap = Q.cur.cap ? Q.cur.cap : (size_t)FLUSH_BYTES * 2;
		uint8_t* np;

		while (cap < Q.cur.len + total)
			cap *= 2;
		np = (uint8_t*)realloc(Q.cur.p, cap);
		if (!np)
			return NULL;
		Q.cur.p	  = np;
		Q.cur.cap = cap;
	}
	d = Q.cur.p + Q.cur.len;
	memcpy(d, &cmd, 4);
	memcpy(d + 4, &sz, 4);
	if (sz)
		memset(d + 8 + sz - 8, 0, 8);
	Q.cur.len += total;
	return d + 8;
}

static void MaybeSubmit(void)
{
	if (Q.cur.len >= FLUSH_BYTES)
		Submit();
}

/* ---- public ----------------------------------------------------------------------- */

static bool s_open;

/* The cards are looked for once per API (opening a context per card is not free) and on a
 * thread of their own, so the caller's current context, if it has one, is never touched; while
 * the renderer is running only the card in use can be named, because the context belongs to its
 * thread. */
static char s_names[2][16][160];
static int s_found[2] = {-1, -1};

static THREAD_RET ScanThread(void* arg)
{
	GpuGeApi api = *(GpuGeApi*)arg;
	int a = api == GPUGE_API_OPENGL ? 0 : 1, n = CtxDeviceCount(), count = 0;

	if (n > 16)
		n = 16;
	for (int i = 0; i < n; i++)
	{
		if (!CtxCreate(api, i))
			continue;
		if (LoadGl())
		{
			const unsigned char* r = gl.GetString(GL_RENDERER);

			snprintf(s_names[a][count], sizeof(s_names[a][count]), "%s", r ? (const char*)r : "OpenGL");
			count++;
		}
		CtxDestroy();
	}
	for (int i = 0; i < count; i++)
	{
		int dup = 0;

		for (int j = 0; j < i; j++)
			if (!strncmp(s_names[a][j], s_names[a][i], strlen(s_names[a][i])))
				dup++;
		if (dup)
		{
			size_t len = strlen(s_names[a][i]);

			snprintf(s_names[a][i] + len, sizeof(s_names[a][i]) - len, " (%d)", dup + 1);
		}
	}
	s_found[a] = count;
	return THREAD_RETURN;
}

static int GpuGl_ListAdapters(GpuGeApi api, char* out, size_t size)
{
	int a = api == GPUGE_API_OPENGL ? 0 : 1;
	size_t used = 0;

	if (out && size)
		out[0] = 0;
	if (s_found[a] < 0)
	{
		ThreadHandle th;

		if (s_open)
		{
			if (api != G.api)
				return 0;
			if (out && size)
				snprintf(out, size, "%s\n", G.device);
			return 1;
		}
		else if (ThreadStart(&th, ScanThread, &api))
			ThreadJoin(th);
		else
			s_found[a] = 0;
	}
	for (int i = 0; i < s_found[a]; i++)
	{
		if (out && size)
		{
			int w = snprintf(out + used, used < size ? size - used : 0, "%s\n", s_names[a][i]);

			if (w > 0 && used + (size_t)w < size)
				used += (size_t)w;
		}
	}
	return s_found[a];
}

static bool GpuGl_Open(GpuGeApi api, const char* adapter)
{
	int device = -1;

	if (s_open)
		GpuGl_Close();
	/* both lists are made now: a context cannot be probed safely while one is running */
	GpuGl_ListAdapters(GPUGE_API_OPENGL, NULL, 0);
	GpuGl_ListAdapters(GPUGE_API_GLES, NULL, 0);
	if (adapter && adapter[0])
	{
		char list[4096];
		int count = GpuGl_ListAdapters(api, list, sizeof(list));
		const char* at = list;

		for (int i = 0; i < count && at && *at; i++)
		{
			const char* nl = strchr(at, '\n');
			size_t len	   = nl ? (size_t)(nl - at) : strlen(at);

			if (len == strlen(adapter) && !strncmp(at, adapter, len))
			{
				device = i;
				break;
			}
			at = nl ? nl + 1 : NULL;
		}
	}
	memset(&Q, 0, sizeof(Q));
	MUTEX_INIT(&Q.m);
	COND_INIT(&Q.work);
	COND_INIT(&Q.done);
	Q.api	 = api;
	Q.device = device >= 0 ? device : 0;
	G.api	 = api;
	if (!ThreadStart(&Q.th, GlThread, NULL))
		return false;
	Q.started = true;
	MUTEX_LOCK(&Q.m);
	while (!Q.inited)
		COND_WAIT(&Q.done, &Q.m);
	MUTEX_UNLOCK(&Q.m);
	if (!Q.initOk)
	{
		ThreadJoin(Q.th);
		Q.started = false;
		memset(&G, 0, sizeof(G));
		return false;
	}
	s_open = true;
	Log_Info("Gpu", "%s renderer on %s", api == GPUGE_API_OPENGL ? "OpenGL" : "OpenGL ES", G.device);
	return true;
}

static void GpuGl_Close(void)
{
	if (!s_open)
		return;
	Submit();
	MUTEX_LOCK(&Q.m);
	Q.quit = true;
	COND_BROADCAST(&Q.work);
	MUTEX_UNLOCK(&Q.m);
	ThreadJoin(Q.th);
	for (int i = 0; i < Q.nfree; i++)
		free(Q.freeBuf[i].p);
	free(Q.cur.p);
	memset(&Q, 0, sizeof(Q));
	s_open = false;
}

static bool GpuGl_IsOpen(void)
{
	return s_open;
}

static const char* GpuGl_DeviceName(void)
{
	return s_open ? G.device : "";
}

static bool GpuGl_SetScale(int scale)
{
	int* d;

	if (!s_open)
		return false;
	d = (int*)Emit(CMD_SCALE, sizeof(int));
	if (!d)
		return false;
	*d = scale;
	GpuGl_Sync();
	return G.ready && G.scale == scale;
}

static void GpuGl_ClearSlot(int slot)
{
	int* d;

	if (!s_open || !(d = (int*)Emit(CMD_CLEARSLOT, sizeof(int))))
		return;
	*d = slot;
	MaybeSubmit();
}

static void GpuGl_ClearPlanes(void)
{
	if (!s_open)
		return;
	Emit(CMD_CLEARPLANES, 0);
}

static void GpuGl_Texture(int id, int w, int h, const uint8_t* rgba)
{
	uint8_t* d;
	int hdr[3] = {id, w, h};

	if (!s_open || !(d = (uint8_t*)Emit(CMD_TEXTURE, sizeof(hdr) + (size_t)w * (size_t)h * 4)))
		return;
	memcpy(d, hdr, sizeof(hdr));
	memcpy(d + sizeof(hdr), rgba, (size_t)w * (size_t)h * 4);
	MaybeSubmit();
}

static void GpuGl_Backdrop(int x0, int y0, int w, int h, const uint16_t* px)
{
	uint8_t* d;
	int hdr[4] = {x0, y0, w, h};

	if (!s_open || w <= 0 || h <= 0 || !(d = (uint8_t*)Emit(CMD_BACKDROP, sizeof(hdr) + (size_t)w * (size_t)h * 2)))
		return;
	memcpy(d, hdr, sizeof(hdr));
	memcpy(d + sizeof(hdr), px, (size_t)w * (size_t)h * 2);
	MaybeSubmit();
}

static void GpuGl_Fill(const GpuFill* f)
{
	void* d;

	if (!s_open || !(d = Emit(CMD_FILL, sizeof(*f))))
		return;
	memcpy(d, f, sizeof(*f));
	MaybeSubmit();
}

static void GpuGl_DepthFill(int x0, int y0, int x1, int y1, float depth)
{
	struct
	{
		int x0, y0, x1, y1;
		float z;
	} a = {x0, y0, x1, y1, depth};
	void* d;

	if (!s_open || !(d = Emit(CMD_DEPTHFILL, sizeof(a))))
		return;
	memcpy(d, &a, sizeof(a));
	MaybeSubmit();
}

static void GpuGl_Sprite(const GpuSprite* s)
{
	void* d;

	if (!s_open || !(d = Emit(CMD_SPRITE, sizeof(*s))))
		return;
	memcpy(d, s, sizeof(*s));
	MaybeSubmit();
}

static void GpuGl_Tris(const GpuTriState* st, const float* tris, int count)
{
	uint8_t* d;
	size_t bytes = (size_t)count * GPUGE_TRI_FLOATS * sizeof(float);
	int hdr[2]	 = {count, 0};

	if (!s_open || count <= 0 || !(d = (uint8_t*)Emit(CMD_TRIS, sizeof(*st) + 8 + bytes)))
		return;
	memcpy(d, st, sizeof(*st));
	memcpy(d + sizeof(*st), hdr, sizeof(hdr));
	memcpy(d + sizeof(*st) + 8, tris, bytes);
	MaybeSubmit();
}

static void GpuGl_Flush(void)
{
	if (s_open)
		Submit();
}

static void GpuGl_Sync(void)
{
	if (!s_open)
		return;
	Submit();
	MUTEX_LOCK(&Q.m);
	while (Q.finished < Q.submitted)
		COND_WAIT(&Q.done, &Q.m);
	MUTEX_UNLOCK(&Q.m);
}

static void GpuGl_Read(int slot, uint16_t* dst, int row0, int row1, int col0, int col1)
{
	struct
	{
		int slot, r0, r1, c0, c1;
		uint16_t* dst;
	} a = {slot, row0, row1, col0, col1, dst};
	void* d;

	if (!s_open || !(d = Emit(CMD_READ, sizeof(a))))
		return;
	memcpy(d, &a, sizeof(a));
	GpuGl_Sync();
}

#else /* GPUGL_NONE */

static int GpuGl_ListAdapters(GpuGeApi api, char* out, size_t size)
{
	(void)api;
	if (out && size)
		out[0] = 0;
	return 0;
}
static bool GpuGl_Open(GpuGeApi api, const char* adapter)
{
	(void)api;
	(void)adapter;
	return false;
}
static void GpuGl_Close(void)
{
}
static bool GpuGl_IsOpen(void)
{
	return false;
}
static const char* GpuGl_DeviceName(void)
{
	return "";
}
static bool GpuGl_SetScale(int scale)
{
	(void)scale;
	return false;
}
static void GpuGl_ClearSlot(int slot)
{
	(void)slot;
}
static void GpuGl_ClearPlanes(void)
{
}
static void GpuGl_Texture(int id, int w, int h, const uint8_t* rgba)
{
	(void)id;
	(void)w;
	(void)h;
	(void)rgba;
}
static void GpuGl_Backdrop(int x0, int y0, int w, int h, const uint16_t* px)
{
	(void)x0;
	(void)y0;
	(void)w;
	(void)h;
	(void)px;
}
static void GpuGl_Fill(const GpuFill* f)
{
	(void)f;
}
static void GpuGl_DepthFill(int x0, int y0, int x1, int y1, float depth)
{
	(void)x0;
	(void)y0;
	(void)x1;
	(void)y1;
	(void)depth;
}
static void GpuGl_Sprite(const GpuSprite* s)
{
	(void)s;
}
static void GpuGl_Tris(const GpuTriState* st, const float* tris, int count)
{
	(void)st;
	(void)tris;
	(void)count;
}
static void GpuGl_Sync(void)
{
}
static void GpuGl_Flush(void)
{
}
static void GpuGl_Read(int slot, uint16_t* dst, int row0, int row1, int col0, int col1)
{
	(void)slot;
	(void)dst;
	(void)row0;
	(void)row1;
	(void)col0;
	(void)col1;
}

#endif

static const GpuGeBackend k_backend = {GpuGl_ListAdapters, GpuGl_Open,	   GpuGl_Close,	   GpuGl_IsOpen,   GpuGl_DeviceName,
									   GpuGl_SetScale,	   GpuGl_ClearSlot, GpuGl_ClearPlanes, GpuGl_Texture, GpuGl_Backdrop,
									   GpuGl_Fill,		   GpuGl_DepthFill, GpuGl_Sprite,	   GpuGl_Tris,	  GpuGl_Sync,
									   GpuGl_Read,		   GpuGl_Flush};

const GpuGeBackend* GpuGl_Backend(void)
{
	return &k_backend;
}
