/* memory.c —— 主存模型：256 KiB，小端字节序，按字节/半字/字访问 */
#include "sim.h"

uint8_t *mem_new(void)
{
    uint8_t *m = (uint8_t *)calloc(MEM_SIZE, 1);
    return m;
}

void mem_free(uint8_t *m) { free(m); }

uint8_t mem_read8(const uint8_t *m, uint32_t a)
{
    if (a >= MEM_SIZE) return 0;
    return m[a];
}

uint16_t mem_read16(const uint8_t *m, uint32_t a)
{
    if (a + 1u >= MEM_SIZE) return 0;
    return (uint16_t)((uint16_t)m[a] | ((uint16_t)m[a + 1] << 8));
}

uint32_t mem_read32(const uint8_t *m, uint32_t a)
{
    if (a + 3u >= MEM_SIZE) return 0;
    return (uint32_t)m[a]
         | ((uint32_t)m[a + 1] << 8)
         | ((uint32_t)m[a + 2] << 16)
         | ((uint32_t)m[a + 3] << 24);
}

void mem_write8(uint8_t *m, uint32_t a, uint8_t v)
{
    if (a >= MEM_SIZE) return;
    m[a] = v;
}

void mem_write16(uint8_t *m, uint32_t a, uint16_t v)
{
    if (a + 1u >= MEM_SIZE) return;
    m[a]     = (uint8_t)(v & 0xff);
    m[a + 1] = (uint8_t)((v >> 8) & 0xff);
}

void mem_write32(uint8_t *m, uint32_t a, uint32_t v)
{
    if (a + 3u >= MEM_SIZE) return;
    m[a]     = (uint8_t)(v & 0xff);
    m[a + 1] = (uint8_t)((v >> 8) & 0xff);
    m[a + 2] = (uint8_t)((v >> 16) & 0xff);
    m[a + 3] = (uint8_t)((v >> 24) & 0xff);
}

/* 把汇编产出的代码段与数据段装入主存 */
int mem_load_program(uint8_t *m, const program_t *p)
{
    uint32_t i;
    if (p->ncode * 4u > MEM_SIZE) return -1;
    for (i = 0; i < p->ncode; i++)
        mem_write32(m, TEXT_BASE + i * 4u, p->code[i]);
    for (i = 0; i < p->ndata; i++) {
        if (p->data[i].addr + 4u >= MEM_SIZE) return -2;
        mem_write32(m, p->data[i].addr, p->data[i].val);
    }
    return 0;
}