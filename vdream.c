#include "vdream.h"
#include "vsmile.h"
#include "icono_vdream_core.h"
#include <string.h>
#include <stdio.h>

static float speed;
static unsigned char *pixels = NULL;
static char romPath[1024];
static char sysromPath[1024];
static float emuSpeedFactor;

void ConfigurarVelocidadDesdeArchivo(void)
{
	FILE *config = fopen("vdream_core.config", "r");
	char linea[256];

	if (config)
	{
		while (fgets(linea, sizeof(linea), config))
		{
			if (strncmp(linea, "EMUSPEED=", 9) == 0)
			{
				int valor = atoi(linea + 9);
				if (valor <= 0)
					valor = 100;
				emuSpeedFactor = (float)valor / 100.0f;
				break;
			}
		}
		fclose(config);
	}
	else
		emuSpeedFactor = 1.0f;
}

void ConfigurarIntroDesdeArchivo(void)
{
	FILE *config = fopen("vdream_core.config", "r");
	char linea[256];
	char modo[64] = {0};

    if (config)
	{
		while (fgets(linea, sizeof(linea), config)) 
		{
			if (strncmp(linea, "SKIPINTRO=", 10) == 0)
			{
				strncpy(modo, linea + 10, sizeof(modo) - 1);
				modo[strcspn(modo, "\r\n")] = 0;
				break;
			}
		}
        fclose(config);
	}
	if (strcmp(modo, "FALSE") == 0)
		VSmile_SetIntroEnable(true);
	else
		VSmile_SetIntroEnable(false);
}

void ConfigurarVideoDesdeArchivo(void)
{
	FILE *config = fopen("vdream_core.config", "r");
	char linea[256];
	char modo[64] = {0};

    if (config)
	{
		while (fgets(linea, sizeof(linea), config)) 
		{
			if (strncmp(linea, "VIDEO=", 6) == 0)
			{
				strncpy(modo, linea + 6, sizeof(modo) - 1);
				modo[strcspn(modo, "\r\n")] = 0;
				break;
			}
		}
        fclose(config);
	}
	if (strcmp(modo, "SCREENFILTER_LINEAR") == 0)
		Backend_SetScreenFilter(SCREENFILTER_LINEAR);
	else
		Backend_SetScreenFilter(SCREENFILTER_NEAREST);
}

static void initFunc() 
{
	speed = 0.0f;
	if (!Backend_Init() || !Input_Init() || !VSmile_Init())
		return;
	ConfigurarVideoDesdeArchivo();
	ConfigurarVelocidadDesdeArchivo();
	if (sysromPath[0] != '\0')
		VSmile_LoadSysRom((const char*)&sysromPath);
	else
		VSmile_LoadSysRom("bios.bin");
	if (romPath[0] != '\0')
	{
		VSmile_LoadROM((const char*)&romPath);
		VSmile_SetPause(false);
	}
	else
		VSmile_SetPause(true);
	VSmile_SetRegion(0xf);
	ConfigurarIntroDesdeArchivo();
	VSmile_Reset();
}

static double lastTime = 0.0;

static void frameFunc() 
{
    double now = Backend_GetTime();
    if (lastTime == 0.0)
        lastTime = now;
    double delta = now - lastTime;
    lastTime = now;
    Input_Update();
    speed += delta * emuSpeedFactor;
    const double frameDuration = 1.0 / 60.0;
    while (speed >= frameDuration) 
	{
		VSmile_RunFrame();
        speed -= frameDuration;
    }
    Backend_Update();
}

static void cleanupFunc() 
{
	VSmile_Cleanup();
	Input_Cleanup();
	Backend_Cleanup();
	sg_shutdown();
}

static void eventFunc(sapp_event* event) 
{
	Backend_HandleInput(event->key_code, event->type);
	Input_KeyboardMouseEvent(event);
	if (event->type == SAPP_EVENTTYPE_FILES_DROPPED) 
	{
		const int32_t numFiles = sapp_get_num_dropped_files();
		VSmile_LoadROM(sapp_get_dropped_file_path(0));
		if (numFiles == 2)
			VSmile_LoadSysRom(sapp_get_dropped_file_path(1));
		VSmile_Reset();
		VSmile_SetPause(false);
	}
}

sapp_desc sokol_main(int argc, char* argv[]) 
{
	static char titulo_ventana[1024];
	sapp_icon_desc icono_core =
	{
		.sokol_default = false,
		.images =
		{
			{ .width = 64, .height = 64, .pixels = { .ptr = icono_vdream_core, .size = sizeof(icono_vdream_core) } }
		}
	};
	romPath[0] = '\0';
	sysromPath[0] = '\0';
	if (argc == 2) 
	{
		strncpy((char*)&romPath, argv[1], 1024);
		romPath[1023] = '\0';
	}
	else if (argc == 3) 
	{
		strncpy((char*)&sysromPath, argv[1], 1024);
		strncpy((char*)&romPath, argv[2], 1024);
		sysromPath[1023] = '\0';
		romPath[1023] = '\0';
	}
	if (romPath[0] != '\0')
	{
		const char *filename = romPath;
		const char *slash = strrchr(romPath, '/');
		const char *backslash = strrchr(romPath, '\\');
		if (slash && (!backslash || slash > backslash))
			filename = slash + 1;
		else if (backslash)
			filename = backslash + 1;
		if (strlen(filename) > 1020) 
		{
			char tmp[1024];
			strncpy(tmp, filename, 1020);
			tmp[1020] = '\0';
			strcat(tmp, "...");
			snprintf(titulo_ventana, sizeof(titulo_ventana), "V.Dream: %s", tmp);
		} 
		else
			snprintf(titulo_ventana, sizeof(titulo_ventana), "V.Dream: %s", filename);
	}
	else
		snprintf(titulo_ventana, sizeof(titulo_ventana), "V.Dream");
	sapp_desc desc = 
	{
		.init_cb = initFunc,
		.frame_cb = frameFunc,
		.cleanup_cb = cleanupFunc,
		.event_cb = (void(*)(const sapp_event*))eventFunc,
		.width = 800,
		.height = 600,
		.min_width = 600,
		.min_height = 400,
		.window_title = titulo_ventana,
		.icon = icono_core,
		.enable_dragndrop = false,
		.max_dropped_files = 0,
		.sample_count = 1,
		.high_dpi=false
	};
	return (desc);
}
