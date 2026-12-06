#if defined(_WIN32)
  #define SOKOL_D3D11
#elif defined(__linux__)
  #define SOKOL_GLCORE33
#else
  #error
#endif

#ifndef INI_IMPLEMENTATION
	#define INI_IMPLEMENTATION
#endif
#ifndef NK_IMPLEMENTATION
	#define NK_IMPLEMENTATION
#endif
#ifndef SOKOL_NUKLEAR_IMPL
	#define SOKOL_NUKLEAR_IMPL
#endif
#ifndef SOKOL_APP_IMPL
	#define SOKOL_APP_IMPL
#endif
#ifndef SOKOL_AUDIO_IMPL
	#define SOKOL_AUDIO_IMPL
#endif
#ifndef SOKOL_GFX_IMPL
	#define SOKOL_GFX_IMPL
#endif
#ifndef SOKOL_GL_IMPL
	#define SOKOL_GL_IMPL
#endif
#ifndef SOKOL_GLUE_IMPL
	#define SOKOL_GLUE_IMPL
#endif

#include "gamepad_private.c"
#if defined(_WIN32)
  #include "gamepad_dinput.c"
#elif defined(__linux__)
  #include "gamepad_linux.c"
#else
  #error
#endif

#include "libs.h"