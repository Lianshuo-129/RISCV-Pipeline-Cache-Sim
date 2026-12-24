/* cache.c —— 组相联 Cache：LRU 替换、写回（含写分配）/ 写直达、命中率与 AMAT 统计
 *
 * 地址划分（addr 为字节地址）：
 *   | tag | set index | block offset |
 * 行号 block = addr >> bshift
 * 组号 set  = block % nsets
 * 标记 tag  = block / nsets
 */
#include "sim.h"

cache_t *cache_new(int nsets, int ways, int bsize, int write_back)
{
    cache_t *c;
    int n, i;

    if (nsets <= 0 || ways <= 0 || bsize <= 0) return NULL;
    /* 块大小必须是 2 的幂 */
    if ((bsize & (bsize - 1)) != 0) return NULL;

    c = (cache_t *)calloc(1, sizeof(*c));
    if (!c) return NULL;

    c->nsets = nsets;
    c->ways  = ways;
    c->bsize = bsize;
    c->bshift = 0;
    while ((1 << c->bshift) < bsize) c->bshift++;
    c->write_back = write_back;

    n = nsets * ways;
    c->tag   = (uint32_t *)calloc((size_t)n, sizeof(uint32_t));
    c->valid = (uint8_t  *)calloc((size_t)n, sizeof(uint8_t));
    c->dirty = (uint8_t  *)calloc((size_t)n, sizeof(uint8_t));
    c->age   = (uint64_t *)calloc((size_t)n, sizeof(uint64_t));
    if (!c->tag || !c->valid || !c->dirty || !c->age) {
        cache_free(c);
        return NULL;
    }
    for (i = 0; i < n; i++) c->age[i] = 0;
    return c;
}

void cache_free(cache_t *c)
{
    if (!c) return;
    free(c->tag);
    free(c->valid);
    free(c->dirty);
    free(c->age);
    free(c);
}

int cache_access(cache_t *c, uint32_t addr, int is_write)
{
    uint32_t block = addr >> c->bshift;
    int      set   = (int)(block % (uint32_t)c->nsets);
    uint32_t tag   = block / (uint32_t)c->nsets;
    int      base  = set * c->ways;
    int      w, hit_way = -1;

    c->accesses++;
    c->tick++;

    for (w = 0; w < c->ways; w++) {
        int l = base + w;
        if (c->valid[l] && c->tag[l] == tag) {
            hit_way = w;
            break;
        }
    }

    if (hit_way >= 0) {                      /* ------- 命中 ------- */
        int l = base + hit_way;
        c->hits++;
        c->age[l] = c->tick;                 /* 刷新 LRU 时间戳 */
        if (is_write && c->write_back)
            c->dirty[l] = 1;                 /* 写回策略：命中只置脏位 */
        return 0;
    }

    /* ------- 缺失 ------- */
    c->misses++;

    /* 写直达 + 不写分配：直接把数据写往主存，不占行 */
    if (is_write && !c->write_back)
        return 1;

    /* 选择牺牲行：优先空闲行，否则最久未用（LRU） */
    {
        int victim = -1;
        for (w = 0; w < c->ways; w++) {
            int l = base + w;
            if (!c->valid[l]) { victim = l; break; }
        }
        if (victim < 0) {
            uint64_t oldest = (uint64_t)-1;
            victim = base;
            for (w = 0; w < c->ways; w++) {
                int l = base + w;
                if (c->age[l] < oldest) { oldest = c->age[l]; victim = l; }
            }
        }
        if (c->valid[victim] && c->dirty[victim])
            c->writebacks++;                 /* 脏块回写主存 */
        c->valid[victim] = 1;
        c->dirty[victim] = (uint8_t)(is_write && c->write_back ? 1 : 0);
        c->tag[victim]   = tag;
        c->age[victim]   = c->tick;
    }
    return 1;
}

double cache_hit_rate(const cache_t *c)
{
    if (!c || c->accesses == 0) return 0.0;
    return (double)c->hits / (double)c->accesses;
}

/* 平均访存时间 AMAT = 命中时间 + 缺失率 × 缺失代价 */
double cache_amat(const cache_t *c, double hit_time, double miss_penalty)
{
    if (!c || c->accesses == 0) return hit_time;
    return hit_time + (1.0 - cache_hit_rate(c)) * miss_penalty;
}