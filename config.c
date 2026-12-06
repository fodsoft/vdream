#include "config.h"

typedef struct 
{
	const char* name;
	const char* value;
} DefaultEntry_t;

static UserSettings_t this;
static const char* settingsPath = "vdream_core.config";

static const DefaultEntry_t defaults[] =
{
	{ "c0up", "K0B0577FFF;K0B1097FFF" },
	{ "c0down", "K0B0537FFF;K0B1087FFF" },
	{ "c0left", "K0B0417FFF;K0B1077FFF" },
	{ "c0right", "K0B0447FFF;K0B1067FFF" },
	{ "c0red", "K0B05A7FFF" },
	{ "c0yellow","K0B0587FFF" },
	{ "c0blue", "K0B0437FFF" },
	{ "c0green", "K0B0567FFF" },
	{ "c0enter", "K0B0207FFF" },
	{ "c0help", "K0B0517FFF" },
	{ "c0exit", "K0B0457FFF" },
	{ "c0abc", "K0B1017FFF" },
};

static ini_t* _UserSettings_LoadIni(const char* path);
static ini_t* _UserSettings_GetDefaults();

bool UserSettings_Init() 
{
	memset(&this, 0, sizeof(UserSettings_t));
	this.ini = _UserSettings_LoadIni(settingsPath);
	if (!this.ini)
		this.ini = _UserSettings_GetDefaults();
	return (true);
}

void UserSettings_Cleanup()
{
	int size = ini_save(this.ini, NULL, 0);
	char* data = malloc(size);
	if (data)
	{
		size = ini_save(this.ini, data, size);
		FILE* file = fopen(settingsPath, "w");
		if (file) 
		{
			fwrite(data, size-1, sizeof(uint8_t), file);
			fclose(file);
		}
		free(data);
	}
	if (this.ini)
		ini_destroy(this.ini);
}

static ini_t* _UserSettings_LoadIni(const char* path)
{
	FILE* file = fopen(path, "rb");
	if (!file)
		return (NULL);
	fseek(file, 0, SEEK_END);
	uint32_t size = ftell(file);
	fseek(file, 0, SEEK_SET);
	char* buffer = malloc(size+1);
	if (!buffer)
		return (NULL);
	fread(buffer, size, sizeof(char), file);
	buffer[size] = '\0';
	ini_t* ini = ini_load(buffer, NULL);
	free(buffer);
	return (ini);
}

static ini_t* _UserSettings_GetDefaults()
{
	ini_t* ini = ini_create(NULL);
	uint32_t defaultsSize = sizeof(defaults)/sizeof(defaults[0]);
	for (uint32_t i = 0; i < defaultsSize; i++)
	{
		ini_property_add
		(
			ini, INI_GLOBAL_SECTION,
			defaults[i].name, strlen(defaults[i].name),
			defaults[i].value, strlen(defaults[i].value)
		);
	}
	return (ini);
}

void UserSettings_WriteString(const char* name, char* value, uint32_t size)
{
	int propertyIndex = ini_find_property(this.ini, INI_GLOBAL_SECTION, name, strlen(name));
	ini_property_value_set(this.ini, INI_GLOBAL_SECTION, propertyIndex, value, size);
}

bool UserSettings_ReadString(const char* name, char* value, uint32_t bufferSize)
{
	int propertyIndex = ini_find_property(this.ini, INI_GLOBAL_SECTION, name, strlen(name));
	const char* valueText = ini_property_value(this.ini, INI_GLOBAL_SECTION, propertyIndex);
	if (!valueText)
		return (false);
	memcpy(value, valueText, bufferSize);
	return (true);
}
