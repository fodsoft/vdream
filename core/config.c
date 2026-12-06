// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "config.h"
#include "log.h"
#include "platform.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_ENTRIES 1024
#define SECTION_LEN 48
#define KEY_LEN 48
#define VALUE_LEN 128

typedef struct
{
	char section[SECTION_LEN];
	char key[KEY_LEN];
	char value[VALUE_LEN];
} Entry;

#define MAX_OVERLAY 256

static Entry s_entries[MAX_ENTRIES];
static int s_count;
static Entry s_overlay[MAX_OVERLAY];
static int s_overlayCount;
static char s_path[512];
static bool s_dirty;

static const char s_header[] =
	"; V.Dream core settings (vdcore). Edit freely; unknown or invalid values fall back to defaults.\n"
	"; Sections ending in .VSmile (V.Smile and V.Smile Baby) or .VFlash hold each family's own options.\n"
	"; Graphics.Backend : opengl | opengles | vulkan | direct3d11 | direct3d12 | metal | software\n"
	"; Graphics.Filter  : nearest | linear | fxaa | xbrz2 | xbrz3 | xbrz4\n"
	"; Graphics.Aspect  : 4:3 | frame | stretch\n"
	"; Graphics.Scale   : window size multiplier, 1-12 on V.Smile and 1-8 on V.Flash\n"
	"; Keyboard.*       : SDL key names (Z, Up, Return, Left Shift...); up to two, comma separated\n"
	"; Mouse.*          : Left, Middle, Right, X1, X2\n"
	"; Gamepad.*        : a b x y back start leftshoulder rightshoulder leftstick rightstick\n"
	";                    dpup dpdown dpleft dpright; empty = unbound\n"
	"; HotkeysPad.*     : same button names; join with + for a combination (back+start)\n";

static void CopyStr(char* dst, size_t size, const char* src)
{
	size_t n = strlen(src);

	if (n >= size)
		n = size - 1;
	memcpy(dst, src, n);
	dst[n] = 0;
}

static bool IsBlank(char c)
{
	return (c == ' ' || c == '\t' || c == '\r' || c == '\n');
}

static char* Trim(char* s)
{
	char* end;

	while (IsBlank(*s))
		s++;
	end = s + strlen(s);
	while (end > s && IsBlank(end[-1]))
		end--;
	*end = 0;
	return (s);
}

static Entry* Find(const char* section, const char* key)
{
	for (int i = 0; i < s_count; i++)
	{
		if (!strcasecmp(s_entries[i].section, section) && !strcasecmp(s_entries[i].key, key))
			return (&s_entries[i]);
	}
	return (NULL);
}

static Entry* FindOverlay(const char* section, const char* key)
{
	for (int i = 0; i < s_overlayCount; i++)
	{
		if (!strcasecmp(s_overlay[i].section, section) && !strcasecmp(s_overlay[i].key, key))
			return (&s_overlay[i]);
	}
	return (NULL);
}

static Entry* Store(const char* section, const char* key, const char* value)
{
	Entry* e = Find(section, key);

	if (!e)
	{
		if (s_count >= MAX_ENTRIES)
		{
			Log_Warn("Config", "Too many entries, ignoring %s/%s", section, key);
			return (NULL);
		}
		e = &s_entries[s_count++];
		CopyStr(e->section, sizeof(e->section), section);
		CopyStr(e->key, sizeof(e->key), key);
		e->value[0] = 0;
		s_dirty		= true;
	}
	if (strcmp(e->value, value) != 0)
	{
		CopyStr(e->value, sizeof(e->value), value);
		s_dirty = true;
	}
	return (e);
}

bool Config_Load(const char* path)
{
	FILE* f;
	char line[256];
	char section[SECTION_LEN] = "";

	s_count = 0;
	s_dirty = false;
	CopyStr(s_path, sizeof(s_path), path);

	f = fopen(path, "r");
	if (!f)
	{
		Log_Info("Config", "%s not found, it will be created with defaults", path);
		return (false);
	}
	while (fgets(line, sizeof(line), f))
	{
		char* p = Trim(line);
		char* eq;

		if (*p == 0 || *p == ';' || *p == '#')
			continue;
		if (*p == '[')
		{
			char* end = strchr(p, ']');

			if (end)
			{
				*end = 0;
				CopyStr(section, sizeof(section), Trim(p + 1));
			}
			continue;
		}
		eq = strchr(p, '=');
		if (!eq)
			continue;
		*eq = 0;
		Store(section, Trim(p), Trim(eq + 1));
	}
	fclose(f);
	s_dirty = false;
	Log_Info("Config", "Loaded %s", path);
	return (true);
}

bool Config_Save(void)
{
	FILE* f;

	if (!s_path[0])
		return (false);
	f = fopen(s_path, "w");
	if (!f)
	{
		Log_Warn("Config", "Cannot write %s", s_path);
		return (false);
	}
	fputs(s_header, f);
	/* Entries are grouped by section whatever order they were created in. */
	for (int i = 0; i < s_count; i++)
	{
		bool seen = false;

		for (int j = 0; j < i && !seen; j++)
			seen = !strcasecmp(s_entries[j].section, s_entries[i].section);
		if (seen)
			continue;
		fprintf(f, "\n[%s]\n", s_entries[i].section);
		for (int j = i; j < s_count; j++)
		{
			if (!strcasecmp(s_entries[j].section, s_entries[i].section))
				fprintf(f, "%s=%s\n", s_entries[j].key, s_entries[j].value);
		}
	}
	fclose(f);
	s_dirty = false;
	return (true);
}

bool Config_IsDirty(void)
{
	return (s_dirty);
}

static const char* GetStringEx(const char* section, const char* key, const char* def, bool overlay)
{
	Entry* e = overlay && s_overlayCount ? FindOverlay(section, key) : NULL;

	if (e)
		return (e->value);
	e = Find(section, key);
	if (!e)
		e = Store(section, key, def);
	return (e ? e->value : def);
}

static int GetIntEx(const char* section, const char* key, int def, bool overlay)
{
	Entry* e = overlay && s_overlayCount ? FindOverlay(section, key) : NULL;
	char* end;
	long v;

	if (!e)
		e = Find(section, key);
	if (!e)
	{
		char buf[24];

		snprintf(buf, sizeof(buf), "%d", def);
		Store(section, key, buf);
		return (def);
	}
	v = strtol(e->value, &end, 10);
	if (end == e->value || *end)
	{
		Log_Warn("Config", "%s/%s: '%s' is not a number, using %d", section, key, e->value, def);
		return (def);
	}
	return ((int)v);
}

static bool GetBoolEx(const char* section, const char* key, bool def, bool overlay)
{
	const char* v = GetStringEx(section, key, def ? "true" : "false", overlay);

	if (!strcasecmp(v, "true") || !strcasecmp(v, "1") || !strcasecmp(v, "yes") || !strcasecmp(v, "on"))
		return (true);
	if (!strcasecmp(v, "false") || !strcasecmp(v, "0") || !strcasecmp(v, "no") || !strcasecmp(v, "off"))
		return (false);
	Log_Warn("Config", "%s/%s: '%s' is not a boolean, using %s", section, key, v, def ? "true" : "false");
	return (def);
}

const char* Config_GetString(const char* section, const char* key, const char* def)
{
	return GetStringEx(section, key, def, true);
}

int Config_GetInt(const char* section, const char* key, int def)
{
	return GetIntEx(section, key, def, true);
}

bool Config_GetBool(const char* section, const char* key, bool def)
{
	return GetBoolEx(section, key, def, true);
}

const char* Config_GetStringGlobal(const char* section, const char* key, const char* def)
{
	return GetStringEx(section, key, def, false);
}

int Config_GetIntGlobal(const char* section, const char* key, int def)
{
	return GetIntEx(section, key, def, false);
}

bool Config_GetBoolGlobal(const char* section, const char* key, bool def)
{
	return GetBoolEx(section, key, def, false);
}

const char* Config_GetStringFrom(const char* section, const char* legacy, const char* key, const char* def)
{
	Entry* old;

	if (!FindOverlay(section, key) && !Find(section, key))
	{
		old = Find(legacy, key);
		if (old)
			Store(section, key, old->value);
	}
	return Config_GetString(section, key, def);
}

int Config_GetIntFrom(const char* section, const char* legacy, const char* key, int def)
{
	Entry* old;

	if (!FindOverlay(section, key) && !Find(section, key))
	{
		old = Find(legacy, key);
		if (old)
			Store(section, key, old->value);
	}
	return Config_GetInt(section, key, def);
}

bool Config_GetBoolFrom(const char* section, const char* legacy, const char* key, bool def)
{
	Entry* old;

	if (!FindOverlay(section, key) && !Find(section, key))
	{
		old = Find(legacy, key);
		if (old)
			Store(section, key, old->value);
	}
	return Config_GetBool(section, key, def);
}

void Config_SetString(const char* section, const char* key, const char* value)
{
	Store(section, key, value);
}

void Config_SetInt(const char* section, const char* key, int value)
{
	char buf[24];

	snprintf(buf, sizeof(buf), "%d", value);
	Store(section, key, buf);
}

void Config_SetBool(const char* section, const char* key, bool value)
{
	Store(section, key, value ? "true" : "false");
}

bool Config_SetOverlay(const char* path)
{
	FILE* f;
	char line[256];
	char section[SECTION_LEN] = "";

	s_overlayCount = 0;
	if (!path || !path[0])
		return (false);
	f = fopen(path, "r");
	if (!f)
		return (false);
	while (fgets(line, sizeof(line), f))
	{
		char* p = Trim(line);
		char* eq;
		Entry* e;

		if (*p == 0 || *p == ';' || *p == '#')
			continue;
		if (*p == '[')
		{
			char* end = strchr(p, ']');

			if (end)
			{
				*end = 0;
				CopyStr(section, sizeof(section), Trim(p + 1));
			}
			continue;
		}
		eq = strchr(p, '=');
		if (!eq || s_overlayCount >= MAX_OVERLAY)
			continue;
		*eq = 0;
		e = &s_overlay[s_overlayCount++];
		CopyStr(e->section, sizeof(e->section), section);
		CopyStr(e->key, sizeof(e->key), Trim(p));
		CopyStr(e->value, sizeof(e->value), Trim(eq + 1));
	}
	fclose(f);
	Log_Info("Config", "Per-game settings: %d override(s) from %s", s_overlayCount, path);
	return (s_overlayCount > 0);
}

void Config_GamePath(const char* dir, const char* romPath, char* out, size_t size)
{
	uint32_t hash = 2166136261u;

	for (const char* c = romPath; *c; c++)
		hash = (hash ^ (uint8_t)(*c == '\\' ? '/' : *c)) * 16777619u;
	snprintf(out, size, "%sgamesettings/%08x.ini", dir ? dir : "", hash);
}
