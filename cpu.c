#include "cpu_common.h"

/* 每个阶段通过 CPU 结构体中的暂存值传递数据。请补全以下六个阶段。 */
static int valid_reg(int r)
{
    return r >= RAX && r < RNONE;
}

static int invalid_ifun(int icode, int ifun)
{
    switch (icode) {
    case I_HALT:
    case I_NOP:
    case I_IRMOVQ:
    case I_RMMOVQ:
    case I_MRMOVQ:
    case I_CALL:
    case I_RET:
    case I_PUSHQ:
    case I_POPQ:
        return ifun != 0;
    case I_RRMOVQ:
    case I_JMP:
        return ifun < 0 || ifun > 6;
    case I_ALU:
        return ifun < 0 || ifun > 3;
    default:
        return 1;
    }
}

static int needs_reg_byte(int icode)
{
    switch (icode) {
    case I_RRMOVQ:
    case I_IRMOVQ:
    case I_RMMOVQ:
    case I_MRMOVQ:
    case I_ALU:
    case I_PUSHQ:
    case I_POPQ:
        return 1;
    default:
        return 0;
    }
}

static int needs_immediate(int icode)
{
    switch (icode) {
    case I_IRMOVQ:
    case I_RMMOVQ:
    case I_MRMOVQ:
    case I_JMP:
    case I_CALL:
        return 1;
    default:
        return 0;
    }
}

void fetch(CPU *cpu)
{
    uint64_t byte0 = read_mem(cpu, cpu->pc, 1);
    if (cpu->stat != AOK) return;
    cpu->icode = (int)(byte0 >> 4);
    cpu->ifun = (int)(byte0 & 15);
    cpu->rA = RNONE;
    cpu->rB = RNONE;
    cpu->valC = 0;
    cpu->valP = cpu->pc;

    if (invalid_ifun(cpu->icode, cpu->ifun)) {
        cpu->stat = INS;
        return;
    }
    if (cpu->icode == I_HALT) {
        cpu->valP = cpu->pc + 1;
        cpu->stat = HLT;
        return;
    }

    unsigned next = 1;
    if (needs_reg_byte(cpu->icode)) {
        uint64_t byte1 = read_mem(cpu, cpu->pc + next, 1);
        if (cpu->stat != AOK) return;
        cpu->rA = (int)(byte1 >> 4);
        cpu->rB = (int)(byte1 & 15);
        next += 1;
    }

    if (cpu->icode == I_RRMOVQ || cpu->icode == I_ALU) {
        if (!valid_reg(cpu->rA) || !valid_reg(cpu->rB)) {
            cpu->stat = INS;
            return;
        }
    } else if (cpu->icode == I_IRMOVQ) {
        if (cpu->rA != RNONE || !valid_reg(cpu->rB)) {
            cpu->stat = INS;
            return;
        }
    } else if (cpu->icode == I_RMMOVQ || cpu->icode == I_MRMOVQ) {
        if (!valid_reg(cpu->rA) || !valid_reg(cpu->rB)) {
            cpu->stat = INS;
            return;
        }
    } else if (cpu->icode == I_PUSHQ || cpu->icode == I_POPQ) {
        if (!valid_reg(cpu->rA) || cpu->rB != RNONE) {
            cpu->stat = INS;
            return;
        }
    }

    if (needs_immediate(cpu->icode)) {
        cpu->valC = read_mem(cpu, cpu->pc + next, 8);
        if (cpu->stat != AOK) return;
        next += 8;
    }
    cpu->valP = cpu->pc + next;
}

void decode(CPU *cpu)
{
    int srcA = RNONE;
    int srcB = RNONE;

    switch (cpu->icode) {
    case I_RRMOVQ:
        srcA = cpu->rA;
        break;
    case I_RMMOVQ:
        srcA = cpu->rA;
        srcB = cpu->rB;
        break;
    case I_MRMOVQ:
        srcB = cpu->rB;
        break;
    case I_ALU:
        srcA = cpu->rA;
        srcB = cpu->rB;
        break;
    case I_CALL:
        srcB = RSP;
        break;
    case I_RET:
    case I_POPQ:
        srcA = RSP;
        srcB = RSP;
        break;
    case I_PUSHQ:
        srcA = cpu->rA;
        srcB = RSP;
        break;
    default:
        break;
    }

    cpu->valA = srcA == RNONE ? 0 : cpu->reg[srcA];
    cpu->valB = srcB == RNONE ? 0 : cpu->reg[srcB];
}

void execute(CPU *cpu)
{
    cpu->valE = 0;
    cpu->cnd = 0;

    switch (cpu->icode) {
    case I_IRMOVQ:
        cpu->valE = cpu->valC;
        break;
    case I_RRMOVQ:
        cpu->valE = cpu->valA;
        cpu->cnd = check_cond(cpu, cpu->ifun);
        break;
    case I_RMMOVQ:
    case I_MRMOVQ:
        cpu->valE = cpu->valB + cpu->valC;
        break;
    case I_ALU: {
        uint64_t a = cpu->valA;
        uint64_t b = cpu->valB;
        uint64_t r;
        switch (cpu->ifun) {
        case 0:
            r = b + a;
            cpu->of = (((int64_t)a < 0) == ((int64_t)b < 0))
                && (((int64_t)r < 0) != ((int64_t)b < 0));
            break;
        case 1:
            r = b - a;
            cpu->of = (((int64_t)a < 0) != ((int64_t)b < 0))
                && (((int64_t)r < 0) != ((int64_t)b < 0));
            break;
        case 2:
            r = b & a;
            cpu->of = 0;
            break;
        default:
            r = b ^ a;
            cpu->of = 0;
            break;
        }
        cpu->valE = r;
        cpu->zf = r == 0;
        cpu->sf = (int64_t)r < 0;
        break;
    }
    case I_JMP:
        cpu->cnd = check_cond(cpu, cpu->ifun);
        break;
    case I_CALL:
    case I_PUSHQ:
        cpu->valE = cpu->valB - 8;
        break;
    case I_RET:
    case I_POPQ:
        cpu->valE = cpu->valB + 8;
        break;
    default:
        break;
    }
}

void memory_stage(CPU *cpu)
{
    cpu->valM = 0;

    switch (cpu->icode) {
    case I_RMMOVQ:
    case I_PUSHQ:
        write_mem(cpu, cpu->valE, 8, cpu->valA);
        break;
    case I_CALL:
        write_mem(cpu, cpu->valE, 8, cpu->valP);
        break;
    case I_MRMOVQ:
        cpu->valM = read_mem(cpu, cpu->valE, 8);
        break;
    case I_RET:
    case I_POPQ:
        cpu->valM = read_mem(cpu, cpu->valA, 8);
        break;
    default:
        break;
    }
}

void write_back(CPU *cpu)
{
    int dstE = RNONE;
    int dstM = RNONE;

    switch (cpu->icode) {
    case I_RRMOVQ:
        dstE = cpu->rB;
        break;
    case I_IRMOVQ:
        dstE = cpu->rB;
        break;
    case I_MRMOVQ:
        dstM = cpu->rA;
        break;
    case I_ALU:
        dstE = cpu->rB;
        break;
    case I_CALL:
    case I_RET:
    case I_PUSHQ:
        dstE = RSP;
        break;
    case I_POPQ:
        dstE = RSP;
        dstM = cpu->rA;
        break;
    default:
        break;
    }

    if (cpu->icode == I_RRMOVQ && !cpu->cnd) return;
    if (dstE != RNONE) cpu->reg[dstE] = cpu->valE;
    if (dstM != RNONE) cpu->reg[dstM] = cpu->valM;
}

void update_pc(CPU *cpu)
{
    switch (cpu->icode) {
    case I_CALL:
        cpu->pc = cpu->valC;
        break;
    case I_JMP:
        cpu->pc = cpu->cnd ? cpu->valC : cpu->valP;
        break;
    case I_RET:
        cpu->pc = cpu->valM;
        break;
    default:
        cpu->pc = cpu->valP;
        break;
    }
}
