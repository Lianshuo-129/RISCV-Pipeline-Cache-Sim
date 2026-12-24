/* pipeline.c —— 5 段流水线时序模拟（IF / ID / EX / MEM / WB）
 *
 * 建模要点（对应 408 流水线大题）：
 *   1) 数据冒险：EX/MEM、MEM/WB 旁路（转发）已实现，只有“load-use”需要 1 拍阻塞；
 *   2) 控制冒险：分支在 EX 段判定，跳转成立时冲刷 IF/ID 两拍（2 拍气泡）；
 *   3) 结构冒险：指令 Cache 缺失 → 冻结取指；数据 Cache 缺失 → 冻结整个前端；
 *   4) 输出 CPI、加速比、各类停顿周期数，并可打印流水线时空图。
 */
#include "sim.h"

typedef struct { int idx; int wait; } slot_t;

static void slot_clear(slot_t *s) { s->idx = -1; s->wait = 0; }

int pipe_run(const trace_t *tr, int n, cache_t *ic, cache_t *dc,
             int miss_penalty, pipe_res_t *res)
{
    slot_t S[5], N[5];
    uint64_t cyc = 0;
    int fetch = 0, retired = 0, i;
    int penalty = (miss_penalty > 0) ? miss_penalty : 1;

    memset(res, 0, sizeof(*res));
    res->n = (uint64_t)n;
    res->ideal_cycles  = (uint64_t)n + 4u;
    res->seq_cycles    = (uint64_t)n * 5u;
    res->enter = (int *)malloc(sizeof(int) * (size_t)(n > 0 ? n * 5 : 1));
    if (!res->enter) return -1;
    for (i = 0; i < n * 5; i++) res->enter[i] = -1;
    if (n == 0) return 0;

    for (i = 0; i < 5; i++) slot_clear(&S[i]);

    while (retired < n && cyc < MAX_CYCLES) {
        int freeze, if_block, squash, lu;

        cyc++;

        /* WB 段：本周期完成一条指令 */
        if (S[4].idx >= 0) retired++;

        /* ---------------- 1. 取指（IF） ---------------- */
        if (S[0].idx < 0 && fetch < n) {
            S[0].idx  = fetch++;
            S[0].wait = 0;
            res->enter[S[0].idx * 5 + 0] = (int)cyc;
            if (ic && cache_access(ic, tr[S[0].idx].pc, 0))
                S[0].wait = penalty;      /* 取指缺失：阻塞 penalty 拍 */
        }

        /* ---------------- 2. 冒险判定 ---------------- */
        freeze = (S[3].idx >= 0 && S[3].wait > 0);      /* 数据 Cache 缺失 */
        if_block = (!freeze && S[0].idx >= 0 && S[0].wait > 0);

        squash = 0;
        if (!freeze && S[2].idx >= 0) {
            const trace_t *e = &tr[S[2].idx];
            if ((e->is_branch || e->is_jump) && e->taken) squash = 1;
        }

        lu = 0;
        if (!freeze && !squash && S[2].idx >= 0 && S[1].idx >= 0) {
            const trace_t *ex = &tr[S[2].idx];
            const trace_t *id = &tr[S[1].idx];
            if (ex->is_load && ex->rd != 0) {
                if ((id->uses1 && id->rs1 == ex->rd) ||
                    (id->uses2 && id->rs2 == ex->rd))
                    lu = 1;
            }
        }

        /* ---------------- 3. 计算下一拍流水寄存器 ---------------- */
        for (i = 0; i < 5; i++) slot_clear(&N[i]);

        if (!freeze && S[3].idx >= 0) {
            N[4] = S[3];                          /* MEM -> WB 总是正常前进 */
            res->enter[S[3].idx * 5 + 4] = (int)cyc + 1;
        }

        if (freeze) {
            /* 数据 Cache 未就绪：MEM 及之前全部冻结 */
            N[0] = S[0]; N[1] = S[1]; N[2] = S[2];
            N[3] = S[3]; N[3].wait = S[3].wait - 1;
            res->stall_dcache++;
        } else if (lu) {
            /* load-use：EX 插入气泡，IF/ID 保持 */
            N[0] = S[0]; N[1] = S[1];
            N[3] = S[2];
            if (S[2].idx >= 0) res->enter[S[2].idx * 5 + 3] = (int)cyc + 1;
            res->stall_loaduse++;
        } else if (squash) {
            /* 分支成立：冲掉 ID、IF 两级（2 拍气泡），重新取指 */
            int discarded = 0;
            if (S[1].idx >= 0) discarded++;
            if (S[0].idx >= 0) discarded++;
            fetch -= discarded;                    /* 这两条尚未真正执行 */
            N[3] = S[2];
            if (S[2].idx >= 0) res->enter[S[2].idx * 5 + 3] = (int)cyc + 1;
            res->stall_branch += 2;
        } else if (if_block) {
            /* 取指缺失：IF 保持，ID 插入气泡 */
            N[0] = S[0]; N[0].wait = S[0].wait - 1;
            N[2] = S[1];
            if (S[1].idx >= 0) res->enter[S[1].idx * 5 + 2] = (int)cyc + 1;
            N[3] = S[2];
            if (S[2].idx >= 0) res->enter[S[2].idx * 5 + 3] = (int)cyc + 1;
            res->stall_icache++;
        } else {
            /* 正常流动 */
            N[3] = S[2];
            if (S[2].idx >= 0) res->enter[S[2].idx * 5 + 3] = (int)cyc + 1;
            N[2] = S[1];
            if (S[1].idx >= 0) res->enter[S[1].idx * 5 + 2] = (int)cyc + 1;
            N[1] = S[0];
            if (S[0].idx >= 0) res->enter[S[0].idx * 5 + 1] = (int)cyc + 1;
        }

        /* 进入 MEM 段的指令访问数据 Cache */
        if (N[3].idx >= 0 && S[3].idx != N[3].idx) {
            const trace_t *e = &tr[N[3].idx];
            if (e->is_load || e->is_store) {
                if (dc && cache_access(dc, e->addr, e->is_store))
                    N[3].wait = penalty;
            }
        }

        for (i = 0; i < 5; i++) S[i] = N[i];

        if (retired >= n) break;
    }

    res->cycles = cyc;
    res->cpi = (n > 0) ? (double)cyc / (double)n : 0.0;
    res->speedup = (cyc > 0) ? (double)res->seq_cycles / (double)cyc : 0.0;
    res->speedup_ideal = (res->ideal_cycles > 0)
                       ? (double)res->seq_cycles / (double)res->ideal_cycles : 0.0;
    res->throughput = (cyc > 0) ? (double)n / (double)cyc : 0.0;
    return 0;
}

void pipe_free(pipe_res_t *res)
{
    free(res->enter);
    res->enter = NULL;
}

/* ---------------- 流水线时空图 ---------------- */
void pipe_print_diagram(const trace_t *tr, int n, const pipe_res_t *res, int max_rows)
{
    static const char letters[5] = { 'F', 'D', 'E', 'M', 'W' };
    int rows = (max_rows > 0 && max_rows < n) ? max_rows : n;
    int i, s, c;
    int cols;

    if (!res->enter || n <= 0) return;
    cols = (int)res->cycles;
    if (cols > 72) cols = 72;

    printf("\n-------------------- 流水线时空图（F 取指 / D 译码 / E 执行 / M 访存 / W 写回） --------------------\n");
    printf("%-4s %-26s", "#", "指令");
    for (c = 1; c <= cols; c++) printf("%2d", c % 100);
    printf("\n");

    for (i = 0; i < rows; i++) {
        char text[29];
        snprintf(text, sizeof(text), "%-26.26s", tr[i].text);
        printf("%-4d %s", i, text);
        for (c = 1; c <= cols; c++) {
            char ch = ' ';
            for (s = 0; s < 5; s++) {
                int st = res->enter[i * 5 + s];
                int en = (s == 4) ? st + 1 : res->enter[i * 5 + s + 1];
                if (st < 0) continue;
                if (en < 0) en = st + 1;
                if (c >= st && c < en) { ch = letters[s]; break; }
            }
            printf("%2c", ch);
        }
        printf("\n");
    }
    if (rows < n)
        printf("... 共 %d 条动态指令，仅显示前 %d 条（可用 --diagram N 调整）\n", n, rows);
    if ((int)res->cycles > cols)
        printf("... 共 %llu 个周期，仅显示前 %d 拍\n", (unsigned long long)res->cycles, cols);
}