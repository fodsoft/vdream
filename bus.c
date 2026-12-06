#include "bus.h"

static Bus_t this;

bool Bus_Init()
{
	memset(&this, 0, sizeof(Bus_t));
	if (!GPIO_Init() || !Timers_Init() || !Misc_Init() || !UART_Init() || !DMA_Init())   
		return (false);
	return (true);
}

void Bus_Cleanup() 
{
	if (this.romBuffer)
		free(this.romBuffer);
	if (this.sysRomBuffer)
		free(this.sysRomBuffer);
	DMA_Cleanup();
	UART_Cleanup();
	Misc_Cleanup();
	Timers_Cleanup();
	GPIO_Cleanup();
}

void Bus_SaveState(GuardarEstado write)
{
    write(&this, sizeof(Bus_t));
}

bool Bus_LoadState(CargarEstado read)
{
    uint16_t* romBuffer = this.romBuffer;
    uint16_t* sysRomBuffer = this.sysRomBuffer;
    if (!read(&this, sizeof(Bus_t)))
        return (false);
    this.romBuffer = romBuffer;
    this.sysRomBuffer = sysRomBuffer;
    return (true);
}

void Bus_Reset() 
{
	GPIO_Reset();
	Timers_Reset();
	Misc_Reset();
	UART_Reset();
	DMA_Reset();
}

void Bus_LoadROM(const char* filePath)
{
	FILE* file = fopen(filePath, "rb");
	if (!file)
		return;
	fseek(file, 0, SEEK_END);
	this.romSize = ftell(file);
	fseek(file, 0, SEEK_SET);
	if (this.romSize > BUS_SIZE*sizeof(uint16_t))
		this.romSize = BUS_SIZE*sizeof(uint16_t);
	if (this.romBuffer)
		free(this.romBuffer);
	this.romBuffer = malloc(BUS_SIZE*sizeof(uint16_t));
	fread(this.romBuffer, this.romSize, sizeof(uint8_t), file);
	fclose(file);
}

void Bus_LoadSysRom(const char* filePath)
{
	FILE* file = fopen(filePath, "rb");
	if (!file)
		return;
	fseek(file, 0, SEEK_END);
	this.sysRomSize = ftell(file);
	fseek(file, 0, SEEK_SET);
	if (this.sysRomBuffer)
		free(this.sysRomBuffer);
	this.sysRomBuffer = malloc(this.sysRomSize);
	fread(this.sysRomBuffer, this.sysRomSize, sizeof(uint16_t), file);
	fclose(file);
}

void Bus_Update(int32_t cycles)
{
	Timers_Update(cycles);
	Misc_Update(cycles);
	UART_Update(cycles);
}

uint16_t Bus_Load(uint32_t addr)
{
	if (addr < RAM_START+RAM_SIZE)
		return (this.ram[addr - RAM_START]);
	else if (addr < PPU_START+PPU_SIZE)
		return (PPU_Read(addr));
	else if (addr < SPU_START+SPU_SIZE)
		return (SPU_Read(addr));
	else if (addr < 0x3d00)
		return (0x0000);
	else if (addr < IO_START+IO_SIZE+DMA_SIZE)
	{
		if (addr >= GPIO_START && addr < GPIO_START+GPIO_SIZE)
			return (GPIO_Read(addr));
		else if (addr >= TIMERS_START && addr < TIMERS_START+TIMERS_SIZE)
			return (Timers_Read(addr));
		else if (addr >= MISC_START && addr < MISC_START+MISC_SIZE)
			return (Misc_Read(addr));
		else if (addr >= UART_START && addr < UART_START+UART_SIZE)
			return (UART_Read(addr));
		else if (addr >= DMA_START && addr < DMA_START+DMA_SIZE)
			return (DMA_Read(addr));
		return (0x0000);
	}
	else if (addr < 0x4000)
		return (0x0000);
	if ((this.romDecodeMode & 2) && this.sysRomBuffer && (addr >= SYSROM_START) && (addr < BUS_SIZE))
		return (this.sysRomBuffer[addr - SYSROM_START]);
	if (this.romBuffer && (addr < BUS_SIZE))
		return this.romBuffer[addr];
	return (0x0000);
}

void Bus_Store(uint32_t addr, uint16_t data) 
{
	if ((addr & 0xffff) < 0x4000)
		addr &= 0x3fff;
	if (addr < RAM_START+RAM_SIZE) 
	{
		this.ram[addr - RAM_START] = data;
		return;
	}
	else if (addr < PPU_START+PPU_SIZE) 
	{
		PPU_Write(addr, data);
		return;
	}
	else if (addr < SPU_START+SPU_SIZE) 
	{
		SPU_Write(addr, data);
		return;
	}
	else if (addr < 0x3d00)
		return;
	else if (addr < IO_START+IO_SIZE+DMA_SIZE) 
	{
		if (addr >= GPIO_START && addr < GPIO_START+GPIO_SIZE)
		{
			GPIO_Write(addr, data);
			return;
		}
		else if (addr >= TIMERS_START && addr < TIMERS_START+TIMERS_SIZE) 
		{
			Timers_Write(addr, data);
			return;
		}
		else if (addr >= MISC_START && addr < MISC_START+MISC_SIZE) 
		{
			Misc_Write(addr, data);
			return;
		}
		else if (addr >= UART_START && addr < UART_START+UART_SIZE) 
		{
			UART_Write(addr, data);
			return;
		}
		else if (addr >= DMA_START && addr < DMA_START+DMA_SIZE) 
		{
			DMA_Write(addr, data);
			return;
		}
		return;
	}
	else if (addr < 0x4000)
		return;
}

uint16_t Bus_GetChipSelectMode()
{
	return (this.chipSelectMode);
}

void Bus_SetChipSelectMode(uint16_t mode) 
{
	this.chipSelectMode = mode;
}

uint16_t Bus_GetRamDecode() 
{
	return (this.ramDecodeMode);
}

void Bus_SetRamDecode(uint16_t data) 
{
	this.ramDecodeMode = data;
}

uint16_t Bus_GetRomDecode() 
{
	return (this.romDecodeMode);
}

void Bus_SetRomDecode(uint16_t data) 
{
	this.romDecodeMode = data;
}
