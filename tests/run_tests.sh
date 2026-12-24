#!/bin/sh
# ============================================================================
# run_tests.sh —— 冒烟测试：功能正确性 + 流水线/Cache 指标合理性
#   用法：  sh tests/run_tests.sh        （或 make test）
#   依赖：  POSIX sh + awk + grep，无需 bash 特有语法
# ============================================================================
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN="$ROOT/bin/rvsim"
TMP="${TMPDIR:-/tmp}/sim_test_$$"
S="$TMP/out.txt"
PASS=0
FAIL=0

mkdir -p "$TMP" || { echo "无法创建临时目录 $TMP"; exit 1; }
trap 'rm -rf "$TMP"' EXIT INT TERM
cd "$ROOT" || exit 1

if [ ! -x "$BIN" ]; then
    echo "找不到可执行文件 $BIN，请先运行 make"
    exit 1
fi

ok()  { PASS=$((PASS + 1)); printf '  [PASS] %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf '  [FAIL] %s\n' "$1"; }

# 取以固定前缀开头的行中的第 n 个数字
field() {
    awk -v p="$2" -v want="${3:-1}" 'index($0,p)==1 {
        s=$0; c=0
        while (match(s, /-?[0-9]+(\.[0-9]+)?/)) {
            c++
            if (c==want) { print substr(s,RSTART,RLENGTH); exit }
            s = substr(s, RSTART+RLENGTH)
        }
    }' "$1"
}

assert_num() {  # $1=名称 $2=实际值 $3=ge|le|gt|eq $4=期望值
    if [ -z "$2" ]; then bad "$1（未取到数值）"; return; fi
    if awk -v a="$2" -v b="$4" -v op="$3" 'BEGIN{
            if (op=="ge") exit !(a>=b)
            if (op=="le") exit !(a<=b)
            if (op=="gt") exit !(a>b)
            if (op=="eq") exit !(a==b)
            exit 1 }'; then
        ok "$1（实际 $2）"
    else
        bad "$1（实际 $2，期望 $3 $4）"
    fi
}

assert_have() {  # $1=名称 $2=期望子串 $3=输出文件
    if grep -qF -- "$2" "$3"; then ok "$1"; else bad "$1（缺少 \"$2\"）"; fi
}

echo "=== 编译产物 ==="
if [ -x "$BIN" ]; then ok "可执行文件存在"; else bad "可执行文件缺失"; fi

# ---------------------------------------------------------------------------
echo "=== 用例 01：循环累加 1..100（add/addi/blt） ==="
"$BIN" asm/01_sum100.s > "$S" 2>&1 || bad "01 运行异常退出"
assert_have "a0 = 5050" "x10 (a0) = 5050" "$S"
assert_have "a1 = 100"  "x11 (a1) = 100"  "$S"
assert_num  "CPI >= 1"                  "$(field "$S" 'CPI' 1)" ge 1.0
CYC=$(field "$S" '实际流水线周期' 1)
IDE=$(field "$S" '理想流水线周期' 2)
assert_num  "实际周期 >= 理想周期"      "$CYC" ge "$IDE"
assert_num  "分支冲刷气泡 > 0"          "$(field "$S" '分支冲刷气泡' 1)" gt 0

# ---------------------------------------------------------------------------
echo "=== 用例 02：数组写入/读回（sw/lw 变址寻址） ==="
"$BIN" asm/02_mem.s > "$S" 2>&1 || bad "02 运行异常退出"
assert_have "a0 = 120" "x10 (a0) = 120" "$S"
assert_num  "D-Cache 访问次数 > 0" "$(field "$S" 'D-Cache: 访问' 1)" gt 0

# ---------------------------------------------------------------------------
echo "=== 用例 03：load-use 数据冒险 ==="
"$BIN" asm/03_loaduse.s > "$S" 2>&1 || bad "03 运行异常退出"
assert_have "a0 = 36" "x10 (a0) = 36" "$S"
assert_num  "load-use 停顿 >= 8 拍" "$(field "$S" 'load-use 停顿' 1)" ge 8

# ---------------------------------------------------------------------------
echo "=== 用例 04：分支控制冒险 ==="
"$BIN" asm/04_branch.s > "$S" 2>&1 || bad "04 运行异常退出"
assert_have "a0 = 100" "x10 (a0) = 100" "$S"
assert_num  "分支气泡 >= 98 拍" "$(field "$S" '分支冲刷气泡' 1)" ge 98

# ---------------------------------------------------------------------------
echo "=== 用例 05：顺序访存局部性（Cache 命中率） ==="
"$BIN" asm/05_cache_stream.s > "$S" 2>&1 || bad "05 运行异常退出"
assert_have "a0 = 130816" "x10 (a0) = 130816" "$S"
assert_num  "D-Cache 命中率 > 85%" "$(field "$S" 'D-Cache: 命中率' 1)" gt 85
assert_num  "D-Cache 命中多于缺失" "$(field "$S" 'D-Cache: 访问' 2)" gt "$(field "$S" 'D-Cache: 访问' 3)"

# 增大块长（64 B = 16 字）后，空间局部性利用更充分，命中率应更高
"$BIN" asm/05_cache_stream.s --block 64 > "$S" 2>&1 || bad "05 大块参数运行异常"
assert_num  "块长 64 B 时命中率 > 95%" "$(field "$S" 'D-Cache: 命中率' 1)" gt 95

"$BIN" asm/05_cache_stream.s > "$S" 2>&1
CPI_C=$(field "$S" 'CPI' 1)
"$BIN" asm/05_cache_stream.s --no-cache > "$S" 2>&1
CPI_N=$(field "$S" 'CPI' 1)
assert_num  "关闭 Cache 后 CPI 不增" "$CPI_N" le "$CPI_C"

# ---------------------------------------------------------------------------
echo "=== 用例 06：冲突缺失（直接映射 Cache，步长 1 KiB） ==="
"$BIN" asm/06_cache_conflict.s --sets 16 --ways 1 --block 16 > "$S" 2>&1 || bad "06 运行异常退出"
assert_have "a0 = 0" "x10 (a0) = 0" "$S"
assert_num  "D-Cache 访问 64 次" "$(field "$S" 'D-Cache: 访问' 1)" eq 64
assert_num  "D-Cache 缺失 64 次" "$(field "$S" 'D-Cache: 访问' 3)" eq 64
assert_num  "D-Cache 命中率 = 0%" "$(field "$S" 'D-Cache: 命中率' 1)" eq 0

# ---------------------------------------------------------------------------
echo "=== 用例 07：递归 fib(10)（jal/jalr + 栈帧） ==="
"$BIN" asm/07_func.s > "$S" 2>&1 || bad "07 运行异常退出"
assert_have "a0 = 55" "x10 (a0) = 55" "$S"
assert_num  "跳转气泡 > 0" "$(field "$S" '分支冲刷气泡' 1)" gt 0

# ---------------------------------------------------------------------------
echo "=== 用例 08：时空图与错误处理 ==="
"$BIN" asm/01_sum100.s --diagram 10 > "$S" 2>&1 || bad "08 时空图运行异常退出"
assert_have "打印流水线时空图" "流水线时空图" "$S"

printf '        add a0, a1\n' > "$TMP/bad.s"
if "$BIN" "$TMP/bad.s" > "$S" 2>&1; then
    bad "非法汇编未被拒绝"
else
    ok "非法汇编正确报错"
fi

# ---------------------------------------------------------------------------
echo
echo "=========== 测试结果：通过 $PASS 项，失败 $FAIL 项 ==========="
if [ "$FAIL" -ne 0 ]; then
    echo "存在失败用例，请检查上面的输出"
    exit 1
fi
echo "全部通过"
exit 0