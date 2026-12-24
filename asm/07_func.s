# 07_func.s —— 过程调用与栈：递归求 fib(10)
# 预期：a0 = 55
# 考点：jal/jalr 跳转、栈指针与栈帧、寄存器保存恢复；跳转引起的控制冒险

        li   a0, 10
        jal  ra, fib
        ecall

fib:
        li   t0, 2
        blt  a0, t0, fib_ret     # fib(0)=0, fib(1)=1
        addi sp, sp, -16
        sw   ra, 12(sp)
        sw   a0, 8(sp)
        addi a0, a0, -1
        jal  ra, fib             # fib(n-1)
        sw   a0, 4(sp)
        lw   a0, 8(sp)
        addi a0, a0, -2
        jal  ra, fib             # fib(n-2)
        lw   t1, 4(sp)
        add  a0, a0, t1          # fib(n-1) + fib(n-2)
        lw   ra, 12(sp)
        addi sp, sp, 16
fib_ret:
        ret