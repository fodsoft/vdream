#include "input.h"
#include <string.h>
#define KEYDEF(keycode) \
	(Mapping_t){\
		.deviceType=INPUT_DEVICETYPE_KEYBOARD,\
		.deviceID=0,\
		.inputType=INPUT_INPUTTYPE_BUTTON,\
		.inputID=keycode,\
		.value=0x7fff,\
	}

static Input_t this;

static const char* mappingStrings[2][NUM_INPUTS] = 
{
	{
		"c0up",    "c0down",   "c0left", "c0right",
		"c0red",   "c0yellow", "c0blue", "c0green",
		"c0enter", "c0help",   "c0exit", "c0abc",
	},
	{
		"c1up",    "c1down",   "c1left", "c1right",
		"c1red",   "c1yellow", "c1blue", "c1green",
		"c1enter", "c1help",   "c1exit", "c1abc",
	},
};

static void _Input_CheckInput(uint8_t deviceType, uint8_t deviceID, uint8_t inputType, uint16_t inputID, int16_t value);
static int8_t _Input_GetDeviceID(struct Gamepad_device* device);
static void _Input_GamepadButtonDown(struct Gamepad_device* device, unsigned int buttonID, double timestamp, void* context);
static void _Input_GamepadButtonUp(struct Gamepad_device* device, unsigned int buttonID, double timestamp, void* context);
static void _Input_GamepadAxisChange(struct Gamepad_device * device, unsigned int axisID, float value, float lastValue, double timestamp, void * context);
static void _Input_GamepadAttached(struct Gamepad_device * device, void * context);
static void _Input_GamepadDetached(struct Gamepad_device * device, void * context);
static bool _Input_GetMappingString(Mapping_t mapping, char string[11]);
static bool _Input_GetMappingFromString(Mapping_t* outMapping, const char* string);
static char _Input_GetHexDigitChar(uint8_t digit);
static uint8_t _Input_GetValueFromHexDigit(char c);

bool Input_Init()
{
	memset(&this, 0, sizeof(Input_t));
	Gamepad_init();
	Gamepad_buttonDownFunc(_Input_GamepadButtonDown, NULL);
	Gamepad_buttonUpFunc(_Input_GamepadButtonUp, NULL);
	Gamepad_axisMoveFunc(_Input_GamepadAxisChange, NULL);
	Gamepad_deviceAttachFunc(_Input_GamepadAttached, NULL);
	Gamepad_deviceRemoveFunc(_Input_GamepadDetached, NULL);
	this.gamepadID[0] = -1;
	this.gamepadID[1] = -1;
	this.inputEnabled = true;
	char stringBuf[64];
	Mapping_t mapping;

	for (uint32_t i = 0; i < NUM_INPUTS; i++)
	{
		if (!UserSettings_ReadString(mappingStrings[0][i], stringBuf, sizeof(stringBuf)))
			continue;
		const char* token = stringBuf;
		const char* sep = strchr(token, ';');
		char primary[12] = {0};
		if (sep) 
		{
			size_t len = (size_t)(sep - token);
			if (len > 11) 
				len = 11;
			strncpy(primary, token, len);
			primary[len] = '\0';
		}
		else
		{
			strncpy(primary, token, 11);
			primary[11] = '\0';
		}
		char alt[12] = {0};
		if (sep && *(sep + 1) != '\0') 
		{
			strncpy(alt, sep + 1, 11);
			alt[11] = '\0';
		}
		if (_Input_GetMappingFromString(&mapping, primary))
			this.controllerMappings[0][i] = mapping;
		if (alt[0] != '\0' && _Input_GetMappingFromString(&mapping, alt))
			this.controllerAltMappings[0][i] = mapping;
	}
	return (true);
}

void Input_Cleanup()
{
	Gamepad_shutdown();
}

void Input_Update()
{
	Gamepad_processEvents();
	this.checkPadTimer--;
	if (this.checkPadTimer < 0) 
	{
		this.checkPadTimer = INPUT_CHECKPAD_TIMER;
		Gamepad_detectDevices();
	}
	if (this.inputEnabled) 
	{
		if (Input_GetChangedButtons(0))
			Controller_UpdateButtons(0, this.curr[0]);
		if (Input_GetChangedButtons(1))
			Controller_UpdateButtons(1, this.curr[1]);
	}
	this.prev[0] = this.curr[0];
	this.prev[1] = this.curr[1];
}

uint32_t Input_GetChangedButtons(uint8_t ctrlNum) 
{
	return (this.curr[ctrlNum] ^ this.prev[ctrlNum]);
}

void Input_SetControlsEnable(bool isEnabled)
{
	this.inputEnabled = isEnabled;
}

void Input_KeyboardMouseEvent(sapp_event* event)
{
	switch (event->type)
	{
		case SAPP_EVENTTYPE_KEY_DOWN:
			_Input_CheckInput(INPUT_DEVICETYPE_KEYBOARD, 0, INPUT_INPUTTYPE_BUTTON, event->key_code, 0x7fff);
			break;
		case SAPP_EVENTTYPE_KEY_UP:
			_Input_CheckInput(INPUT_DEVICETYPE_KEYBOARD, 0, INPUT_INPUTTYPE_BUTTON, event->key_code, 0x0000);
			break;
		case SAPP_EVENTTYPE_MOUSE_MOVE:
			if (event->mouse_dx != 0)
				_Input_CheckInput(INPUT_DEVICETYPE_MOUSE, 0, INPUT_INPUTTYPE_MOTION, 0, event->mouse_dx);
			if (event->mouse_dy != 0)
				_Input_CheckInput(INPUT_DEVICETYPE_MOUSE, 0, INPUT_INPUTTYPE_MOTION, 1, event->mouse_dy);
			break;
		case SAPP_EVENTTYPE_MOUSE_SCROLL:
			if (event->scroll_x != 0)
				_Input_CheckInput(INPUT_DEVICETYPE_MOUSE, 0, INPUT_INPUTTYPE_MOTION, 2, event->scroll_x);
			if (event->scroll_y != 0)
				_Input_CheckInput(INPUT_DEVICETYPE_MOUSE, 0, INPUT_INPUTTYPE_MOTION, 3, event->scroll_y);
			break;
		case SAPP_EVENTTYPE_MOUSE_DOWN:
			_Input_CheckInput(INPUT_DEVICETYPE_MOUSE, 0, INPUT_INPUTTYPE_BUTTON, event->mouse_button, 0x7fff);
			break;
		case SAPP_EVENTTYPE_MOUSE_UP:
			_Input_CheckInput(INPUT_DEVICETYPE_MOUSE, 0, INPUT_INPUTTYPE_BUTTON, event->mouse_button, 0);
			break;
		default:
			break;
	}
}

static void _Input_CheckInput(uint8_t deviceType, uint8_t deviceID, uint8_t inputType, uint16_t inputID, int16_t value)
{
	Mapping_t event = 
	{
		.deviceType = deviceType,
		.deviceID = deviceID,
		.inputType = inputType,
		.inputID = inputID,
		.value = value,
	};
	this.lastEvent = event;
	for (uint32_t p = 0; p < 2; p++)
	{
		for (uint32_t i = 0; i < NUM_INPUTS; i++)
		{
			Mapping_t primary = this.controllerMappings[p][i];
			Mapping_t alt     = this.controllerAltMappings[p][i];
			bool matched = false;
			int16_t threshold = 0;
			if ((primary.raw & 0xffff) == (event.raw & 0xffff)) 
			{
				matched = true;
				threshold = primary.value;
			}
			else if ((alt.raw & 0xffff) == (event.raw & 0xffff)) 
			{
				matched = true;
				threshold = alt.value;
			}
			if (matched) 
			{
				if (((threshold < 0) && (value <= threshold)) || ((threshold > 0) && value >= threshold))
					this.curr[p] |=  (1 << i);
				else
					this.curr[p] &= ~(1 << i);
			}
		}
	}
}

static int8_t _Input_GetDeviceID(struct Gamepad_device* device)
{
	if (device->deviceID == this.gamepadID[0])
		return (0);
	else if (device->deviceID == this.gamepadID[1])
		return (1);
	return (-1);
}

static void _Input_GamepadButtonDown(struct Gamepad_device* device, unsigned int buttonID, double timestamp, void* context) 
{
	int8_t deviceID = _Input_GetDeviceID(device);
	if (deviceID >= 0)
		_Input_CheckInput(INPUT_DEVICETYPE_CONTROLLER, deviceID, INPUT_INPUTTYPE_BUTTON, buttonID, 0x7fff);
}

static void _Input_GamepadButtonUp(struct Gamepad_device* device, unsigned int buttonID, double timestamp, void* context)
{
	int8_t deviceID = _Input_GetDeviceID(device);
	if (deviceID >= 0)
		_Input_CheckInput(INPUT_DEVICETYPE_CONTROLLER, deviceID, INPUT_INPUTTYPE_BUTTON, buttonID, 0);
}

static void _Input_GamepadAxisChange(struct Gamepad_device * device, unsigned int axisID, float value, float lastValue, double timestamp, void * context)
{
	int8_t deviceID = _Input_GetDeviceID(device);
	if (deviceID >= 0) 
	{
		int16_t axisValue = (int16_t)(value * 32767.0f);
		_Input_CheckInput(INPUT_DEVICETYPE_CONTROLLER, deviceID, INPUT_INPUTTYPE_AXIS, axisID, axisValue);
	}
}

static void _Input_GamepadAttached(struct Gamepad_device * device, void * context)
{
	if (this.gamepadID[0] == -1)
		this.gamepadID[0] = device->deviceID;
	else if (this.gamepadID[1] == -1)
		this.gamepadID[1] = device->deviceID;
}

static void _Input_GamepadDetached(struct Gamepad_device * device, void * context)
{
	if (device->deviceID == this.gamepadID[0])
		this.gamepadID[0] = -1;
	else if (device->deviceID == this.gamepadID[1])
		this.gamepadID[1] = -1;
}

void Input_SaveMappings()
{
	char primary[11];
	char alt[11];
	char out[24];

	for (uint32_t p = 0; p < 2; p++)
	{
		for (uint32_t i = 0; i < NUM_INPUTS; i++)
		{
			memset(primary, 0, sizeof(primary));
			memset(alt, 0, sizeof(alt));
			memset(out, 0, sizeof(out));
			if (_Input_GetMappingString(this.controllerMappings[p][i], primary))
			{
				if (this.controllerAltMappings[p][i].raw != 0 && _Input_GetMappingString(this.controllerAltMappings[p][i], alt))
				{
					snprintf(out, sizeof(out), "%s;%s", primary, alt);
					UserSettings_WriteString(mappingStrings[p][i], out, (uint32_t)strlen(out));
				}
				else
                    UserSettings_WriteString(mappingStrings[p][i], primary, 11);
			}
		}
	}
}

static bool _Input_GetMappingString(Mapping_t mapping, char string[11])
{
	memset(string, 0, sizeof(*string));
	switch (mapping.deviceType)
	{
		case INPUT_DEVICETYPE_KEYBOARD:
			string[0] = 'K';
			string[1] = '0';
			break;
		case INPUT_DEVICETYPE_MOUSE:
			string[0] = 'M';
			string[1] = '0';
			break;
		case INPUT_DEVICETYPE_CONTROLLER:
			string[0] = 'C';
			string[1] = '0' + mapping.deviceID;
			break;
		default:
			return (false);
	}
	switch (mapping.inputType) 
	{
		case INPUT_INPUTTYPE_BUTTON: 
			string[2] = 'B';
			break;
		case INPUT_INPUTTYPE_AXIS: 
			string[2] = 'A';
			break;
		case INPUT_INPUTTYPE_MOTION: 
			string[2] = 'M';
			break;
		default:
			return (false);
	}
	if (mapping.inputID > 0x3ff)
		return (false);
	uint16_t inputID = mapping.inputID;
	for (uint32_t i = 0; i < 3; i++)
	{
		string[3+i] = _Input_GetHexDigitChar(inputID & 0xf);
		inputID >>= 4;
	}
	uint16_t value = mapping.value;
	for (uint32_t i = 0; i < 4; i++)
	{
		string[6+i] = _Input_GetHexDigitChar(value & 0xf);
		value >>= 4;
	}
	string[10] = '\0';
	return (true);
}

static bool _Input_GetMappingFromString(Mapping_t* outMapping, const char* string)
{
	bool success = false;
	const char* token = string;

	while (token && *token)
	{
		const char* sep = strchr(token, ';');
		char buffer[12];
		if (sep)
		{
			size_t len = sep - token;
			if (len > 11)
				len = 11;
			strncpy(buffer, token, len);
			buffer[len] = '\0';
			token = sep + 1;
		}
		else
		{
			strncpy(buffer, token, 11);
			buffer[11] = '\0';
			token = NULL;
		}
		Mapping_t mapping;
		mapping.raw = 0;
		switch (buffer[0])
		{
			case 'K': case 'k':
				mapping.deviceType = INPUT_DEVICETYPE_KEYBOARD;
				break;
			case 'M': case 'm':
				mapping.deviceType = INPUT_DEVICETYPE_MOUSE;
				break;
			case 'C': case 'c':
			{
				mapping.deviceType = INPUT_DEVICETYPE_CONTROLLER;
				uint8_t deviceID = _Input_GetValueFromHexDigit(buffer[1]);
				if (deviceID > 3)
					continue;
				mapping.deviceID = deviceID;
			}
			break;
			default:
				continue;
		}
		switch (buffer[2])
		{
			case 'B': case 'b':
				mapping.inputType = INPUT_INPUTTYPE_BUTTON;
				break;
			case 'A': case 'a':
				mapping.inputType = INPUT_INPUTTYPE_AXIS;
				break;
			case 'M': case 'm':
				mapping.inputType = INPUT_INPUTTYPE_MOTION;
				break;
			default:
				continue;
		}
		uint16_t inputID = 0;
		for (uint32_t i = 0; i < 3; i++)
		{
			uint8_t digitValue = _Input_GetValueFromHexDigit(buffer[3+i]);
			if (digitValue > 0xf)
				goto next;
			inputID = (inputID << 4) | digitValue;
		}
		if (inputID > 0x3ff)
			goto next;
		mapping.inputID = inputID;
		int16_t value = 0;
		for (uint32_t i = 0; i < 4; i++)
		{
			uint8_t digitValue = _Input_GetValueFromHexDigit(buffer[6+i]);
			if (digitValue > 0xf)
			goto next;
			value = (value << 4) | digitValue;
		}
		mapping.value = value;
		*outMapping = mapping;
		success = true;
		next: ;
	}
	return (success);
}

static char _Input_GetHexDigitChar(uint8_t digit)
{
	if (digit >= 10)
		return ((digit-10) + 'A');
	return (digit + '0');
}

static uint8_t _Input_GetValueFromHexDigit(char c)
{
	if (c >= '0' && c <= '9')
		return (c-'0');
	if (c >= 'A' && c <= 'F')
		return ((c-'A')+10);
	if (c >= 'a' && c <= 'f')
		return ((c-'a') + 10);
	return (0xff);
}
