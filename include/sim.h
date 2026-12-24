/* ==========================================================================
 * sim.h —— 计算机组成原理综合实验：
 *          RISC-V 子集指令模拟器 + 5 段流水线 + Cache 层次 一体化仿真器
 *
 * 设计分层：
 *   1) assembler.c  汇编器：文本 -> 机器码（RV32I 子集 + 少量伪指令）
 *   2) memory.c     主存：256 KiB 小端字节寻址
 *   3) cache.c      组相联 Cache：LRU 替换、写回 + 写分配、命中率/AMAT 统计
 *   4) isa.c        功能模拟：逐条执行，产生“动态指令流” trace
 *   5) pipeline.c   时序模拟：对 trace 建模 5 段流水线（转发/阻塞/冲刷）
 *   main.c          命令行入口与报表输出
 * ========================================================================== */
#ifndef SIM_H
#define SIM_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>

/* ------------------------------ 常量 ------------------------------ */
#define MEM_SIZE   (256u * 1024u)   /* 主存容量 256 KiB */
#define TEXT_BASE  0x0000u          /* 代码段起始地址 */
#define DATA_BASE  0x4000u          /* 数据段起始地址（.data 使用） */
#define MAX_CODE   8192             /* 最大指令字数 */
#define MAX_DATA   4096             /* .word 数据项上限 */
#define MAX_TRACE  65536            /* 动态指令流上限 */
#define MAX_CYCLES 4000000u         /* 时序模拟保护上限 */

/* --------------------------- 指令操作码 --------------------------- */
enum {
    O_ADD, O_SUB, O_SLL, O_SLT, O_SLTU, O_XOR, O_SRL, O_SRA, O_OR, O_AND,
    O_ADDI, O_SLTI, O_SLTIU, O_XORI, O_ORI, O_ANDI, O_SLLI, O_SRLI, O_SRAI,
    O_LB, O_LH, O_LW, O_LBU, O_LHU, O_SB, O_SH, O_SW,
    O_BEQ, O_BNE, O_BLT, O_BGE, O_BLTU, O_BGEU,
    O_LUI, O_AUIPC, O_JAL, O_JALR, O_MUL, O_DIV, O_REM,
    O_ECALL, O_ILLEGAL
};

typedef struct {
    uint32_t word;          /* 机器码 */
    uint32_t pc;            /* 本指令地址 */
    int      op;            /* 操作码（O_*） */
    int      rd, rs1, rs2;  /* 寄存器号 */
    int32_t  imm;           /* 立即数 / 偏移 */
    uint8_t  uses1, uses2;  /* 是否真正读取 rs1 / rs2 */
    uint8_t  writes;        /* 是否写 rd */
    uint8_t  is_load, is_store, is_branch, is_jump;
} dec_t;

int  isa_decode(uint32_t word, dec_t *d);
void isa_mnemonic(int op, char *buf, size_t n);

/* ------------------------------ 汇编器 ---------------------------- */
typedef struct { uint32_t addr, val; } dword_t;

typedef struct {
    uint32_t code[MAX_CODE];    /* 代码段（字） */
    uint32_t ncode;
    dword_t  data[MAX_DATA];    /* 数据段初始化项 */
    uint32_t ndata;
} program_t;

int asm_assemble_file(const char *path, program_t *p, char *err, size_t errsz);
int asm_assemble_text(const char *src,  program_t *p, char *err, size_t errsz);

/* ------------------------------ 主存 ------------------------------ */
uint8_t *mem_new(void);
void     mem_free(uint8_t *m);
uint32_t mem_read32(const uint8_t *m, uint32_t a);
uint16_t mem_read16(const uint8_t *m, uint32_t a);
uint8_t  mem_read8 (const uint8_t *m, uint32_t a);
void     mem_write32(uint8_t *m, uint32_t a, uint32_t v);
void     mem_write16(uint8_t *m, uint32_t a, uint16_t v);
void     mem_write8 (uint8_t *m, uint32_t a, uint8_t  v);
int      mem_load_program(uint8_t *m, const program_t *p);

/* ------------------------------ Cache ----------------------------- */
typedef struct {
    int      nsets;         /* 组数 */
    int      ways;          /* 每组行数（相联度） */
    int      bsize;         /* 块大小（字节） */
    int      bshift;        /* log2(bsize) */
    int      write_back;    /* 1 = 写回 + 写分配；0 = 写直达 + 不分配 */
    uint32_t *tag;          /* 行标记 tag[set*ways + way] */
    uint8_t  *valid;
    uint8_t  *dirty;
    uint64_t *age;          /* LRU 时间戳 */
    uint64_t  tick;         /* 全局时间戳 */
    /* 统计 */
    uint64_t accesses, hits, misses, writebacks;
} cache_t;

cache_t *cache_new(int nsets, int ways, int bsize, int write_back);
void     cache_free(cache_t *c);
/* 返回 0 = 命中，1 = 缺失 */
int      cache_access(cache_t *c, uint32_t addr, int is_write);
double   cache_hit_rate(const cache_t *c);
double   cache_amat(const cache_t *c, double hit_time, double miss_penalty);

/* ------------------------- 动态指令流 trace ----------------------- */
typedef struct {
    uint32_t pc;
    int      op;
    int      rd, rs1, rs2;
    int32_t  imm;
    uint32_t addr;          /* 访存地址 / 分支目标 */
    int32_t  val;           /* 写回值 */
    uint8_t  uses1, uses2, is_load, is_store, is_branch, is_jump, taken;
    char     text[40];      /* 反汇编文本 */
} trace_t;

typedef struct {
    int32_t x[32];          /* 通用寄存器（访存结果与最终状态） */
    double  f;              /* 保留 */
} arch_t;

/* 功能模拟：顺序执行，生成 trace；返回 0 成功 */
int isa_run_functional(const program_t *p, uint8_t *mem, arch_t *cpu,
                       trace_t *tr, int *ntr, uint32_t *ncycle_ideal);

/* ------------------------------ 流水线 ---------------------------- */
typedef struct {
    uint64_t n;             /* 动态指令数 */
    uint64_t cycles;        /* 实际周期数 */
    uint64_t ideal_cycles;  /* 无冒险流水周期 = n + 4 */
    uint64_t seq_cycles;    /* 顺序多周期基准 = 5n */
    uint64_t stall_loaduse; /* load-use 停顿周期 */
    uint64_t stall_branch;  /* 分支冲刷气泡周期 */
    uint64_t stall_icache;  /* 取指缺失停顿周期 */
    uint64_t stall_dcache;  /* 访存缺失停顿周期 */
    double   cpi;
    double   speedup;       /* 相对顺序多周期 */
    double   speedup_ideal; /* 理论加速上限 */
    double   throughput;    /* 每周期完成的指令数 */
    int     *enter;         /* n*5：进入 IF/ID/EX/MEM/WB 的周期号 */
} pipe_res_t;

int  pipe_run(const trace_t *tr, int n, cache_t *ic, cache_t *dc,
              int miss_penalty, pipe_res_t *res);
void pipe_free(pipe_res_t *res);
void pipe_print_diagram(const trace_t *tr, int n, const pipe_res_t *res, int max_rows);

#endif /* SIM_H */