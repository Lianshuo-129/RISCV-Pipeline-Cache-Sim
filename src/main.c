/* main.c —— 命令行入口：汇编 -> 功能模拟 -> 流水线/Cache 时序模拟 -> 报表 */
#include "sim.h"

static void usage(const char *prog)
{
    printf("用法: %s <程序.s> [选项]\n", prog);
    printf("  --sets N       Cache 组数        (默认 64)\n");
    printf("  --ways N       Cache 相联度      (默认 4)\n");
    printf("  --block N      Cache 块大小/字节 (默认 16)\n");
    printf("  --penalty N    Cache 缺失代价/拍 (默认 10)\n");
    printf("  --no-cache     关闭 Cache（理想存储器）\n");
    printf("  --diagram [N]  打印流水线时空图，可限制显示前 N 条指令\n");
    printf("  --trace [N]    打印动态指令流\n");
    printf("  --help         显示本帮助\n");
}

static void print_regs(const arch_t *cpu)
{
    int i;
    static const char *abi[32] = {
        "zero","ra","sp","gp","tp","t0","t1","t2","s0","s1",
        "a0","a1","a2","a3","a4","a5","a6","a7",
        "s2","s3","s4","s5","s6","s7","s8","s9","s10","s11",
        "t3","t4","t5","t6"
    };
    for (i = 1; i < 32; i++) {
        if (cpu->x[i] != 0 || i == 10 || i == 11 || i == 12)
            printf("  x%-2d (%s) = %d\n", i, abi[i], cpu->x[i]);
    }
}

int main(int argc, char **argv)
{
    static program_t prog;
    const char *path = NULL;
    int sets = 64, ways = 4, block = 16, penalty = 10;
    int no_cache = 0, show_diagram = 0, diagram_rows = 20;
    int show_trace = 0, trace_rows = 200;
    int i, rc, ntr = 0;
    char err[256];
    uint8_t *mem;
    trace_t *tr;
    arch_t cpu;
    cache_t *ic, *dc;
    pipe_res_t pres;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--sets") == 0 && i + 1 < argc)        sets = atoi(argv[++i]);
        else if (strcmp(a, "--ways") == 0 && i + 1 < argc)   ways = atoi(argv[++i]);
        else if (strcmp(a, "--block") == 0 && i + 1 < argc)  block = atoi(argv[++i]);
        else if (strcmp(a, "--penalty") == 0 && i + 1 < argc) penalty = atoi(argv[++i]);
        else if (strcmp(a, "--no-cache") == 0)               no_cache = 1;
        else if (strcmp(a, "--diagram") == 0) {
            show_diagram = 1;
            if (i + 1 < argc && argv[i + 1][0] != '-') diagram_rows = atoi(argv[++i]);
        } else if (strcmp(a, "--trace") == 0) {
            show_trace = 1;
            if (i + 1 < argc && argv[i + 1][0] != '-') trace_rows = atoi(argv[++i]);
        } else if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            usage(argv[0]);
            return 0;
        } else if (a[0] == '-') {
            fprintf(stderr, "未知选项: %s\n", a);
            usage(argv[0]);
            return 2;
        } else {
            path = a;
        }
    }
    if (!path) { usage(argv[0]); return 2; }

    /* ---------------- 1. 汇编 ---------------- */
    if (asm_assemble_file(path, &prog, err, sizeof(err)) != 0) {
        fprintf(stderr, "汇编失败: %s\n", err);
        return 1;
    }

    mem = mem_new();
    tr  = (trace_t *)calloc(MAX_TRACE, sizeof(trace_t));
    if (!mem || !tr) { fprintf(stderr, "内存不足\n"); return 1; }
    if (mem_load_program(mem, &prog) != 0) {
        fprintf(stderr, "程序装载失败（代码/数据超出主存）\n");
        return 1;
    }

    printf("==================== RISC-V 流水线 + Cache 一体化模拟器 ====================\n");
    printf("程序文件: %s\n", path);
    printf("静态指令数: %u 条 (%u 字节)，数据初始化项: %u 个\n",
           prog.ncode, prog.ncode * 4u, prog.ndata);
    if (!no_cache) {
        printf("I/D-Cache 配置: %d 组 x %d 路 x %d 字节 = %d 字节, 缺失代价 %d 拍\n",
               sets, ways, block, sets * ways * block, penalty);
    } else {
        printf("I/D-Cache 配置: 已关闭（理想存储器，命中率 100%%，无缺失代价）\n");
    }

    /* ---------------- 2. 功能模拟 ---------------- */
    if (isa_run_functional(&prog, mem, &cpu, tr, &ntr, NULL) != 0 || ntr == 0) {
        fprintf(stderr, "功能模拟失败：没有执行任何指令\n");
        return 1;
    }

    printf("\n---------------- 功能模拟结果（体系结构状态） ----------------\n");
    printf("动态执行指令数 n = %d\n", ntr);
    printf("寄存器结果:\n");
    print_regs(&cpu);
    printf("数据段前 8 字:");
    for (i = 0; i < 8; i++)
        printf(" %u", mem_read32(mem, DATA_BASE + (uint32_t)i * 4u));
    printf("\n");

    if (show_trace) {
        int cnt = (trace_rows < ntr) ? trace_rows : ntr;
        printf("\n---------------- 动态指令流（前 %d 条） ----------------\n", cnt);
        printf("%-5s %-8s %s\n", "#", "PC", "指令");
        for (i = 0; i < cnt; i++)
            printf("%-5d 0x%04x  %s\n", i, tr[i].pc, tr[i].text);
        if (cnt < ntr) printf("... 共 %d 条\n", ntr);
    }

    /* ---------------- 3. 流水线 + Cache ---------------- */
    if (no_cache) {
        ic = dc = NULL;
    } else {
        ic = cache_new(sets, ways, block, 1);
        dc = cache_new(sets, ways, block, 1);
        if (!ic || !dc) { fprintf(stderr, "Cache 创建失败\n"); return 1; }
    }

    rc = pipe_run(tr, ntr, ic, dc, penalty, &pres);
    if (rc != 0) { fprintf(stderr, "时序模拟失败\n"); return 1; }

    printf("\n---------------- 流水线性能分析 ----------------\n");
    printf("理想流水线周期 (无冒险, n+4)   = %llu\n", (unsigned long long)pres.ideal_cycles);
    printf("顺序多周期基准周期 (5n)        = %llu\n", (unsigned long long)pres.seq_cycles);
    printf("实际流水线周期                 = %llu\n", (unsigned long long)pres.cycles);
    printf("CPI                            = %.4f\n", pres.cpi);
    printf("加速比 (相对顺序执行)          = %.4f\n", pres.speedup);
    printf("理论加速比上限 (5n/(n+4))      = %.4f\n", pres.speedup_ideal);
    printf("吞吐率 (每周期完成指令数)      = %.4f\n", pres.throughput);
    printf("load-use 停顿                  = %llu 拍\n", (unsigned long long)pres.stall_loaduse);
    printf("分支冲刷气泡                   = %llu 拍\n", (unsigned long long)pres.stall_branch);
    printf("I-Cache 停顿                   = %llu 拍\n", (unsigned long long)pres.stall_icache);
    printf("D-Cache 停顿                   = %llu 拍\n", (unsigned long long)pres.stall_dcache);

    printf("\n---------------- Cache 层次统计 ----------------\n");
    if (!no_cache) {
        printf("I-Cache 容量 = %d 字节 (%d 组 x %d 路 x %d 字节), 写回 + 写分配\n",
               sets * ways * block, sets, ways, block);
        printf("I-Cache: 访问 %llu 次, 命中 %llu 次, 缺失 %llu 次, 回写 %llu 次\n",
               (unsigned long long)ic->accesses, (unsigned long long)ic->hits,
               (unsigned long long)ic->misses, (unsigned long long)ic->writebacks);
        printf("I-Cache: 命中率 = %.2f%%, AMAT = %.3f 拍\n",
               cache_hit_rate(ic) * 100.0, cache_amat(ic, 1.0, (double)penalty));
        printf("D-Cache: 访问 %llu 次, 命中 %llu 次, 缺失 %llu 次, 回写 %llu 次\n",
               (unsigned long long)dc->accesses, (unsigned long long)dc->hits,
               (unsigned long long)dc->misses, (unsigned long long)dc->writebacks);
        printf("D-Cache: 命中率 = %.2f%%, AMAT = %.3f 拍\n",
               cache_hit_rate(dc) * 100.0, cache_amat(dc, 1.0, (double)penalty));
    } else {
        printf("Cache 已关闭：理想存储器，无缺失代价\n");
    }

    if (show_diagram)
        pipe_print_diagram(tr, ntr, &pres, diagram_rows);

    printf("\n[完成] 模拟结束\n");

    pipe_free(&pres);
    cache_free(ic);
    cache_free(dc);
    free(tr);
    mem_free(mem);
    return 0;
}