#include "vsmile.h"

static VSmile_t this;

bool VSmile_Init() 
{
	memset(&this, 0, sizeof(VSmile_t));
	if (!Bus_Init() || !CPU_Init() || !PPU_Init() || !SPU_Init() || !Controller_Init())
		return (false);
	this.clockScale = 1.0f;
	this.introEnabled = true;
	return (true);
}

void VSmile_Cleanup() 
{
	Controller_Cleanup();
	PPU_Cleanup();
	SPU_Cleanup();
	CPU_Cleanup();
	Bus_Cleanup();
}

void VSmile_RunFrame() 
{
	if (this.isHalted || (this.paused && !this.step))
		return;
	float cyclesPerLine = CYCLES_PER_LINE * this.clockScale;
	while (true) 
	{
		this.cyclesLeft += cyclesPerLine;
		while (this.cyclesLeft > 0) 
		{
			int32_t cycles = CPU_Tick();
			if (this.isHalted)
				return;
			SPU_Tick(cycles);
			this.cyclesLeft -= cycles;
		}
		Bus_Update(cyclesPerLine-this.cyclesLeft);
		Controller_Tick(cyclesPerLine-this.cyclesLeft);
		if (PPU_RenderLine())
			break;
	}
	this.step = false;
}

void VSmile_Reset() 
{
	Bus_Reset();
	CPU_Reset();
	PPU_Reset();
	this.isHalted = false;
}

void VSmile_SaveState(GuardarEstado write)
{
    write(&this, sizeof(VSmile_t));
}

bool VSmile_LoadState(CargarEstado read)
{
    return (read(&this, sizeof(VSmile_t)));
}

void VSmile_LoadROM(const char* path)
{
	Bus_LoadROM(path);
	Backend_GetFileName(path);
	this.romLoaded = true;
}

void VSmile_LoadSysRom(const char* path) 
{
	Bus_LoadSysRom(path);
}

void VSmile_SetRegion(uint8_t region) 
{
	GPIO_SetRegion(region);
}

void VSmile_SetIntroEnable(bool shouldShowIntro) 
{
	this.introEnabled = shouldShowIntro;
	GPIO_SetIntroEnable(shouldShowIntro);
}

bool VSmile_GetIntroEnable() 
{
	return (this.introEnabled);
}

bool VSmile_GetPaused() 
{
	return (this.paused);
}

void VSmile_SetPause(bool isPaused) 
{
	if (this.romLoaded)
		this.paused = isPaused;
	else
		this.paused = true;
}

float VSmile_GetClockScale() 
{
	return (this.clockScale);
}

void VSmile_SetClockScale(float newScale) 
{
	this.clockScale = newScale;
}

void VSmile_Step() 
{
	this.paused = true;
	this.step = true;
}
