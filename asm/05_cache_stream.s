# 05_cache_stream.s —— 顺序访问 2 KiB 数组：Cache 空间局部性良好
# 预期：a0 = 130816 (0+1+...+511)
# 考点：顺序访问命中率高（默认 4 KiB Cache 下 > 90%）

        la   t0, arr
        li   t1, 0
        li   t2, 512
wloop:
        slli t3, t1, 2
        add  t3, t0, t3
        sw   t1, 0(t3)
        addi t1, t1, 1
        blt  t1, t2, wloop

        li   a0, 0
        li   t1, 0
rloop:
        slli t3, t1, 2
        add  t3, t0, t3
        lw   t4, 0(t3)
        add  a0, a0, t4
        addi t1, t1, 1
        blt  t1, t2, rloop
        ecall

.data
arr:
        .word 0