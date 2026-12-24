# 03_loaduse.s —— 数据冒险：load 之后紧接着使用结果
# 预期：a0 = 36 (1+2+...+8)
# 考点：load-use 冒险 → 必须阻塞 1 拍（转发解决不了），共 8 次停顿

        la   t0, buf
        li   a0, 0
        li   t1, 0
        li   t2, 8
loop:
        lw   t3, 0(t0)          # 取数
        add  a0, a0, t3         # 立即使用 t3 —— 典型的 load-use 冒险
        addi t0, t0, 4
        addi t1, t1, 1
        blt  t1, t2, loop
        ecall

.data
buf:
        .word 1, 2, 3, 4, 5, 6, 7, 8