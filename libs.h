#ifndef LIBS_H
#define LIBS_H
#include "../utils.h"
#include "../vsmile.h"

#ifndef DNDEBUG
	#ifdef SOKOL_LOG
		#undef SOKOL_LOG
	#endif
	#define SOKOL_LOG(msg) VSmile_Log(msg);
#endif

#include "ini.h"

#ifndef NK_NUKLEAR_H_
	#define NK_INCLUDE_FIXED_TYPES
	#define NK_INCLUDE_STANDARD_IO
	#define NK_INCLUDE_STANDARD_BOOL
	#define NK_INCLUDE_DEFAULT_ALLOCATOR
	#define NK_INCLUDE_VERTEX_BUFFER_OUTPUT
	#define NK_INCLUDE_FONT_BAKING
	#define NK_INCLUDE_DEFAULT_FONT
	#define NK_INCLUDE_STANDARD_VARARGS
	#include "nuklear.h"
#endif

#ifndef SOKOL_APP_INCLUDED
	#include "sokol_app.h"
#endif
#ifndef SOKOL_AUDIO_INCLUDED
	#include "sokol_audio.h"
#endif
#ifndef SOKOL_GFX_INCLUDED
	#include "sokol_gfx.h"
#endif
#ifndef SOKOL_GL_INCLUDED
	#include "sokol_gl.h"
#endif
#ifndef SOKOL_NUKLEAR_INCLUDED
	#include "sokol_nuklear.h"
#endif
#ifndef SOKOL_GLUE_INCLUDED
	#include "sokol_glue.h"
#endif

#endif
