#ifndef __GAMEPAD_PRIVATE_H__
#define __GAMEPAD_PRIVATE_H__
#include <stdlib.h>
#include <stdbool.h> 

enum Gamepad_eventType 
{
	GAMEPAD_EVENT_DEVICE_ATTACHED,
	GAMEPAD_EVENT_DEVICE_REMOVED,
	GAMEPAD_EVENT_BUTTON_DOWN,
	GAMEPAD_EVENT_BUTTON_UP,
	GAMEPAD_EVENT_AXIS_MOVED
};

struct Gamepad_buttonEvent 
{
	struct Gamepad_device * device;
	double timestamp;
	unsigned int buttonID;
	bool down;
};

struct Gamepad_axisEvent 
{
	struct Gamepad_device * device;
	double timestamp;
	unsigned int axisID;
	float value;
	float lastValue;
};

extern void (*Gamepad_axisMoveCallback)(struct Gamepad_device * device, unsigned int axisID, float value, float lastValue, double timestamp, void * context);
extern void *Gamepad_axisMoveContext;
extern void (*Gamepad_buttonDownCallback)(struct Gamepad_device * device, unsigned int buttonID, double timestamp, void * context);
extern void *Gamepad_buttonDownContext;
extern void (*Gamepad_buttonUpCallback)(struct Gamepad_device * device, unsigned int buttonID, double timestamp, void * context);
extern void *Gamepad_buttonUpContext;
extern void (*Gamepad_deviceAttachCallback)(struct Gamepad_device * device, void * context);
extern void *Gamepad_deviceAttachContext;
extern void (*Gamepad_deviceRemoveCallback)(struct Gamepad_device * device, void * context);
extern void *Gamepad_deviceRemoveContext;

#endif
