#include "cpu.h"

static CPU_t this;

static const char* regNames[] =
{
    "sp",
    "r1", "r2", "r3", "r4",
    "bp", "sr", "pc"
};

static Func_t CPU_OperationFunctions[4][16] =
{
    {
        CPU_OpADD, CPU_OpADC, CPU_OpSUB, CPU_OpSBC,
        CPU_OpCMP, CPU_OpBAD, CPU_OpNEG, CPU_OpBAD,
        CPU_OpXOR, CPU_OpLD, CPU_OpOR, CPU_OpAND,
        CPU_OpTST, CPU_OpSTR, CPU_OpBAD, CPU_OpSPC
    },
    {
        CPU_OpJCC, CPU_OpJCS, CPU_OpJSC, CPU_OpJSS,
        CPU_OpJNE, CPU_OpJE, CPU_OpJPL, CPU_OpJMI,
        CPU_OpJBE, CPU_OpJA, CPU_OpJLE, CPU_OpJG,
        CPU_OpJVC, CPU_OpJVS, CPU_OpJMP, CPU_OpSPC
    },
    {
        CPU_OpBAD, CPU_OpBAD, CPU_OpBAD, CPU_OpBAD,
        CPU_OpBAD, CPU_OpBAD, CPU_OpBAD, CPU_OpBAD,
        CPU_OpBAD, CPU_OpPOP, CPU_OpBAD, CPU_OpBAD,
        CPU_OpBAD, CPU_OpPSH, CPU_OpBAD, CPU_OpSPC
    },
    {
        CPU_OpADD, CPU_OpADC, CPU_OpSUB, CPU_OpSBC,
        CPU_OpCMP, CPU_OpBAD, CPU_OpNEG, CPU_OpBAD,
        CPU_OpXOR, CPU_OpLD, CPU_OpOR, CPU_OpAND,
        CPU_OpTST, CPU_OpSTR, CPU_OpBAD, CPU_OpSPC
    }
};

static Func_t SpecialFunctions[] =
{
    CPU_OpMULU, CPU_OpCALL, CPU_OpJMPF, CPU_OpBAD,
    CPU_OpMULS, CPU_OpMISC, CPU_OpBAD, CPU_OpBAD
};

static Func_t CPU_OperandFunctions[] =
{
    CPU_AddrBPImm6, CPU_AddrImm6, CPU_AddrUnknown, CPU_AddrIndirect,
    CPU_AddrExtended, CPU_AddrShift, CPU_AddrRotate, CPU_AddrImm6Addr
};

static Func_t CPU_OperandFunctionsEx[] =
{
    CPU_AddrExRb, CPU_AddrExImm16, CPU_AddrExImm16Addr, CPU_AddrExImm16AddrReverse,
    CPU_AddrExASR, CPU_AddrExASR, CPU_AddrExASR, CPU_AddrExASR
};

bool CPU_Init()
{
    memset(&this, 0, sizeof(CPU_t));
    return (true);
}

void CPU_Cleanup() {}

void CPU_SaveState(GuardarEstado write)
{
    write(&this, sizeof(CPU_t));
}

bool CPU_LoadState(CargarEstado read)
{
    return (read(&this, sizeof(CPU_t)));
}

void CPU_Reset()
{
    memset(&this, 0, sizeof(CPU_t));
    this.fiqSource = FIQSRC_NONE;
    this.pc = Bus_Load(0xfff7);
}

bool print = false;

int32_t CPU_Tick()
{
    this.cycles = 0;
    this.ins.raw = CPU_FetchNext();
    uint8_t type = ((this.ins.op1 == 2) << 1) | (this.ins.opA == 7 && this.ins.op1 < 2);
    CPU_OperationFunctions[type][this.ins.op0]();
    if (this.irqPending)
        CPU_TestIRQ();
    if (this.cycles < 1)
        this.cycles = 1;
    return (this.cycles);
}

void CPU_OpADD()
{
    this.opr1 = this.r[this.ins.opA];
    CPU_OperandFunctions[this.ins.op1]();
    this.result = this.opr1 + this.opr2;
    if (this.ins.opA != 7)
    {
        this.sr.n = ((this.result & 0x8000) != 0);
        this.sr.z = ((this.result & 0xffff) == 0);
        this.sr.s = ((this.result >> 16) & 1) != (((this.opr1 ^ this.opr2) >> 15) & 1);
        this.sr.c = (this.result > 0xffff);
    }
    if (this.ins.op1 == 0x4 && this.ins.opN == 0x3)
    {
        Bus_Store(this.aluAddr, this.result & 0xffff);
        return;
    }
    this.r[this.ins.opA] = this.result & 0xffff;
}

void CPU_OpADC()
{
    this.opr1 = this.r[this.ins.opA];
    CPU_OperandFunctions[this.ins.op1]();
    this.result = this.opr1 + this.opr2 + this.sr.c;
    if (this.ins.opA != 7)
    {
        this.sr.n = ((this.result & 0x8000) != 0);
        this.sr.z = ((this.result & 0xffff) == 0);
        this.sr.s = ((this.result >> 16) & 1) != (((this.opr1 ^ this.opr2) >> 15) & 1);
        this.sr.c = (this.result > 0xffff);
    }
    if (this.ins.op1 == 0x4 && this.ins.opN == 0x3)
    {
        Bus_Store(this.aluAddr, this.result & 0xffff);
        return;
    }
    this.r[this.ins.opA] = this.result & 0xffff;
}

void CPU_OpSUB()
{
    this.opr1 = this.r[this.ins.opA];
    CPU_OperandFunctions[this.ins.op1]();
    this.result = this.opr1 + (~this.opr2 & 0xffff) + 1;
    if (this.ins.opA != 7)
    {
        this.sr.n = ((this.result & 0x8000) != 0);
        this.sr.z = ((this.result & 0xffff) == 0);
        this.sr.s = ((this.result >> 16) & 1) != (((this.opr1 ^ ~this.opr2) >> 15) & 1);
        this.sr.c = (this.result > 0xffff);
    }
    if (this.ins.op1 == 0x4 && this.ins.opN == 0x3)
    {
        Bus_Store(this.aluAddr, this.result & 0xffff);
        return;
    }
    this.r[this.ins.opA] = this.result & 0xffff;
}

void CPU_OpSBC()
{
    this.opr1 = this.r[this.ins.opA];
    CPU_OperandFunctions[this.ins.op1]();
    this.result = this.opr1 + (~this.opr2 & 0xffff) + this.sr.c;
    if (this.ins.opA != 7)
    {
        this.sr.n = ((this.result & 0x8000) != 0);
        this.sr.z = ((this.result & 0xffff) == 0);
        this.sr.s = ((this.result >> 16) & 1) != (((this.opr1 ^ ~this.opr2) >> 15) & 1);
        this.sr.c = (this.result > 0xffff);
    }
    if (this.ins.op1 == 0x4 && this.ins.opN == 0x3)
    {
        Bus_Store(this.aluAddr, this.result & 0xffff);
        return;
    }
    this.r[this.ins.opA] = this.result & 0xffff;
}

void CPU_OpCMP()
{
    this.opr1 = this.r[this.ins.opA];
    CPU_OperandFunctions[this.ins.op1]();
    this.result = this.opr1 + (~this.opr2 & 0xffff) + 1;
    if (this.ins.opA != 7)
    {
        this.sr.n = ((this.result & 0x8000) != 0);
        this.sr.z = ((this.result & 0xffff) == 0);
        this.sr.s = ((this.result >> 16) & 1) != (((this.opr1 ^ ~this.opr2) >> 15) & 1);
        this.sr.c = (this.result > 0xffff);
    }
}

void CPU_OpNEG()
{
    this.opr1 = this.r[this.ins.opA];
    CPU_OperandFunctions[this.ins.op1]();
    this.result = -this.opr2;
    if (this.ins.opA != 7)
    {
        this.sr.n = ((this.result & 0x8000) != 0);
        this.sr.z = ((this.result & 0xffff) == 0);
    }
    if (this.ins.op1 == 0x4 && this.ins.opN == 0x3)
    {
        Bus_Store(this.aluAddr, this.result & 0xffff);
        return;
    }
    this.r[this.ins.opA] = this.result & 0xffff;
}

void CPU_OpXOR()
{
    this.opr1 = this.r[this.ins.opA];
    CPU_OperandFunctions[this.ins.op1]();
    this.result = this.opr1 ^ this.opr2;
    if (this.ins.opA != 7)
    {
        this.sr.n = ((this.result & 0x8000) != 0);
        this.sr.z = ((this.result & 0xffff) == 0);
    }
    if (this.ins.op1 == 0x4 && this.ins.opN == 0x3)
    {
        Bus_Store(this.aluAddr, this.result & 0xffff);
        return;
    }
    this.r[this.ins.opA] = this.result & 0xffff;
}

void CPU_OpLD()
{
    this.opr1 = this.r[this.ins.opA];
    CPU_OperandFunctions[this.ins.op1]();
    this.result = this.opr2;
    if (this.ins.opA != 7)
    {
        this.sr.n = ((this.result & 0x8000) != 0);
        this.sr.z = ((this.result & 0xffff) == 0);
    }
    if (this.ins.op1 == 0x4 && this.ins.opN == 0x3)
    {
        Bus_Store(this.aluAddr, this.result & 0xffff);
        return;
    }
    this.r[this.ins.opA] = this.result & 0xffff;
}

void CPU_OpOR()
{
    this.opr1 = this.r[this.ins.opA];
    CPU_OperandFunctions[this.ins.op1]();
    this.result = this.opr1 | this.opr2;
    if (this.ins.opA != 7)
    {
        this.sr.n = ((this.result & 0x8000) != 0);
        this.sr.z = ((this.result & 0xffff) == 0);
    }
    if (this.ins.op1 == 0x4 && this.ins.opN == 0x3)
    {
        Bus_Store(this.aluAddr, this.result & 0xffff);
        return;
    }
    this.r[this.ins.opA] = this.result & 0xffff;
}

void CPU_OpAND()
{
    this.opr1 = this.r[this.ins.opA];
    CPU_OperandFunctions[this.ins.op1]();
    this.result = this.opr1 & this.opr2;
    if (this.ins.opA != 7)
    {
        this.sr.n = ((this.result & 0x8000) != 0);
        this.sr.z = ((this.result & 0xffff) == 0);
    }
    if (this.ins.op1 == 0x4 && this.ins.opN == 0x3)
    {
        Bus_Store(this.aluAddr, this.result & 0xffff);
        return;
    }
    this.r[this.ins.opA] = this.result & 0xffff;
}

void CPU_OpTST()
{
    this.opr1 = this.r[this.ins.opA];
    CPU_OperandFunctions[this.ins.op1]();
    this.result = this.opr1 & this.opr2;
    if (this.ins.opA != 7)
    {
        this.sr.n = ((this.result & 0x8000) != 0);
        this.sr.z = ((this.result & 0xffff) == 0);
    }
}

void CPU_OpSTR()
{
    this.opr1 = this.r[this.ins.opA];
    CPU_OperandFunctions[this.ins.op1]();
    Bus_Store(this.aluAddr, this.opr1);
}

void CPU_OpSPC()
{
    SpecialFunctions[this.ins.op1]();
}

void CPU_OpMULU()
{
    uint16_t a = this.r[this.ins.opA];
    uint16_t b = this.r[this.ins.opB];
    uint32_t result = a * b;
    if (this.r[this.ins.opB] & 0x8000)
        result -= (this.r[this.ins.opA] << 16);
    this.r3 = result & 0xffff;
    this.r4 = result >> 16;
    this.cycles += 12;
}

void CPU_OpMULS()
{
    uint16_t a = this.r[this.ins.opA];
    int16_t b = this.r[this.ins.opB];
    uint32_t result = a * b;
    if (this.r[this.ins.opB] & 0x8000)
        result -= (this.r[this.ins.opA] << 16);
    if (this.r[this.ins.opA] & 0x8000)
        result -= (this.r[this.ins.opB] << 16);
    this.r3 = result & 0xffff;
    this.r4 = result >> 16;
    this.cycles += 12;
}

void CPU_OpCALL()
{
    uint16_t lowerPC = CPU_FetchNext();
    CPU_Push(this.pc, 0);
    CPU_Push(this.sr.raw, 0);
    CPU_SetCSPC((this.ins.imm << 16) | lowerPC);
    this.cycles += 9;
}

void CPU_OpJMPF()
{
    CPU_SetCSPC((this.ins.imm << 16) | CPU_FetchNext());
    this.cycles += 5;
}

void CPU_OpMISC()
{
    switch (this.ins.imm)
    {
        case 0x00:
            this.irqEnabled = false;
            this.fiqEnabled = false;
            break;
        case 0x01:
            this.irqEnabled = true;
            this.fiqEnabled = false;
            break;
        case 0x03:
            this.irqEnabled = true;
            this.fiqEnabled = true;
            break;
        case 0x04:
            this.firMov = true;
            break;
        case 0x05:
            this.firMov = false;
            break;
        case 0x08:
            this.irqEnabled = false;
            break;
        case 0x09:
            this.irqEnabled = true;
            break;
        case 0x0c:
            this.fiqEnabled = false;
            break;
        case 0x0e:
            this.fiqEnabled = true;
            break;
        case 0x25:
            break;
    }
    this.cycles += 2;
}

void CPU_OpJCC()
{
    this.cycles += 2;
    if (!this.sr.c)
        CPU_Branch();
}

void CPU_OpJCS()
{
    this.cycles += 2;
    if (this.sr.c)
        CPU_Branch();
}

void CPU_OpJSC()
{
    this.cycles += 2;
    if (!this.sr.s)
        CPU_Branch();
}

void CPU_OpJSS()
{
    this.cycles += 2;
    if (this.sr.s)
        CPU_Branch();
}

void CPU_OpJNE()
{
    this.cycles += 2;
    if (!this.sr.z)
        CPU_Branch();
}

void CPU_OpJE()
{
    this.cycles += 2;
    if (this.sr.z)
        CPU_Branch();
}

void CPU_OpJPL()
{
    this.cycles += 2;
    if (!this.sr.n)
        CPU_Branch();
}

void CPU_OpJMI()
{
    this.cycles += 2;
    if (this.sr.n)
        CPU_Branch();
}

void CPU_OpJBE()
{
    this.cycles += 2;
    if ((!this.sr.z && !this.sr.c) || this.sr.z)
        CPU_Branch();
}

void CPU_OpJA()
{
    this.cycles += 2;
    if (!this.sr.z && this.sr.c)
        CPU_Branch();
}

void CPU_OpJLE()
{
    this.cycles += 2;
    if (this.sr.z || this.sr.s)
        CPU_Branch();
}

void CPU_OpJG()
{
    this.cycles += 2;
    if (!(this.sr.z || this.sr.s))
        CPU_Branch();
}

void CPU_OpJVC()
{
    this.cycles += 2;
    if (this.sr.n == this.sr.s)
        CPU_Branch();
}

void CPU_OpJVS()
{
    this.cycles += 2;
    if (this.sr.n != this.sr.s)
        CPU_Branch();
}

void CPU_OpJMP()
{
    this.cycles += 2;
    CPU_Branch();
}

void CPU_OpPOP()
{
    if (this.ins.raw == 0x9a98)
    {
        this.sr.raw = CPU_Pop(0);
        this.pc = CPU_Pop(0);
        if (this.fiqActive)
        {
            this.sbBanked[2] = this.sb;
            this.sb = this.sbBanked[this.irqActive];
            this.fiqActive = false;
        }
        else if (this.irqActive)
        {
            this.sbBanked[1] = this.sb;
            this.sb = this.sbBanked[0];
            this.irqActive = false;
        }
        this.irqPending = true;
        this.cycles += 8;
    }
    else
    {
        uint8_t n = this.ins.opN;
        uint8_t a = this.ins.opA;
        while (n--)
            this.r[++a] = CPU_Pop(this.ins.opB);
        this.cycles += 2 * this.ins.opN + 4;
    }
}

void CPU_OpPSH()
{
    uint8_t n = this.ins.opN;
    uint8_t a = this.ins.opA;
    while (n--)
        CPU_Push(this.r[a--], this.ins.opB);
    this.cycles += 2 * this.ins.opN + 4;
}

void CPU_OpBAD()
{
	exit(25);
}

void CPU_AddrBPImm6()
{
    this.aluAddr = (this.bp + this.ins.imm) & 0xffff;
    if (this.ins.op0 != 0xd)
        this.opr2 = Bus_Load(this.aluAddr);
    this.cycles += 6;
}

void CPU_AddrImm6()
{
    this.opr2 = this.ins.imm;
    this.cycles += 2;
}

void CPU_AddrUnknown()
{
    exit(25);
}

void CPU_AddrIndirect()
{
    switch (this.ins.opN)
    {
        case 0:
            this.aluAddr = this.r[this.ins.opB];
            if (this.ins.op0 != 0xd)
                this.opr2 = Bus_Load(this.aluAddr);
            break;
        case 1:
            this.aluAddr = this.r[this.ins.opB];
            if (this.ins.op0 != 0xd)
                this.opr2 = Bus_Load(this.aluAddr);
            this.r[this.ins.opB]--;
            break;
        case 2:
            this.aluAddr = this.r[this.ins.opB];
            if (this.ins.op0 != 0xd)
                this.opr2 = Bus_Load(this.aluAddr);
            this.r[this.ins.opB]++;
            break;
        case 3:
            this.r[this.ins.opB]++;
            this.aluAddr = this.r[this.ins.opB];
            if (this.ins.op0 != 0xd)
                this.opr2 = Bus_Load(this.aluAddr);
            break;
        case 4:
            this.aluAddr = CPU_GetDS(this.ins.opB);
            if (this.ins.op0 != 0xd)
                this.opr2 = Bus_Load(this.aluAddr);
            break;
        case 5:
            this.aluAddr = CPU_GetDS(this.ins.opB);
            if (this.ins.op0 != 0xd)
                this.opr2 = Bus_Load(this.aluAddr);
            CPU_IncDS(this.ins.opB, -1);
            break;
        case 6:
            this.aluAddr = CPU_GetDS(this.ins.opB);
            if (this.ins.op0 != 0xd)
                this.opr2 = Bus_Load(this.aluAddr);
            CPU_IncDS(this.ins.opB, 1);
            break;
        case 7:
            CPU_IncDS(this.ins.opB, 1);
            this.aluAddr = CPU_GetDS(this.ins.opB);
            if (this.ins.op0 != 0xd)
                this.opr2 = Bus_Load(this.aluAddr);
            break;
    }
    this.cycles += (this.ins.opA == 7) ? 7 : 6;
}

void CPU_AddrExtended()
{
    CPU_OperandFunctionsEx[this.ins.opN]();
}

void CPU_AddrShift()
{
    if (this.ins.opN & 4)
    {
        uint32_t shift = ((this.r[this.ins.opB] << 4) | this.sb) >> (this.ins.opN - 3);
        this.sb = shift & 0xf;
        this.opr2 = (shift >> 4) & 0xffff;
    }
    else
    {
        uint32_t shift = ((this.sb << 16) | this.r[this.ins.opB]) << (this.ins.opN + 1);
        this.sb = (shift >> 16) & 0xf;
        this.opr2 = shift & 0xffff;
    }
    this.cycles += (this.ins.opA == 7) ? 5 : 3;
}

void CPU_AddrRotate()
{
    uint32_t shift = (((this.sb << 16) | this.r[this.ins.opB]) << 4) | this.sb;
    if (this.ins.opN & 4)
    {
        shift >>= (this.ins.opN - 3);
        this.sb = shift & 0xf;
    }
    else
    {
        shift <<= (this.ins.opN + 1);
        this.sb = (shift >> 20) & 0xf;
    }
    this.opr2 = (shift >> 4) & 0xffff;
    this.cycles += (this.ins.opA == 7) ? 6 : 5;
}

void CPU_AddrImm6Addr()
{
    this.aluAddr = this.ins.imm;
    this.opr2 = Bus_Load(this.aluAddr);
    this.cycles += (this.ins.opA == 7) ? 6 : 5;
}

void CPU_AddrExRb()
{
    this.opr2 = this.r[this.ins.opB];
    this.cycles += (this.ins.opA == 7) ? 5 : 3;
}

void CPU_AddrExImm16()
{
    this.opr1 = this.r[this.ins.opB];
    this.opr2 = CPU_FetchNext();
    this.cycles += (this.ins.opA == 7) ? 5 : 4;
}

void CPU_AddrExImm16Addr()
{
    this.aluAddr = CPU_FetchNext();
    this.opr1 = this.r[this.ins.opB];
    if (this.ins.op0 != 0xd)
        this.opr2 = Bus_Load(this.aluAddr);
    this.cycles += (this.ins.opA == 7) ? 8 : 7;
}

void CPU_AddrExImm16AddrReverse()
{
    this.aluAddr = CPU_FetchNext();
    this.opr1 = this.r[this.ins.opB];
    this.opr2 = this.r[this.ins.opA];
    this.cycles += (this.ins.opA == 7) ? 8 : 7;
}

void CPU_AddrExASR()
{
    uint32_t shift = (this.r[this.ins.opB] << 4) | this.sb;
    if (shift & 0x80000)
        shift |= 0xf00000;
    shift >>= (this.ins.opN - 3);
    this.sb = shift & 0xf;
    this.opr2 = (shift >> 4) & 0xffff;
    this.cycles += (this.ins.opA == 7) ? 5 : 3;
}

uint32_t CPU_GetCSPC()
{
    return ((this.sr.cs << 16) | this.pc);
}

void CPU_SetCSPC(uint32_t newPC)
{
    this.pc = newPC & 0xffff;
    this.sr.cs = (newPC >> 16) & 0x3f;
}

void CPU_IncCSPC(int8_t offset)
{
    uint32_t cspc = CPU_GetCSPC();
    cspc += offset;
    CPU_SetCSPC(cspc);
}

uint32_t CPU_GetDS(uint8_t index)
{
    return ((this.sr.ds << 16) | this.r[index]);
}

void CPU_SetDS(uint8_t index, uint32_t data)
{
    this.sr.ds = (data >> 16) & 0x3f;
    this.r[index] = data & 0xffff;
}

void CPU_IncDS(uint8_t index, int16_t offset)
{
    uint32_t ds = CPU_GetDS(index);
    ds += offset;
    CPU_SetDS(index, ds);
}

uint32_t CPU_GetDataSegment()
{
    return (this.sr.ds);
}

void CPU_SetDataSegment(uint32_t data)
{
    this.sr.ds = data & 0x3f;
}

uint16_t CPU_FetchNext()
{
    uint16_t data = Bus_Load(CPU_GetCSPC());
    CPU_IncCSPC(1);
    return (data);
}

void CPU_Branch()
{
    this.cycles += 2;
    if (this.ins.op1)
        CPU_IncCSPC(-this.ins.imm);
    else
        CPU_IncCSPC(this.ins.imm);
}

void CPU_Push(uint16_t data, uint8_t index)
{
    Bus_Store(this.r[index], data);
    this.r[index]--;
}

uint16_t CPU_Pop(uint8_t index)
{
    this.r[index]++;
    return (Bus_Load(this.r[index]));
}

void CPU_ActivatePendingIRQs()
{
    this.irqPending = true;
}

void CPU_TestIRQ()
{
    if (!this.irqEnabled || this.irqActive)
        return;
    uint16_t maskedIRQ = Misc_Read(0x3d21) & Misc_Read(0x3d22);
    uint16_t ppuMaskedIRQ = PPU_Read(0x2862) & PPU_Read(0x2863);
    uint16_t spuIRQ = SPU_GetIRQ();
    uint16_t spuChannelIRQ = SPU_GetChannelIRQ();
    if (!maskedIRQ && !ppuMaskedIRQ && !spuIRQ && !spuChannelIRQ)
    {
        this.irqPending = false;
        return;
    }
    if (this.fiq)
    {
        CPU_DoFIQ();
    }
    else if (ppuMaskedIRQ)
    {
        CPU_DoIRQ(0);
    }
    else if (spuChannelIRQ)
    {
        CPU_DoIRQ(1);
    }
    else if (maskedIRQ & 0x0c00)
    {
        CPU_DoIRQ(2);
    }
    else if (maskedIRQ & 0x6100)
    {
        CPU_DoIRQ(3);
    }
    else if (spuIRQ)
    {
        CPU_DoIRQ(4);
    }
    else if (maskedIRQ & 0x1200)
    {
        CPU_DoIRQ(5);
    }
    else if (maskedIRQ & 0x0070)
    {
        CPU_DoIRQ(6);
    }
    else if (maskedIRQ & 0x008b)
    {
        CPU_DoIRQ(7);
    }
}

void CPU_DoIRQ(uint8_t irqNum)
{
    if (this.irqActive || this.fiqActive || !this.irqEnabled)
        return;
    this.irqActive = true;
    this.sbBanked[0] = this.sb;
    CPU_Push(this.pc, 0);
    CPU_Push(this.sr.raw, 0);
    this.sb = this.sbBanked[1];
    this.pc = Bus_Load(0xfff8 + irqNum);
    this.sr.raw = 0;
}

void CPU_DoFIQ()
{
    if (this.fiqActive || !this.fiqEnabled)
        return;
    this.fiqActive = true;
    this.fiq = false;
    this.sbBanked[this.irqActive] = this.sb;
    CPU_Push(this.pc, 0);
    CPU_Push(this.sr.raw, 0);
    this.sb = this.sbBanked[2];
    this.pc = Bus_Load(0xfff6);
    this.sr.raw = 0;
}

void CPU_SetFIQSource(uint16_t fiqSource)
{
    this.fiqSource = fiqSource;
}

void CPU_TriggerFIQ(uint16_t fiqSource)
{
    if (this.fiqSource == fiqSource)
        this.fiq = true;
}

CPU_t CPU_GetCpu()
{
    return (this);
}
