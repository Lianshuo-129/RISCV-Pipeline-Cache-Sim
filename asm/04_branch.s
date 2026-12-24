# 04_branch.s —— 控制冒险：每轮都成立的条件分支
# 预期：a0 = 100（50 轮 x 2）
# 考点：分支在 EX 段判定，每成立一次冲刷 2 拍 → 100 拍气泡

        li   a0, 0
        li   t0, 0
        li   t1, 50
loop:
        addi a0, a0, 2
        addi t0, t0, 1
        blt  t0, t1, loop       # 每轮都成立
        ecall