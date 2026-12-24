# 02_mem.s —— 变址寻址：先写 16 个字 0..15，再读回求和
# 预期：a0 = 120 (0+1+...+15)
# 考点：sw/lw + slli/add 地址计算，写回 Cache 的脏块回写

        la   t0, buf            # t0 = 数组基址
        li   t1, 0              # i
        li   t2, 16             # n
wloop:
        slli t3, t1, 2          # t3 = i*4
        add  t3, t0, t3         # t3 = &buf[i]
        sw   t1, 0(t3)          # buf[i] = i
        addi t1, t1, 1
        blt  t1, t2, wloop

        li   a0, 0
        li   t1, 0
rloop:
        slli t3, t1, 2
        add  t3, t0, t3
        lw   t4, 0(t3)          # t4 = buf[i]
        add  a0, a0, t4
        addi t1, t1, 1
        blt  t1, t2, rloop
        ecall

.data
buf:
        .word 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0