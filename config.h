#ifndef CONFIG_H
#define CONFIG_H
#include "../utils.h"
#include "../vsmile.h"
#include "backend.h"
#include "libs.h"
#include "ini.h"

typedef struct 
{
	ini_t* ini;
} UserSettings_t;

bool UserSettings_Init();
void UserSettings_Cleanup();
bool UserSettings_ReadString(const char* name, char* value, uint32_t bufferSize);
void UserSettings_WriteString(const char* name, char* value, uint32_t size);

#endif
