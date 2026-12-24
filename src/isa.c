/* isa.c —— RV32I 子集译码 + 功能模拟（顺序执行，生成动态指令流 trace）
 *
 * 指令集覆盖（对应 408 真题常见考点）：
 *   R 型：add sub sll slt sltu xor srl sra or and mul div rem
 *   I 型：addi slti sltiu xori ori andi slli srli srai
 *   访存：lb lh lw lbu lhu  /  sb sh sw          （变址寻址 imm(rs1)）
 *   转移：beq bne blt bge bltu bgeu               （PC 相对寻址）
 *   跳转：jal jalr                                （PC 相对 / 寄存器间接）
 *   高位：lui auipc
 *   系统：ecall（本模拟器中作为停机指令）
 */
#include "sim.h"

static int32_t sext(uint32_t v, int bits)
{
    uint32_t mask = 1u << (bits - 1);
    v &= (bits == 32) ? 0xffffffffu : ((1u << bits) - 1u);
    return (int32_t)((v ^ mask) - mask);
}

void isa_mnemonic(int op, char *buf, size_t n)
{
    static const char *tbl[] = {
        "add","sub","sll","slt","sltu","xor","srl","sra","or","and",
        "addi","slti","sltiu","xori","ori","andi","slli","srli","srai",
        "lb","lh","lw","lbu","lhu","sb","sh","sw",
        "beq","bne","blt","bge","bltu","bgeu",
        "lui","auipc","jal","jalr","mul","div","rem",
        "ecall","illegal"
    };
    if (op < 0 || op > O_ILLEGAL) op = O_ILLEGAL;
    snprintf(buf, n, "%s", tbl[op]);
}

int isa_decode(uint32_t w, dec_t *d)
{
    uint32_t opcode = w & 0x7fu;
    uint32_t rd  = (w >> 7)  & 0x1fu;
    uint32_t f3  = (w >> 12) & 0x7u;
    uint32_t rs1 = (w >> 15) & 0x1fu;
    uint32_t rs2 = (w >> 20) & 0x1fu;
    uint32_t f7  = (w >> 25) & 0x7fu;
    uint32_t pc_in = d->pc;

    memset(d, 0, sizeof(*d));
    d->pc = pc_in;
    d->word = w;
    d->rd = (int)rd;
    d->rs1 = (int)rs1;
    d->rs2 = (int)rs2;
    d->op = O_ILLEGAL;

    switch (opcode) {
    case 0x33: {                                  /* OP：寄存器-寄存器 */
        d->uses1 = d->uses2 = 1;
        d->writes = 1;
        if (f7 == 0x00) {
            switch (f3) {
            case 0: d->op = O_ADD;  break;
            case 1: d->op = O_SLL;  break;
            case 2: d->op = O_SLT;  break;
            case 3: d->op = O_SLTU; break;
            case 4: d->op = O_XOR;  break;
            case 5: d->op = O_SRL;  break;
            case 6: d->op = O_OR;   break;
            case 7: d->op = O_AND;  break;
            }
        } else if (f7 == 0x20) {
            if      (f3 == 0) d->op = O_SUB;
            else if (f3 == 5) d->op = O_SRA;
        } else if (f7 == 0x01) {                  /* M 扩展 */
            if      (f3 == 0) d->op = O_MUL;
            else if (f3 == 4) d->op = O_DIV;
            else if (f3 == 6) d->op = O_REM;
        }
        break;
    }
    case 0x13: {                                  /* OP-IMM */
        d->uses1 = 1;
        d->writes = 1;
        d->imm = sext(w >> 20, 12);
        switch (f3) {
        case 0: d->op = O_ADDI;  break;
        case 2: d->op = O_SLTI;  break;
        case 3: d->op = O_SLTIU; break;
        case 4: d->op = O_XORI;  break;
        case 6: d->op = O_ORI;   break;
        case 7: d->op = O_ANDI;  break;
        case 1: d->op = O_SLLI; d->imm = (int32_t)(rs2 & 0x1fu); break;
        case 5:
            d->op = (f7 == 0x20) ? O_SRAI : O_SRLI;
            d->imm = (int32_t)(rs2 & 0x1fu);
            break;
        }
        break;
    }
    case 0x03: {                                  /* LOAD */
        d->uses1 = 1;
        d->writes = 1;
        d->is_load = 1;
        d->imm = sext(w >> 20, 12);
        switch (f3) {
        case 0: d->op = O_LB;  break;
        case 1: d->op = O_LH;  break;
        case 2: d->op = O_LW;  break;
        case 4: d->op = O_LBU; break;
        case 5: d->op = O_LHU; break;
        }
        break;
    }
    case 0x23: {                                  /* STORE */
        d->uses1 = d->uses2 = 1;
        d->is_store = 1;
        d->imm = sext((((w >> 25) & 0x7fu) << 5) | ((w >> 7) & 0x1fu), 12);
        switch (f3) {
        case 0: d->op = O_SB; break;
        case 1: d->op = O_SH; break;
        case 2: d->op = O_SW; break;
        }
        break;
    }
    case 0x63: {                                  /* BRANCH */
        uint32_t b = (((w >> 31) & 0x1u) << 12)
                   | (((w >> 7)  & 0x1u) << 11)
                   | (((w >> 25) & 0x3fu) << 5)
                   | (((w >> 8)  & 0xfu) << 1);
        d->uses1 = d->uses2 = 1;
        d->is_branch = 1;
        d->imm = sext(b, 13);
        switch (f3) {
        case 0: d->op = O_BEQ;  break;
        case 1: d->op = O_BNE;  break;
        case 4: d->op = O_BLT;  break;
        case 5: d->op = O_BGE;  break;
        case 6: d->op = O_BLTU; break;
        case 7: d->op = O_BGEU; break;
        }
        break;
    }
    case 0x37: d->op = O_LUI;  d->writes = 1; d->imm = (int32_t)(w & 0xfffff000u); break;
    case 0x17: d->op = O_AUIPC; d->writes = 1; d->imm = (int32_t)(w & 0xfffff000u); break;
    case 0x6f: {                                  /* JAL */
        uint32_t j = (((w >> 31) & 0x1u) << 20)
                   | (((w >> 12) & 0xffu) << 12)
                   | (((w >> 20) & 0x1u) << 11)
                   | (((w >> 21) & 0x3ffu) << 1);
        d->op = O_JAL;
        d->writes = 1;
        d->is_jump = 1;
        d->imm = sext(j, 21);
        break;
    }
    case 0x67:                                    /* JALR */
        d->op = O_JALR;
        d->uses1 = 1;
        d->writes = 1;
        d->is_jump = 1;
        d->imm = sext(w >> 20, 12);
        break;
    case 0x73: d->op = O_ECALL; break;
    default:   d->op = O_ILLEGAL; break;
    }

    if (d->op == O_ILLEGAL) return -1;
    return 0;
}

/* ---------------------- 反汇编文本（用于 trace 展示） ---------------------- */
static void fmt_text(const dec_t *d, char *buf, size_t n)
{
    char mn[16];
    isa_mnemonic(d->op, mn, sizeof(mn));

    if (d->op == O_ECALL) { snprintf(buf, n, "ecall"); return; }
    if (d->op == O_LUI || d->op == O_AUIPC) {
        snprintf(buf, n, "%s x%d, 0x%x", mn, d->rd, (uint32_t)d->imm);
        return;
    }
    if (d->op == O_JAL) {
        snprintf(buf, n, "%s x%d, %u", mn, d->rd, d->pc + (uint32_t)d->imm);
        return;
    }
    if (d->op == O_JALR) {
        snprintf(buf, n, "%s x%d, %d(x%d)", mn, d->rd, d->imm, d->rs1);
        return;
    }
    if (d->is_load) {
        snprintf(buf, n, "%s x%d, %d(x%d)", mn, d->rd, d->imm, d->rs1);
        return;
    }
    if (d->is_store) {
        snprintf(buf, n, "%s x%d, %d(x%d)", mn, d->rs2, d->imm, d->rs1);
        return;
    }
    if (d->is_branch) {
        snprintf(buf, n, "%s x%d, x%d, %u", mn, d->rs1, d->rs2, d->pc + (uint32_t)d->imm);
        return;
    }
    if (d->writes && d->uses1 && d->uses2)
        snprintf(buf, n, "%s x%d, x%d, x%d", mn, d->rd, d->rs1, d->rs2);
    else if (d->writes && d->uses1)
        snprintf(buf, n, "%s x%d, x%d, %d", mn, d->rd, d->rs1, d->imm);
    else if (d->writes)
        snprintf(buf, n, "%s x%d, %d", mn, d->rd, d->imm);
    else
        snprintf(buf, n, "%s", mn);
}

/* ---------------------------- 功能模拟 ---------------------------- */
int isa_run_functional(const program_t *p, uint8_t *mem, arch_t *cpu,
                       trace_t *tr, int *ntr, uint32_t *ncycle_ideal)
{
    uint32_t pc = TEXT_BASE;
    uint32_t code_end = TEXT_BASE + p->ncode * 4u;
    int n = 0;

    memset(cpu, 0, sizeof(*cpu));
    cpu->x[2] = (int32_t)(MEM_SIZE - 16);   /* sp 指向主存顶部，向下生长 */
    cpu->x[3] = (int32_t)DATA_BASE;         /* gp 指向数据段 */

    for (;;) {
        dec_t d;
        trace_t *t;

        if (pc >= code_end) break;                        /* 跑出代码段：停机 */
        if (n >= MAX_TRACE) break;

        d.pc = pc;
        d.word = mem_read32(mem, pc);
        if (isa_decode(d.word, &d) != 0) break;           /* 非法指令：停机 */

        t = &tr[n];
        memset(t, 0, sizeof(*t));
        t->pc = pc;
        t->op = d.op;
        t->rd = d.rd; t->rs1 = d.rs1; t->rs2 = d.rs2;
        t->imm = d.imm;
        t->uses1 = d.uses1; t->uses2 = d.uses2;
        t->is_load = d.is_load; t->is_store = d.is_store;
        t->is_branch = d.is_branch; t->is_jump = d.is_jump;
        fmt_text(&d, t->text, sizeof(t->text));

        if (d.op == O_ECALL) {                            /* 系统调用 = 停机 */
            n++;
            break;
        }

        /* ---- 计算阶段：EX ---- */
        switch (d.op) {
        case O_ADD:  t->val = (int32_t)((uint32_t)cpu->x[d.rs1] + (uint32_t)cpu->x[d.rs2]); break;
        case O_SUB:  t->val = (int32_t)((uint32_t)cpu->x[d.rs1] - (uint32_t)cpu->x[d.rs2]); break;
        case O_SLL:  t->val = (int32_t)((uint32_t)cpu->x[d.rs1] << (cpu->x[d.rs2] & 31)); break;
        case O_SRL:  t->val = (int32_t)((uint32_t)cpu->x[d.rs1] >> (cpu->x[d.rs2] & 31)); break;
        case O_SRA:  t->val = cpu->x[d.rs1] >> (cpu->x[d.rs2] & 31); break;
        case O_SLT:  t->val = (cpu->x[d.rs1] < cpu->x[d.rs2]) ? 1 : 0; break;
        case O_SLTU: t->val = ((uint32_t)cpu->x[d.rs1] < (uint32_t)cpu->x[d.rs2]) ? 1 : 0; break;
        case O_XOR:  t->val = cpu->x[d.rs1] ^ cpu->x[d.rs2]; break;
        case O_OR:   t->val = cpu->x[d.rs1] | cpu->x[d.rs2]; break;
        case O_AND:  t->val = cpu->x[d.rs1] & cpu->x[d.rs2]; break;
        case O_MUL:  t->val = (int32_t)((uint32_t)cpu->x[d.rs1] * (uint32_t)cpu->x[d.rs2]); break;
        case O_DIV:
            t->val = (cpu->x[d.rs2] == 0) ? -1
                     : (cpu->x[d.rs1] == (int32_t)0x80000000 && cpu->x[d.rs2] == -1)
                       ? (int32_t)0x80000000 : cpu->x[d.rs1] / cpu->x[d.rs2];
            break;
        case O_REM:
            t->val = (cpu->x[d.rs2] == 0) ? cpu->x[d.rs1]
                     : (cpu->x[d.rs1] == (int32_t)0x80000000 && cpu->x[d.rs2] == -1)
                       ? 0 : cpu->x[d.rs1] % cpu->x[d.rs2];
            break;
        case O_ADDI:  t->val = cpu->x[d.rs1] + d.imm; break;
        case O_SLTI:  t->val = (cpu->x[d.rs1] < d.imm) ? 1 : 0; break;
        case O_SLTIU: t->val = ((uint32_t)cpu->x[d.rs1] < (uint32_t)d.imm) ? 1 : 0; break;
        case O_XORI:  t->val = cpu->x[d.rs1] ^ d.imm; break;
        case O_ORI:   t->val = cpu->x[d.rs1] | d.imm; break;
        case O_ANDI:  t->val = cpu->x[d.rs1] & d.imm; break;
        case O_SLLI:  t->val = (int32_t)((uint32_t)cpu->x[d.rs1] << (d.imm & 31)); break;
        case O_SRLI:  t->val = (int32_t)((uint32_t)cpu->x[d.rs1] >> (d.imm & 31)); break;
        case O_SRAI:  t->val = cpu->x[d.rs1] >> (d.imm & 31); break;
        case O_LUI:   t->val = d.imm; break;
        case O_AUIPC: t->val = (int32_t)(pc + (uint32_t)d.imm); break;
        case O_JAL:   t->val = (int32_t)(pc + 4u); break;
        case O_JALR:  t->val = (int32_t)(pc + 4u); break;
        default:      t->val = 0; break;
        }

        /* ---- 访存阶段：MEM ---- */
        {
            uint32_t ea = (uint32_t)cpu->x[d.rs1] + (uint32_t)d.imm;
            switch (d.op) {
            case O_LB:  t->addr = ea; t->val = (int32_t)(int8_t) mem_read8(mem, ea);  break;
            case O_LBU: t->addr = ea; t->val = (int32_t)(uint8_t) mem_read8(mem, ea); break;
            case O_LH:  t->addr = ea; t->val = (int32_t)(int16_t) mem_read16(mem, ea); break;
            case O_LHU: t->addr = ea; t->val = (int32_t)(uint16_t) mem_read16(mem, ea); break;
            case O_LW:  t->addr = ea; t->val = (int32_t) mem_read32(mem, ea); break;
            case O_SB:  t->addr = ea; mem_write8 (mem, ea, (uint8_t) cpu->x[d.rs2]); break;
            case O_SH:  t->addr = ea; mem_write16(mem, ea, (uint16_t)cpu->x[d.rs2]); break;
            case O_SW:  t->addr = ea; mem_write32(mem, ea, (uint32_t)cpu->x[d.rs2]); break;
            default: break;
            }
        }

        /* ---- 写回 + 下一条 PC ---- */
        if (d.writes && d.rd != 0)
            cpu->x[d.rd] = t->val;

        if (d.is_branch) {
            uint32_t a = (uint32_t)cpu->x[d.rs1];
            uint32_t b = (uint32_t)cpu->x[d.rs2];
            int taken = 0;
            switch (d.op) {
            case O_BEQ:  taken = (a == b); break;
            case O_BNE:  taken = (a != b); break;
            case O_BLT:  taken = ((int32_t)a < (int32_t)b); break;
            case O_BGE:  taken = ((int32_t)a >= (int32_t)b); break;
            case O_BLTU: taken = (a < b); break;
            case O_BGEU: taken = (a >= b); break;
            }
            t->taken = (uint8_t)taken;
            t->addr = pc + (uint32_t)d.imm;
            t->val = 0;
            pc = taken ? t->addr : pc + 4u;
        } else if (d.op == O_JAL) {
            t->taken = 1;
            t->addr = pc + (uint32_t)d.imm;
            pc = t->addr;
        } else if (d.op == O_JALR) {
            uint32_t target = ((uint32_t)cpu->x[d.rs1] + (uint32_t)d.imm) & ~1u;
            t->taken = 1;
            t->addr = target;
            pc = target;
        } else {
            pc += 4u;
        }

        n++;
    }

    *ntr = n;
    if (ncycle_ideal) *ncycle_ideal = (uint32_t)n + 4u;
    return 0;
}