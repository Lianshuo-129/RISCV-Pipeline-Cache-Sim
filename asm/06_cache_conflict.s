# 06_cache_conflict.s —— 按 1 KiB 步长访问（跨块跳跃）：直接映射 Cache 下全部冲突
# 预期：a0 = 0（内存初值为 0）
# 考点：用 --sets 16 --ways 1 --block 16（共 256 B）运行，64 次访存全部映到同一组
#       演示“冲突缺失(conflict miss)”，命中率应为 0%

        li   t0, 0              # 基点
        li   t1, 0
        li   t2, 64
        li   a0, 0
loop:
        slli t3, t1, 10         # t3 = i * 1024
        add  t3, t3, t0
        li   t4, 0x8000
        add  t3, t3, t4         # 地址 = 0x8000 + i*1024（避开代码段）
        lw   t5, 0(t3)
        add  a0, a0, t5
        addi t1, t1, 1
        blt  t1, t2, loop
        ecall