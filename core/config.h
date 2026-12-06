// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef CONFIG_H
#define CONFIG_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C"
{
#endif

	/* Minimal INI store (vdcore.ini). No SDL, no Qt: the launcher and the Qt
	 * frontend can both use it. Section and key names are case-insensitive.
	 * Every getter writes its default into the store when the key is missing, so
	 * the file fills itself with every option on the first run. */

	/* Reads `path` (a missing file is not an error) and remembers it for Save. */
	bool Config_Load(const char* path);
	/* Writes the store back to the path given to Config_Load. */
	bool Config_Save(void);
	/* True when something was added or changed since Load/Save. */
	bool Config_IsDirty(void);

	/* The returned pointer stays valid for the whole run. */
	const char* Config_GetString(const char* section, const char* key, const char* def);
	int Config_GetInt(const char* section, const char* key, int def);
	bool Config_GetBool(const char* section, const char* key, bool def);

	/* Like the getters above, for an option that moved from `legacy` to
	 * `section`: a value only the old section has is carried over. */
	const char* Config_GetStringFrom(const char* section, const char* legacy, const char* key, const char* def);
	int Config_GetIntFrom(const char* section, const char* legacy, const char* key, int def);
	bool Config_GetBoolFrom(const char* section, const char* legacy, const char* key, bool def);

	/* Per-game overrides: a second INI whose keys win over the main store for as
	 * long as it is set. NULL or an empty path clears it. It survives
	 * Config_Load, and nothing is ever written to it from here. */
	bool Config_SetOverlay(const char* path);
	/* "<dir>gamesettings/<hash of romPath>.ini"; dir ends with a separator. */
	void Config_GamePath(const char* dir, const char* romPath, char* out, size_t size);

	/* The same, ignoring the per-game overlay: what the settings dialogs edit. */
	const char* Config_GetStringGlobal(const char* section, const char* key, const char* def);
	int Config_GetIntGlobal(const char* section, const char* key, int def);
	bool Config_GetBoolGlobal(const char* section, const char* key, bool def);

	void Config_SetString(const char* section, const char* key, const char* value);
	void Config_SetInt(const char* section, const char* key, int value);
	void Config_SetBool(const char* section, const char* key, bool value);

#ifdef __cplusplus
}
#endif

#endif
