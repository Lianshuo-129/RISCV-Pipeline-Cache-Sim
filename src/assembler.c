/* assembler.c —— RV32I 子集汇编器（两遍扫描）
 *
 * 支持：
 *   段指令   .text / .data / .word / .globl / .align
 *   标号     label:
 *   伪指令   nop mv li la j jr ret neg not beqz bnez
 *   注释     '#' 与 '//'
 * 寄存器   x0..x31 与 ABI 名（zero ra sp gp tp t0-t6 s0-s11 a0-a7）
 *
 * 说明：lui/auipc 采用 GNU 语义，立即数为 20 位字段（结果 = 立即数 << 12）。
 */
#include "sim.h"
#include <ctype.h>

#define MAX_LABELS 1024
#define MAX_FIELDS 32
#define FIELD_LEN  64

typedef struct { char name[64]; uint32_t addr; } label_t;

typedef struct {
    label_t  lab[MAX_LABELS];
    int      nlab;
    program_t *p;
    const char *src;
    uint32_t addr;
    int      sect;              /* 0 = .text, 1 = .data */
    char     err[160];
} ctx_t;

static const char *reg_names[32] = {
    "zero","ra","sp","gp","tp","t0","t1","t2","s0","s1",
    "a0","a1","a2","a3","a4","a5","a6","a7",
    "s2","s3","s4","s5","s6","s7","s8","s9","s10","s11",
    "t3","t4","t5","t6"
};

static char *trim(char *s)
{
    char *e;
    while (*s && isspace((unsigned char)*s)) s++;
    e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) e--;
    *e = '\0';
    return s;
}

/* 去除注释，返回去空白后的行首 */
static char *strip_comment(char *line)
{
    char *p = line;
    while (*p) {
        if (*p == '#') { *p = '\0'; break; }
        if (*p == '/' && p[1] == '/') { *p = '\0'; break; }
        p++;
    }
    return trim(line);
}

static int parse_reg(const char *s, int *out)
{
    int i;
    if (s[0] == 'x' || s[0] == 'X') {
        char *end;
        long v = strtol(s + 1, &end, 10);
        if (*end == '\0' && v >= 0 && v < 32) { *out = (int)v; return 0; }
    }
    for (i = 0; i < 32; i++)
        if (strcmp(s, reg_names[i]) == 0) { *out = i; return 0; }
    return -1;
}

static int split_args(const char *args, char f[][FIELD_LEN], int max)
{
    int n = 0;
    const char *p = args;
    while (*p && n < max) {
        const char *q = p;
        int depth = 0, k = 0;
        while (*q) {
            if (*q == '(') depth++;
            else if (*q == ')') depth--;
            else if (*q == ',' && depth == 0) break;
            q++;
        }
        while (p < q && isspace((unsigned char)*p)) p++;
        while (q > p && isspace((unsigned char)q[-1])) q--;
        k = (int)(q - p);
        if (k >= FIELD_LEN) k = FIELD_LEN - 1;
        memcpy(f[n], p, (size_t)k);
        f[n][k] = '\0';
        n++;
        p = (*q == ',') ? q + 1 : q;
    }
    return n;
}

static int find_label(ctx_t *c, const char *name, uint32_t *addr)
{
    int i;
    for (i = 0; i < c->nlab; i++)
        if (strcmp(c->lab[i].name, name) == 0) { *addr = c->lab[i].addr; return 0; }
    return -1;
}

/* 解析 primary：数字（十进制/0x）或标号 */
static int eval_primary(ctx_t *c, const char *s, int32_t *out)
{
    char *end;
    long v;
    if (*s == '\0') return -1;
    if (isdigit((unsigned char)s[0]) ||
        (s[0] == '-' && isdigit((unsigned char)s[1]))) {
        v = strtol(s, &end, 0);
        if (*end != '\0') return -1;
        *out = (int32_t)v;
        return 0;
    }
    {
        uint32_t a;
        if (find_label(c, s, &a) != 0) return -1;
        *out = (int32_t)a;
        return 0;
    }
}

/* 表达式：term (+|- term)* */
static int eval_expr(ctx_t *c, const char *s, int32_t *out)
{
    char buf[128];
    char *p, *start;
    int32_t acc = 0, term;
    int first = 1, sign = 1;

    snprintf(buf, sizeof(buf), "%s", s);
    p = trim(buf);
    start = p;

    for (;;) {
        char *q = p;
        int depth = 0;
        while (*q) {
            if (*q == '(') depth++;
            else if (*q == ')') depth--;
            else if ((*q == '+' || *q == '-') && depth == 0 && q != start) break;
            q++;
        }
        {
            char save = *q;
            *q = '\0';
            if (eval_primary(c, trim(p), &term) != 0) return -1;
            *q = save;
            acc += sign * term;
            first = 0;
        }
        if (*q == '\0') break;
        sign = (*q == '-') ? -1 : 1;
        p = q + 1;
    }
    (void)first;
    *out = acc;
    return 0;
}

/* 解析 "off(reg)" 形式 */
static int parse_mem(ctx_t *c, const char *s, int *reg, int32_t *off)
{
    char buf[128];
    char *lp;
    snprintf(buf, sizeof(buf), "%s", s);
    lp = strchr(buf, '(');
    if (lp) {
        char *rp = strchr(lp, ')');
        char regname[32];
        if (!rp) return -1;
        *rp = '\0';
        *lp = '\0';
        snprintf(regname, sizeof(regname), "%s", trim(lp + 1));
        if (parse_reg(regname, reg) != 0) return -1;
        {
            char *o = trim(buf);
            if (*o == '\0') { *off = 0; return 0; }
            return eval_expr(c, o, off);
        }
    }
    return -1;
}

/* --------------------------- 编码辅助 --------------------------- */
static uint32_t enc_r(uint32_t f7, uint32_t f3, int rd, int rs1, int rs2)
{
    return (f7 << 25) | ((uint32_t)rs2 << 20) | ((uint32_t)rs1 << 15)
         | (f3 << 12) | ((uint32_t)rd << 7) | 0x33u;
}
static uint32_t enc_i(int32_t imm, uint32_t f3, int rd, int rs1, uint32_t op)
{
    return (((uint32_t)imm & 0xfffu) << 20) | ((uint32_t)rs1 << 15)
         | (f3 << 12) | ((uint32_t)rd << 7) | op;
}
static uint32_t enc_s(int32_t imm, uint32_t f3, int rs1, int rs2)
{
    return ((((uint32_t)imm >> 5) & 0x7fu) << 25) | ((uint32_t)rs2 << 20)
         | ((uint32_t)rs1 << 15) | (f3 << 12)
         | (((uint32_t)imm & 0x1fu) << 7) | 0x23u;
}
static uint32_t enc_b(int32_t imm, uint32_t f3, int rs1, int rs2)
{
    uint32_t u = (uint32_t)imm;
    return (((u >> 12) & 1u) << 31) | (((u >> 5) & 0x3fu) << 25)
         | ((uint32_t)rs2 << 20) | ((uint32_t)rs1 << 15) | (f3 << 12)
         | (((u >> 1) & 0xfu) << 8) | (((u >> 11) & 1u) << 7) | 0x63u;
}
static uint32_t enc_u(uint32_t imm20, int rd, uint32_t op)
{
    return ((imm20 & 0xfffffu) << 12) | ((uint32_t)rd << 7) | op;
}
static uint32_t enc_j(int32_t imm, int rd)
{
    uint32_t u = (uint32_t)imm;
    return (((u >> 20) & 1u) << 31) | (((u >> 1) & 0x3ffu) << 21)
         | (((u >> 11) & 1u) << 20) | (((u >> 12) & 0xffu) << 12)
         | ((uint32_t)rd << 7) | 0x6fu;
}

/* ----------------------- 助记符查表 ----------------------- */
typedef struct { const char *mn; int f7, f3; } rtab_t;
typedef struct { const char *mn; int f3; } itab_t;

static const rtab_t r_tab[] = {
    {"add",0x00,0},{"sub",0x20,0},{"sll",0x00,1},{"slt",0x00,2},{"sltu",0x00,3},
    {"xor",0x00,4},{"srl",0x00,5},{"sra",0x20,5},{"or",0x00,6},{"and",0x00,7},
    {"mul",0x01,0},{"div",0x01,4},{"rem",0x01,6},{NULL,0,0}
};
static const itab_t i_tab[] = {
    {"addi",0},{"slti",2},{"sltiu",3},{"xori",4},{"ori",6},{"andi",7},{NULL,0}
};
static const itab_t shift_tab[] = { {"slli",1},{"srli",5},{"srai",5},{NULL,0} };
static const itab_t load_tab[] = {
    {"lb",0},{"lh",1},{"lw",2},{"lbu",4},{"lhu",5},{NULL,0}
};
static const itab_t store_tab[] = { {"sb",0},{"sh",1},{"sw",2},{NULL,0} };
static const itab_t br_tab[] = {
    {"beq",0},{"bne",1},{"blt",4},{"bge",5},{"bltu",6},{"bgeu",7},{NULL,0}
};

static int lookup(const void *tab, const char *mn, int *a, int *b, int is_r)
{
    if (is_r) {
        const rtab_t *t = (const rtab_t *)tab;
        for (; t->mn; t++)
            if (strcmp(t->mn, mn) == 0) { *a = t->f7; *b = t->f3; return 1; }
    } else {
        const itab_t *t = (const itab_t *)tab;
        for (; t->mn; t++)
            if (strcmp(t->mn, mn) == 0) { *b = t->f3; return 1; }
    }
    return 0;
}

/* 是否是纯数字常量表达式（不含标号） */
static int is_numeric_expr(const char *e)
{
    if (isdigit((unsigned char)e[0])) return 1;
    if (e[0] == '-' && isdigit((unsigned char)e[1])) return 1;
    return 0;
}

/* ------------------------ 指令长度（字） ------------------------ */
static int stmt_words(ctx_t *c, const char *mn, const char *args)
{
    if (mn[0] == '\0' || mn[0] == '.') {
        if (strcmp(mn, ".word") == 0) {
            int n = 1, i;
            for (i = 0; args[i]; i++) if (args[i] == ',') n++;
            return n;
        }
        return 0;
    }
    if (strcmp(mn, "li") == 0 || strcmp(mn, "la") == 0) {
        char f[MAX_FIELDS][FIELD_LEN];
        int32_t v;
        if (strcmp(mn, "la") == 0) return 2;
        if (split_args(args, f, MAX_FIELDS) >= 2) {
            const char *e = f[1];
            if (isdigit((unsigned char)e[0]) ||
                (e[0] == '-' && isdigit((unsigned char)e[1]))) {
                if (eval_expr(c, e, &v) == 0)
                    return (v >= -2048 && v <= 2047) ? 1 : 2;
            }
        }
        return 2;
    }
    return 1;
}

/* --------------------------- 发射（pass2） --------------------------- */
static int emit_word(ctx_t *c, uint32_t w)
{
    if (c->sect == 1) {
        if (c->p->ndata >= MAX_DATA) { snprintf(c->err, sizeof(c->err), "数据段过大"); return -1; }
        c->p->data[c->p->ndata].addr = c->addr;
        c->p->data[c->p->ndata].val  = w;
        c->p->ndata++;
    } else {
        uint32_t idx = (c->addr - TEXT_BASE) / 4u;
        if (idx >= MAX_CODE) { snprintf(c->err, sizeof(c->err), "代码段过大"); return -1; }
        c->p->code[idx] = w;
        if (idx + 1 > c->p->ncode) c->p->ncode = idx + 1;
    }
    c->addr += 4;
    return 0;
}

static int emit_loadimm(ctx_t *c, int rd, int32_t v, int force_two)
{
    if (!force_two && v >= -2048 && v <= 2047) {
        if (emit_word(c, enc_i(v, 0, rd, 0, 0x13u)) != 0) return -1;
    } else {
        int32_t hi = (v + 0x800) >> 12;
        int32_t lo = v - (hi << 12);
        if (emit_word(c, enc_u((uint32_t)hi, rd, 0x37u)) != 0) return -1;
        if (emit_word(c, enc_i(lo, 0, rd, rd, 0x13u)) != 0) return -1;
    }
    return 0;
}

static int emit_stmt(ctx_t *c, const char *mn, const char *args)
{
    char f[MAX_FIELDS][FIELD_LEN];
    int n, rd, rs1, rs2, f7, f3;
    int32_t imm, val;

    /* ---------------- 伪指令 ---------------- */
    if (strcmp(mn, "nop") == 0)  return emit_word(c, enc_i(0, 0, 0, 0, 0x13u));
    if (strcmp(mn, "ret") == 0)  return emit_word(c, enc_i(0, 0, 0, 1, 0x67u));
    if (strcmp(mn, "mv") == 0) {
        if (split_args(args, f, MAX_FIELDS) != 2) goto bad;
        if (parse_reg(f[0], &rd) || parse_reg(f[1], &rs1)) goto bad;
        return emit_word(c, enc_i(0, 0, rd, rs1, 0x13u));
    }
    if (strcmp(mn, "li") == 0) {
        if (split_args(args, f, MAX_FIELDS) != 2) goto bad;
        if (parse_reg(f[0], &rd) || eval_expr(c, f[1], &val)) goto bad;
        return emit_loadimm(c, rd, val, !is_numeric_expr(f[1]));
    }
    if (strcmp(mn, "la") == 0) {
        if (split_args(args, f, MAX_FIELDS) != 2) goto bad;
        if (parse_reg(f[0], &rd) || eval_expr(c, f[1], &val)) goto bad;
        return emit_loadimm(c, rd, val, 1);
    }
    if (strcmp(mn, "neg") == 0) {
        if (split_args(args, f, MAX_FIELDS) != 2) goto bad;
        if (parse_reg(f[0], &rd) || parse_reg(f[1], &rs1)) goto bad;
        return emit_word(c, enc_r(0x20, 0, rd, 0, rs1));
    }
    if (strcmp(mn, "not") == 0) {
        if (split_args(args, f, MAX_FIELDS) != 2) goto bad;
        if (parse_reg(f[0], &rd) || parse_reg(f[1], &rs1)) goto bad;
        return emit_word(c, enc_i(-1, 4, rd, rs1, 0x13u));
    }
    if (strcmp(mn, "j") == 0) {
        if (eval_expr(c, args, &val)) goto bad;
        return emit_word(c, enc_j(val - (int32_t)c->addr, 0));
    }
    if (strcmp(mn, "jr") == 0) {
        if (parse_reg(trim((char *)args), &rs1)) goto bad;
        return emit_word(c, enc_i(0, 0, 0, rs1, 0x67u));
    }
    if (strcmp(mn, "beqz") == 0 || strcmp(mn, "bnez") == 0) {
        int32_t tgt;
        if (split_args(args, f, MAX_FIELDS) != 2) goto bad;
        if (parse_reg(f[0], &rs1) || eval_expr(c, f[1], &tgt)) goto bad;
        return emit_word(c, enc_b(tgt - (int32_t)c->addr,
                                  (mn[2] == 'q') ? 0u : 1u, rs1, 0));
    }

    /* ---------------- 真实指令 ---------------- */
    if (lookup(r_tab, mn, &f7, &f3, 1)) {
        if (split_args(args, f, MAX_FIELDS) != 3) goto bad;
        if (parse_reg(f[0], &rd) || parse_reg(f[1], &rs1) || parse_reg(f[2], &rs2)) goto bad;
        return emit_word(c, enc_r((uint32_t)f7, (uint32_t)f3, rd, rs1, rs2));
    }
    if (lookup(i_tab, mn, NULL, &f3, 0)) {
        if (split_args(args, f, MAX_FIELDS) != 3) goto bad;
        if (parse_reg(f[0], &rd) || parse_reg(f[1], &rs1) || eval_expr(c, f[2], &imm)) goto bad;
        return emit_word(c, enc_i(imm, (uint32_t)f3, rd, rs1, 0x13u));
    }
    if (lookup(shift_tab, mn, NULL, &f3, 0)) {
        uint32_t f7s = (strcmp(mn, "srai") == 0) ? 0x20u : 0x00u;
        if (split_args(args, f, MAX_FIELDS) != 3) goto bad;
        if (parse_reg(f[0], &rd) || parse_reg(f[1], &rs1) || eval_expr(c, f[2], &imm)) goto bad;
        return emit_word(c, enc_i((int32_t)((f7s << 5) | ((uint32_t)imm & 0x1fu)),
                                  (uint32_t)f3, rd, rs1, 0x13u));
    }
    if (lookup(load_tab, mn, NULL, &f3, 0)) {
        if (split_args(args, f, MAX_FIELDS) < 2) goto bad;
        if (parse_reg(f[0], &rd) || parse_mem(c, f[1], &rs1, &imm)) goto bad;
        return emit_word(c, enc_i(imm, (uint32_t)f3, rd, rs1, 0x03u));
    }
    if (lookup(store_tab, mn, NULL, &f3, 0)) {
        if (split_args(args, f, MAX_FIELDS) < 2) goto bad;
        if (parse_reg(f[0], &rs2) || parse_mem(c, f[1], &rs1, &imm)) goto bad;
        return emit_word(c, enc_s(imm, (uint32_t)f3, rs1, rs2));
    }
    if (lookup(br_tab, mn, NULL, &f3, 0)) {
        int32_t tgt;
        if (split_args(args, f, MAX_FIELDS) != 3) goto bad;
        if (parse_reg(f[0], &rs1) || parse_reg(f[1], &rs2) || eval_expr(c, f[2], &tgt)) goto bad;
        return emit_word(c, enc_b(tgt - (int32_t)c->addr, (uint32_t)f3, rs1, rs2));
    }
    if (strcmp(mn, "lui") == 0 || strcmp(mn, "auipc") == 0) {
        uint32_t op = (mn[0] == 'l') ? 0x37u : 0x17u;
        if (split_args(args, f, MAX_FIELDS) != 2) goto bad;
        if (parse_reg(f[0], &rd) || eval_expr(c, f[1], &imm)) goto bad;
        return emit_word(c, enc_u((uint32_t)imm, rd, op));
    }
    if (strcmp(mn, "jal") == 0) {
        int32_t tgt;
        n = split_args(args, f, MAX_FIELDS);
        if (n == 1) {
            rd = 1;
            if (eval_expr(c, f[0], &tgt)) goto bad;
        } else if (n == 2) {
            if (parse_reg(f[0], &rd) || eval_expr(c, f[1], &tgt)) goto bad;
        } else goto bad;
        return emit_word(c, enc_j(tgt - (int32_t)c->addr, rd));
    }
    if (strcmp(mn, "jalr") == 0) {
        n = split_args(args, f, MAX_FIELDS);
        if (n == 1) {
            if (parse_reg(f[0], &rs1)) goto bad;
            rd = 1; imm = 0;
        } else if (n == 2) {
            if (parse_reg(f[0], &rd) || parse_mem(c, f[1], &rs1, &imm)) goto bad;
        } else if (n == 3) {
            if (parse_reg(f[0], &rd) || parse_reg(f[1], &rs1) || eval_expr(c, f[2], &imm)) goto bad;
        } else goto bad;
        return emit_word(c, enc_i(imm, 0, rd, rs1, 0x67u));
    }
    if (strcmp(mn, "ecall") == 0) return emit_word(c, 0x00000073u);

bad:
    snprintf(c->err, sizeof(c->err), "无法识别的语句: %s %s", mn, args);
    return -1;
}

/* ---------------------- 单行处理（两遍共用） ---------------------- */
static int do_line(ctx_t *c, char *line, int pass)
{
    char *p = strip_comment(line);
    char *colon, *mn, *args;
    char mnbuf[32];

    if (*p == '\0') return 0;

    /* 标号 */
    colon = strchr(p, ':');
    if (colon) {
        char *q = p;
        int ok = 1;
        for (; q < colon; q++)
            if (!isalnum((unsigned char)*q) && *q != '_' && *q != '.') { ok = 0; break; }
        if (ok && q > p) {
            char name[64];
            int len = (int)(colon - p);
            if (len >= 64) len = 63;
            memcpy(name, p, (size_t)len);
            name[len] = '\0';
            if (pass == 1) {
                if (c->nlab >= MAX_LABELS) {
                    snprintf(c->err, sizeof(c->err), "标号过多");
                    return -1;
                }
                snprintf(c->lab[c->nlab].name, sizeof(c->lab[c->nlab].name), "%s", name);
                c->lab[c->nlab].addr = c->addr;
                c->nlab++;
            }
            p = trim(colon + 1);
            if (*p == '\0') return 0;
        }
    }

    /* 助记符 + 参数 */
    mn = p;
    while (*p && !isspace((unsigned char)*p)) p++;
    if (*p) { *p = '\0'; p++; }
    snprintf(mnbuf, sizeof(mnbuf), "%s", mn);
    args = trim(p);

    /* 伪段指令 */
    if (mnbuf[0] == '.') {
        if (strcmp(mnbuf, ".text") == 0) { c->sect = 0; c->addr = TEXT_BASE; return 0; }
        if (strcmp(mnbuf, ".data") == 0) { c->sect = 1; c->addr = DATA_BASE; return 0; }
        if (strcmp(mnbuf, ".globl") == 0 || strcmp(mnbuf, ".global") == 0 ||
            strcmp(mnbuf, ".align") == 0 || strcmp(mnbuf, ".p2align") == 0)
            return 0;
        if (strcmp(mnbuf, ".word") == 0) {
            if (pass == 1) {
                c->addr += 4u * (uint32_t)stmt_words(c, mnbuf, args);
                return 0;
            } else {
                char f[MAX_FIELDS][FIELD_LEN];
                int cnt = split_args(args, f, MAX_FIELDS), i;
                for (i = 0; i < cnt; i++) {
                    int32_t v;
                    if (eval_expr(c, f[i], &v)) {
                        snprintf(c->err, sizeof(c->err), ".word 参数非法: %.100s", f[i]);
                        return -1;
                    }
                    if (emit_word(c, (uint32_t)v) != 0) return -1;
                }
                return 0;
            }
        }
        snprintf(c->err, sizeof(c->err), "未知伪指令: %s", mnbuf);
        return -1;
    }

    if (pass == 1) {
        c->addr += 4u * (uint32_t)stmt_words(c, mnbuf, args);
        return 0;
    }
    return emit_stmt(c, mnbuf, args);
}

/* ------------------------------ 入口 ------------------------------ */
static int assemble(const char *src, program_t *p, char *err, size_t errsz)
{
    ctx_t c;
    int pass;
    const char *s;

    memset(&c, 0, sizeof(c));
    memset(p, 0, sizeof(*p));
    c.p = p;
    c.sect = 0;

    for (pass = 1; pass <= 2; pass++) {
        char linebuf[512];
        c.addr = TEXT_BASE;
        c.sect = 0;
        s = src;
        while (*s) {
            const char *e = s;
            size_t len;
            while (*e && *e != '\n') e++;
            len = (size_t)(e - s);
            if (len >= sizeof(linebuf)) len = sizeof(linebuf) - 1;
            memcpy(linebuf, s, len);
            linebuf[len] = '\0';
            if (do_line(&c, linebuf, pass) != 0) {
                snprintf(err, errsz, "%s", c.err);
                return -1;
            }
            s = (*e == '\n') ? e + 1 : e;
        }
    }
    return 0;
}

int asm_assemble_text(const char *src, program_t *p, char *err, size_t errsz)
{
    return assemble(src, p, err, errsz);
}

int asm_assemble_file(const char *path, program_t *p, char *err, size_t errsz)
{
    FILE *fp = fopen(path, "rb");
    long sz;
    char *buf;
    size_t rd;
    int rc;

    if (!fp) {
        snprintf(err, errsz, "无法打开文件: %s", path);
        return -1;
    }
    fseek(fp, 0, SEEK_END);
    sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz < 0) { fclose(fp); snprintf(err, errsz, "文件读取失败"); return -1; }
    buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(fp); snprintf(err, errsz, "内存不足"); return -1; }
    rd = fread(buf, 1, (size_t)sz, fp);
    buf[rd] = '\0';
    fclose(fp);

    rc = assemble(buf, p, err, errsz);
    free(buf);
    return rc;
}