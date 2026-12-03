// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "bindings.h"

/* V.Smile and V.Flash share this layout. */
static const BindingDef s_smile[] = {
	{"Up", INPUT_UP, "Up", "dpup", ""},
	{"Down", INPUT_DOWN, "Down", "dpdown", ""},
	{"Left", INPUT_LEFT, "Left", "dpleft", ""},
	{"Right", INPUT_RIGHT, "Right", "dpright", ""},
	{"Red", INPUT_RED, "Z", "a", ""},
	{"Yellow", INPUT_YELLOW, "X", "b", ""},
	{"Blue", INPUT_BLUE, "C", "x", ""},
	{"Green", INPUT_GREEN, "V", "y", ""},
	{"Enter", INPUT_ENTER, "Return,Keypad Enter", "start", ""},
	{"Help", INPUT_HELP, "H", "leftshoulder", ""},
	{"Exit", INPUT_EXIT, "Backspace", "back", ""},
	{"ABC", INPUT_ABC, "A", "rightshoulder", ""},
};

static const BindingDef s_baby[] = {
	{"Yellow", INPUT_BABY_YELLOW, "Z", "x", ""},	  {"Blue", INPUT_BABY_BLUE, "X", "y", ""},
	{"Orange", INPUT_BABY_ORANGE, "C", "b", ""},	  {"Green", INPUT_BABY_GREEN, "V", "a", ""},
	{"Red", INPUT_BABY_RED, "B", "leftshoulder", ""}, {"Cloud", INPUT_BABY_CLOUD, "A", "rightshoulder", ""},
	{"Ball", INPUT_BABY_BALL, "S", "dpup", ""},		  {"Exit", INPUT_BABY_EXIT, "Backspace", "back", ""},
	{"Mode1", INPUT_BABY_MODE1, "1", "", ""},		  {"Mode2", INPUT_BABY_MODE2, "2", "", ""},
	{"Mode3", INPUT_BABY_MODE3, "3", "", ""},
};

static const HotkeyDef s_hotkeys[HK_COUNT] = {
	[HK_PAUSE]			 = {"Pause", "Pause / resume", "Escape,AC Back", ""},
	[HK_RESET]			 = {"Reset", "Reset", "F1", ""},
	[HK_FRAME_ADVANCE]	 = {"FrameAdvance", "Frame advance", "F10", ""},
	[HK_FULLSCREEN]		 = {"Fullscreen", "Full screen", "F11", ""},
	[HK_SAVE_STATE]		 = {"SaveState", "Save state", "F5", ""},
	[HK_LOAD_STATE]		 = {"LoadState", "Load state", "F7", ""},
	[HK_NEXT_SLOT]		 = {"NextSlot", "Next state slot", "F6", ""},
	[HK_PREV_SLOT]		 = {"PrevSlot", "Previous state slot", "F8", ""},
	[HK_SCREENSHOT]		 = {"Screenshot", "Screenshot", "F12", ""},
	[HK_FAST_FORWARD]	 = {"FastForward", "Fast forward (hold)", "Tab", ""},
	[HK_SLOW_MOTION]	 = {"SlowMotion", "Slow motion (hold)", "Left Shift", ""},
	[HK_SPEED_UP]		 = {"SpeedUp", "Speed up", "=", ""},
	[HK_SPEED_DOWN]		 = {"SpeedDown", "Speed down", "-", ""},
	[HK_SPEED_RESET]	 = {"SpeedReset", "Normal speed", "0", ""},
	[HK_REWIND]			 = {"Rewind", "Rewind (hold)", "R", ""},
	[HK_MUTE]			 = {"Mute", "Mute", "M", ""},
	[HK_VOLUME_UP]		 = {"VolumeUp", "Volume up", "Keypad +", ""},
	[HK_VOLUME_DOWN]	 = {"VolumeDown", "Volume down", "Keypad -", ""},
	[HK_NEXT_FILTER]	 = {"NextFilter", "Next screen filter", "F9", ""},
	[HK_SCALE_UP]		 = {"ScaleUp", "Bigger window", "PageUp", ""},
	[HK_SCALE_DOWN]		 = {"ScaleDown", "Smaller window", "PageDown", ""},
	[HK_RESOLUTION_UP]	 = {"ResolutionUp", "Higher resolution", "]", ""},
	[HK_RESOLUTION_DOWN] = {"ResolutionDown", "Lower resolution", "[", ""},
	[HK_SHOW_FPS]		 = {"ShowFps", "Show FPS", "F3", ""},
	[HK_FREECAM_TOGGLE]	 = {"FreeCam", "Free camera on / off", "F4", ""},
	[HK_FREECAM_RESET]	 = {"FreeCamReset", "Free camera: reset", "P", ""},
	[HK_FREECAM_FORWARD] = {"FreeCamForward", "Free camera: forward (hold)", "I", ""},
	[HK_FREECAM_BACK]	 = {"FreeCamBack", "Free camera: back (hold)", "K", ""},
	[HK_FREECAM_LEFT]	 = {"FreeCamLeft", "Free camera: left (hold)", "J", ""},
	[HK_FREECAM_RIGHT]	 = {"FreeCamRight", "Free camera: right (hold)", "L", ""},
	[HK_FREECAM_UP]		 = {"FreeCamUp", "Free camera: up (hold)", "O", ""},
	[HK_FREECAM_DOWN]	 = {"FreeCamDown", "Free camera: down (hold)", "U", ""},
	[HK_FREECAM_LOOK_LEFT]	 = {"FreeCamLookLeft", "Free camera: look left (hold)", "Keypad 4", ""},
	[HK_FREECAM_LOOK_RIGHT]	 = {"FreeCamLookRight", "Free camera: look right (hold)", "Keypad 6", ""},
	[HK_FREECAM_LOOK_UP]	 = {"FreeCamLookUp", "Free camera: look up (hold)", "Keypad 8", ""},
	[HK_FREECAM_LOOK_DOWN]	 = {"FreeCamLookDown", "Free camera: look down (hold)", "Keypad 2", ""},
	[HK_QUIT]			 = {"Quit", "Quit", "", ""},
};

const BindingDef* Bindings_Get(Console console, int* count)
{
	if (console == CONSOLE_VSMILEBABY)
	{
		*count = (int)(sizeof(s_baby) / sizeof(s_baby[0]));
		return (s_baby);
	}
	*count = (int)(sizeof(s_smile) / sizeof(s_smile[0]));
	return (s_smile);
}

const HotkeyDef* Hotkeys_Get(int* count)
{
	*count = HK_COUNT;
	return (s_hotkeys);
}
