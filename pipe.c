#include "pipe.h"
#include "shell.h"
#include "mips.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <assert.h>
#include "cache.h"

//#define DEBUG

/*
 * 功能：按字节读内存块，供Cache缺失时调用
 * 参数：addr - 内存起始地址；buf - 存放读出数据的缓冲区；len - 要读的字节数
 * 实现：每次读32位字，然后提取对应的字节放到buf中，支持任意地址任意长度的块读
 */
void mem_read_block(uint32_t addr, uint8_t *buf, int len)
{
    int i;
    for (i = 0; i < len; i++)
    {
        uint32_t word = mem_read_32( (addr + i) & ~3 ); // 地址按4字节对齐，读32位字
        int offset = (addr + i) % 4; // 当前字节在32位字中的偏移
        buf[i] = (word >> (offset * 8)) & 0xFF; // 提取对应字节
    }
}

/*
 * 功能：按字节写内存块，供Cache脏块写回时调用
 * 参数：addr - 内存起始地址；buf - 要写入的数据缓冲区；len - 要写的字节数
 * 实现：每次读32位字，修改对应字节后写回内存，支持任意地址任意长度的块写
 */
void mem_write_block(uint32_t addr, uint8_t *buf, int len)
{
    int i;
    for (i = 0; i < len; i++)
    {
        uint32_t word_addr = (addr + i) & ~3; // 地址按4字节对齐
        uint32_t word = mem_read_32(word_addr); // 读出原32位字
        int offset = (addr + i) % 4; // 当前字节在32位字中的偏移
        uint32_t mask = ~(0xFF << (offset * 8)); // 清除对应字节的掩码
        word = (word & mask) | ( (uint32_t)buf[i] << (offset * 8) ); // 修改对应字节
        mem_write_32(word_addr, word); // 写回内存
    }
}

/*
 * 调试函数：打印流水线指令的详细信息，DEBUG模式下使用
 */
void print_op(Pipe_Op *op)
{
    if (op)
        printf("OP (PC=%08x inst=%08x) src1=R%d (%08x) src2=R%d (%08x) dst=R%d valid %d (%08x) br=%d taken=%d dest=%08x mem=%d addr=%08x\n",
                op->pc, op->instruction, op->reg_src1, op->reg_src1_value, op->reg_src2, op->reg_src2_value, op->reg_dst, op->reg_dst_value_ready,
                op->reg_dst_value, op->is_branch, op->branch_taken, op->branch_dest, op->is_mem, op->mem_addr);
    else
        printf("(null)\n");
}

/* 全局流水线状态变量 */
Pipe_State pipe;

/*
 * 功能：流水线初始化
 * 初始化ICache、DCache，清空流水线状态，设置PC初始值为MIPS程序入口地址0x00400000
 */
void pipe_init()
{
    icache_init(); // 初始化指令Cache
    dcache_init(); // 初始化数据Cache
    memset(&pipe, 0, sizeof(Pipe_State)); // 清空流水线状态
    pipe.PC = 0x00400000; // MIPS程序默认入口地址
}

/*
 * 功能：执行一个完整的流水线周期
 * 流水线阶段执行顺序：写回(WB) -> 访存(MEM) -> 执行(EX) -> 译码(ID) -> 取指(IF)
 * 反向执行的目的是让指令依次向后流动，避免新指令覆盖旧指令的问题
 * 最后处理分支恢复，冲刷流水线并更新PC
 */
void pipe_cycle()
{
#ifdef DEBUG
    printf("\n\n----\n\nPIPELINE:\n");
    printf("DCODE: "); print_op(pipe.decode_op);
    printf("EXEC : "); print_op(pipe.execute_op);
    printf("MEM  : "); print_op(pipe.mem_op);
    printf("WB   : "); print_op(pipe.wb_op);
    printf("\n");
#endif

    // 流水线阶段反向执行，从最后一个阶段开始
    pipe_stage_wb();      // 写回阶段
    pipe_stage_mem();     // 访存阶段
    pipe_stage_execute(); // 执行阶段
    pipe_stage_decode();  // 译码阶段
    pipe_stage_fetch();   // 取指阶段

    /* 处理分支恢复：分支选中时冲刷流水线，重定向PC */
    if (pipe.branch_recover) {
#ifdef DEBUG
        printf("branch recovery: new dest %08x flush %d stages\n", pipe.branch_dest, pipe.branch_flush);
#endif

        pipe.PC = pipe.branch_dest; // 设置新的PC为分支目标地址

        // 冲刷指定数量的流水线阶段
        if (pipe.branch_flush >= 2) { // 冲刷译码阶段
            if (pipe.decode_op) free(pipe.decode_op);
            pipe.decode_op = NULL;
        }

        if (pipe.branch_flush >= 3) { // 冲刷执行阶段
            if (pipe.execute_op) free(pipe.execute_op);
            pipe.execute_op = NULL;
        }

        if (pipe.branch_flush >= 4) { // 冲刷访存阶段
            if (pipe.mem_op) free(pipe.mem_op);
            pipe.mem_op = NULL;
        }

        if (pipe.branch_flush >= 5) { // 冲刷写回阶段
            if (pipe.wb_op) free(pipe.wb_op);
            pipe.wb_op = NULL;
        }

        // 清除分支恢复标记
        pipe.branch_recover = 0;
        pipe.branch_dest = 0;
        pipe.branch_flush = 0;

        stat_squash++; // 被冲刷的指令计数+1
    }
}

/*
 * 功能：调度分支恢复
 * 参数：flush - 需要冲刷的阶段数；dest - 分支目标地址
 * 实现：如果已经有分支恢复在调度中，就忽略本次（因为后面的分支是更旧的指令，优先级更低）
 * 否则设置分支恢复标记，等待当前周期所有阶段执行完成后统一处理
 */
void pipe_recover(int flush, uint32_t dest)
{
    /* 如果已经有恢复调度，说明是后面阶段的更旧指令发起的，优先级更高，直接返回 */
    if (pipe.branch_recover) return;

    /* 调度分支恢复，在当前周期所有阶段执行完成后处理 */
    pipe.branch_recover = 1;
    pipe.branch_flush = flush;
    pipe.branch_dest = dest;
}

/*
 * 功能：流水线写回阶段(WB)
 * 负责把执行结果写入目的寄存器，处理系统调用，回收指令Op内存
 */
void pipe_stage_wb()
{
    /* 如果当前阶段没有指令，直接返回 */
    if (!pipe.wb_op)
        return;

    /* 取出当前阶段的指令，清空阶段输入 */
    Pipe_Op *op = pipe.wb_op;
    pipe.wb_op = NULL;

    /* 如果指令有目的寄存器（且不是R0，R0恒为0），把结果写入寄存器堆 */
    if (op->reg_dst != -1 && op->reg_dst != 0) {
        pipe.REGS[op->reg_dst] = op->reg_dst_value;
#ifdef DEBUG
        printf("R%d = %08x\n", op->reg_dst, op->reg_dst_value);
#endif
    }

    /* 处理系统调用：如果是exit系统调用(0xA)，停止模拟器，打印Cache统计信息 */
    if (op->opcode == OP_SPECIAL && op->subop == SUBOP_SYSCALL) {
        if (op->reg_src1_value == 0xA) {
            pipe.PC = op->pc; /* 取指阶段会PC +=4，这里设置正确的停止PC */
            RUN_BIT = 0;
            icache_print_stats(); // 打印ICache统计
            dcache_print_stats(); // 打印DCache统计
        }
    }

    /* 释放指令Op的内存 */
    free(op);

    stat_inst_retire++; // 退休指令计数+1
}

/*
 * 功能：流水线访存阶段(MEM)
 * 负责load/store指令的内存访问，和DCache交互，处理Cache缺失
 * 完成内存访问后把指令传给写回阶段
 */
void pipe_stage_mem()
{
    static int mem_stall_counter = 0; // DCache缺失时的内存访问停顿计数器
    bool hit;

    /* 还有剩余停顿周期时，递减计数器直接返回，暂停处理当前指令 */
    if (mem_stall_counter > 0) {
        mem_stall_counter--;
        return;
    }

    /* 如果当前阶段没有指令，直接返回 */
    if (!pipe.mem_op)
        return;

    /* 取出当前阶段的指令 */
    Pipe_Op *op = pipe.mem_op;

    uint32_t val = 0;
    if (op->is_mem) // 如果是load/store指令
    {
        uint8_t buf[4];
        if(op->mem_write == 0) // 读内存（load指令）
        {
            // 访问DCache读数据
            hit = dcache_access(op->mem_addr, false, buf);
            if(!hit)
            {
                // Cache缺失，先读内存块加载到Cache
                mem_read_block(op->mem_addr, buf, 4);
                // 把4字节的buf拼接成32位的字先保存
                val = (buf[3] << 24) | (buf[2] << 16) | (buf[1] << 8) | buf[0];
                op->reg_dst_value = val;
                // 设置停顿周期
                mem_stall_counter = MEM_LATENCY - 1; // 本次访问已消耗1周期，剩余MEM_LATENCY-1个周期停顿
                return;
            }
            // 把4字节的buf拼接成32位的字
            val = (buf[3] << 24) | (buf[2] << 16) | (buf[1] << 8) | buf[0];
        }
        else // 写内存（store指令）
        {
            // 先读出原来的内存字，修改对应字节后写入
            uint32_t tmp_val = mem_read_32(op->mem_addr & ~3);
            buf[0] = (tmp_val >> 0) & 0xFF;
            buf[1] = (tmp_val >> 8) & 0xFF;
            buf[2] = (tmp_val >> 16) & 0xFF;
            buf[3] = (tmp_val >> 24) & 0xFF;

            // 访问DCache写数据
            hit = dcache_access(op->mem_addr, true, buf);
            if(!hit)
            {
                mem_stall_counter = MEM_LATENCY - 1; // 本次访问已消耗1周期，剩余MEM_LATENCY-1个周期停顿
                return;
            }
            // cache.c内部已经处理了写回内存的逻辑
        }
    }

    /* 根据指令类型处理load/store的字节/半字/字的读写 */
    switch (op->opcode) {
        case OP_LW:
        case OP_LH:
        case OP_LHU:
        case OP_LB:
        case OP_LBU:
            {
                /* 提取对应长度的值，处理符号扩展 */
                op->reg_dst_value_ready = 1;
                if (op->opcode == OP_LW) { // 加载字
                    op->reg_dst_value = val;
                }
                else if (op->opcode == OP_LH || op->opcode == OP_LHU) { // 加载半字
                    if (op->mem_addr & 2)
                        val = (val >> 16) & 0xFFFF;
                    else
                        val = val & 0xFFFF;

                    if (op->opcode == OP_LH) // 有符号半字，符号扩展
                        val |= (val & 0x8000) ? 0xFFFF8000 : 0;

                    op->reg_dst_value = val;
                }
                else if (op->opcode == OP_LB || op->opcode == OP_LBU) { // 加载字节
                    switch (op->mem_addr & 3) {
                        case 0:
                            val = val & 0xFF;
                            break;
                        case 1:
                            val = (val >> 8) & 0xFF;
                            break;
                        case 2:
                            val = (val >> 16) & 0xFF;
                            break;
                        case 3:
                            val = (val >> 24) & 0xFF;
                            break;
                    }

                    if (op->opcode == OP_LB) // 有符号字节，符号扩展
                        val |= (val & 0x80) ? 0xFFFFFF80 : 0;

                    op->reg_dst_value = val;
                }
            }
            break;

        case OP_SB: // 存储字节
            switch (op->mem_addr & 3) {
                case 0: val = (val & 0xFFFFFF00) | ((op->mem_value & 0xFF) << 0); break;
                case 1: val = (val & 0xFFFF00FF) | ((op->mem_value & 0xFF) << 8); break;
                case 2: val = (val & 0xFF00FFFF) | ((op->mem_value & 0xFF) << 16); break;
                case 3: val = (val & 0x00FFFFFF) | ((op->mem_value & 0xFF) << 24); break;
            }

            mem_write_32(op->mem_addr & ~3, val);
            break;

        case OP_SH: // 存储半字
#ifdef DEBUG
            printf("SH: addr %08x val %04x old word %08x\n", op->mem_addr, op->mem_value & 0xFFFF, val);
#endif
            if (op->mem_addr & 2)
                val = (val & 0x0000FFFF) | (op->mem_value) << 16;
            else
                val = (val & 0xFFFF0000) | (op->mem_value & 0xFFFF);
#ifdef DEBUG
            printf("new word %08x\n", val);
#endif

            mem_write_32(op->mem_addr & ~3, val);
            break;

        case OP_SW: // 存储字
            val = op->mem_value;
            mem_write_32(op->mem_addr & ~3, val);
            break;
    }

    /* 清空当前阶段输入，把指令传给写回阶段 */
    pipe.mem_op = NULL;
    pipe.wb_op = op;
}

/*
 * 功能：流水线执行阶段(EX)
 * 负责ALU运算、分支判断、乘法/除法多周期处理、数据旁路（转发）、流水线停顿判断
 * 完成执行后把指令传给访存阶段
 */
void pipe_stage_execute()
{
    /* 如果乘法/除法指令正在执行，递减剩余停顿周期 */
    if (pipe.multiplier_stall > 0)
        pipe.multiplier_stall--;

    /* 如果下游（访存阶段）有指令，说明流水线停顿，直接返回 */
    if (pipe.mem_op != NULL)
        return;

    /* 如果当前阶段没有指令，直接返回 */
    if (pipe.execute_op == NULL)
        return;

    /* 取出当前阶段的指令 */
    Pipe_Op *op = pipe.execute_op;

    /* 读取源寄存器值，实现数据旁路（转发），如果需要停顿则返回 */
    int stall = 0;
    // 处理源寄存器1的旁路
    if (op->reg_src1 != -1) {
        if (op->reg_src1 == 0) // R0恒为0
            op->reg_src1_value = 0;
        else if (pipe.mem_op && pipe.mem_op->reg_dst == op->reg_src1) { // 访存阶段的指令结果是当前源寄存器
            if (!pipe.mem_op->reg_dst_value_ready) // 结果还没准备好（比如load指令），需要停顿
                stall = 1;
            else
                op->reg_src1_value = pipe.mem_op->reg_dst_value; // 转发结果
        }
        else if (pipe.wb_op && pipe.wb_op->reg_dst == op->reg_src1) { // 写回阶段的指令结果是当前源寄存器
            op->reg_src1_value = pipe.wb_op->reg_dst_value; // 转发结果
        }
        else
            op->reg_src1_value = pipe.REGS[op->reg_src1]; // 从寄存器堆读
    }
    // 处理源寄存器2的旁路，逻辑同源寄存器1
    if (op->reg_src2 != -1) {
        if (op->reg_src2 == 0) // R0恒为0
            op->reg_src2_value = 0;
        else if (pipe.mem_op && pipe.mem_op->reg_dst == op->reg_src2) { // 访存阶段的指令结果是当前源寄存器
            if (!pipe.mem_op->reg_dst_value_ready) // 结果还没准备好，需要停顿
                stall = 1;
            else
                op->reg_src2_value = pipe.mem_op->reg_dst_value; // 转发结果
        }
        else if (pipe.wb_op && pipe.wb_op->reg_dst == op->reg_src2) { // 写回阶段的指令结果是当前源寄存器
            op->reg_src2_value = pipe.wb_op->reg_dst_value; // 转发结果
        }
        else
            op->reg_src2_value = pipe.REGS[op->reg_src2]; // 从寄存器堆读
    }

    /* 如果需要停顿（比如load后立即使用结果），直接返回，不处理当前指令 */
    if (stall)
        return;

    /* execute the op */
    switch (op->opcode) {
        case OP_SPECIAL:
            op->reg_dst_value_ready = 1;
            switch (op->subop) {
                case SUBOP_SLL:
                    op->reg_dst_value = op->reg_src2_value << op->shamt;
                    break;
                case SUBOP_SLLV:
                    op->reg_dst_value = op->reg_src2_value << op->reg_src1_value;
                    break;
                case SUBOP_SRL:
                    op->reg_dst_value = op->reg_src2_value >> op->shamt;
                    break;
                case SUBOP_SRLV:
                    op->reg_dst_value = op->reg_src2_value >> op->reg_src1_value;
                    break;
                case SUBOP_SRA:
                    op->reg_dst_value = (int32_t)op->reg_src2_value >> op->shamt;
                    break;
                case SUBOP_SRAV:
                    op->reg_dst_value = (int32_t)op->reg_src2_value >> op->reg_src1_value;
                    break;
                case SUBOP_JR:
                case SUBOP_JALR:
                    op->reg_dst_value = op->pc + 4;
                    op->branch_dest = op->reg_src1_value;
                    op->branch_taken = 1;
                    break;

                case SUBOP_MULT:
                    {
                        /* we set a result value right away; however, we will
                         * model a stall if the program tries to read the value
                         * before it's ready (or overwrite HI/LO). Also, if
                         * another multiply comes down the pipe later, it will
                         * update the values and re-set the stall cycle count
                         * for a new operation.
                         */
                        int64_t val = (int64_t)((int32_t)op->reg_src1_value) * (int64_t)((int32_t)op->reg_src2_value);
                        uint64_t uval = (uint64_t)val;
                        pipe.HI = (uval >> 32) & 0xFFFFFFFF;
                        pipe.LO = (uval >>  0) & 0xFFFFFFFF;

                        /* four-cycle multiplier latency */
                        pipe.multiplier_stall = 4;
                    }
                    break;
                case SUBOP_MULTU:
                    {
                        uint64_t val = (uint64_t)op->reg_src1_value * (uint64_t)op->reg_src2_value;
                        pipe.HI = (val >> 32) & 0xFFFFFFFF;
                        pipe.LO = (val >>  0) & 0xFFFFFFFF;

                        /* four-cycle multiplier latency */
                        pipe.multiplier_stall = 4;
                    }
                    break;

                case SUBOP_DIV:
                    if (op->reg_src2_value != 0) {

                        int32_t val1 = (int32_t)op->reg_src1_value;
                        int32_t val2 = (int32_t)op->reg_src2_value;
                        int32_t div, mod;

                        div = val1 / val2;
                        mod = val1 % val2;

                        pipe.LO = div;
                        pipe.HI = mod;
                    } else {
                        // really this would be a div-by-0 exception
                        pipe.HI = pipe.LO = 0;
                    }

                    /* 32-cycle divider latency */
                    pipe.multiplier_stall = 32;
                    break;

                case SUBOP_DIVU:
                    if (op->reg_src2_value != 0) {
                        pipe.HI = (uint32_t)op->reg_src1_value % (uint32_t)op->reg_src2_value;
                        pipe.LO = (uint32_t)op->reg_src1_value / (uint32_t)op->reg_src2_value;
                    } else {
                        /* really this would be a div-by-0 exception */
                        pipe.HI = pipe.LO = 0;
                    }

                    /* 32-cycle divider latency */
                    pipe.multiplier_stall = 32;
                    break;

                case SUBOP_MFHI:
                    /* stall until value is ready */
                    if (pipe.multiplier_stall > 0)
                        return;

                    op->reg_dst_value = pipe.HI;
                    break;
                case SUBOP_MTHI:
                    /* stall to respect WAW dependence */
                    if (pipe.multiplier_stall > 0)
                        return;

                    pipe.HI = op->reg_src1_value;
                    break;

                case SUBOP_MFLO:
                    /* stall until value is ready */
                    if (pipe.multiplier_stall > 0)
                        return;

                    op->reg_dst_value = pipe.LO;
                    break;
                case SUBOP_MTLO:
                    /* stall to respect WAW dependence */
                    if (pipe.multiplier_stall > 0)
                        return;

                    pipe.LO = op->reg_src1_value;
                    break;

                case SUBOP_ADD:
                case SUBOP_ADDU:
                    op->reg_dst_value = op->reg_src1_value + op->reg_src2_value;
                    break;
                case SUBOP_SUB:
                case SUBOP_SUBU:
                    op->reg_dst_value = op->reg_src1_value - op->reg_src2_value;
                    break;
                case SUBOP_AND:
                    op->reg_dst_value = op->reg_src1_value & op->reg_src2_value;
                    break;
                case SUBOP_OR:
                    op->reg_dst_value = op->reg_src1_value | op->reg_src2_value;
                    break;
                case SUBOP_NOR:
                    op->reg_dst_value = ~(op->reg_src1_value | op->reg_src2_value);
                    break;
                case SUBOP_XOR:
                    op->reg_dst_value = op->reg_src1_value ^ op->reg_src2_value;
                    break;
                case SUBOP_SLT:
                    op->reg_dst_value = ((int32_t)op->reg_src1_value <
                            (int32_t)op->reg_src2_value) ? 1 : 0;
                    break;
                case SUBOP_SLTU:
                    op->reg_dst_value = (op->reg_src1_value < op->reg_src2_value) ? 1 : 0;
                    break;
            }
            break;

        case OP_BRSPEC: // 特殊分支指令
            switch (op->subop) {
                case BROP_BLTZ: // 小于0则跳转
                case BROP_BLTZAL: // 小于0则跳转并链接
                    if ((int32_t)op->reg_src1_value < 0) op->branch_taken = 1;
                    break;

                case BROP_BGEZ: // 大于等于0则跳转
                case BROP_BGEZAL: // 大于等于0则跳转并链接
                    if ((int32_t)op->reg_src1_value >= 0) op->branch_taken = 1;
                    break;
            }
            break;

        case OP_BEQ: // 相等则跳转
            if (op->reg_src1_value == op->reg_src2_value) op->branch_taken = 1;
            break;

        case OP_BNE: // 不等则跳转
            if (op->reg_src1_value != op->reg_src2_value) op->branch_taken = 1;
            break;

        case OP_BLEZ: // 小于等于0则跳转
            if ((int32_t)op->reg_src1_value <= 0) op->branch_taken = 1;
            break;

        case OP_BGTZ: // 大于0则跳转
            if ((int32_t)op->reg_src1_value > 0) op->branch_taken = 1;
            break;

        case OP_ADDI: // 有符号立即数加法
        case OP_ADDIU: // 无符号立即数加法
            op->reg_dst_value_ready = 1;
            op->reg_dst_value = op->reg_src1_value + op->se_imm16;
            break;
        case OP_SLTI: // 有符号立即数小于置1
            op->reg_dst_value_ready = 1;
            op->reg_dst_value = (int32_t)op->reg_src1_value < (int32_t)op->se_imm16 ? 1 : 0;
            break;
        case OP_SLTIU: // 无符号立即数小于置1
            op->reg_dst_value_ready = 1;
            op->reg_dst_value = (uint32_t)op->reg_src1_value < (uint32_t)op->se_imm16 ? 1 : 0;
            break;
        case OP_ANDI: // 立即数按位与
            op->reg_dst_value_ready = 1;
            op->reg_dst_value = op->reg_src1_value & op->imm16;
            break;
        case OP_ORI: // 立即数按位或
            op->reg_dst_value_ready = 1;
            op->reg_dst_value = op->reg_src1_value | op->imm16;
            break;
        case OP_XORI: // 立即数按位异或
            op->reg_dst_value_ready = 1;
            op->reg_dst_value = op->reg_src1_value ^ op->imm16;
            break;
        case OP_LUI: // 加载立即数到高16位
            op->reg_dst_value_ready = 1;
            op->reg_dst_value = op->imm16 << 16;
            break;

        case OP_LW: // 加载字
        case OP_LH: // 加载半字
        case OP_LHU: // 加载半字无符号
        case OP_LB: // 加载字节
        case OP_LBU: // 加载字节无符号
            op->mem_addr = op->reg_src1_value + op->se_imm16; // 计算内存地址：基址+偏移
            break;

        case OP_SW: // 存储字
        case OP_SH: // 存储半字
        case OP_SB: // 存储字节
            op->mem_addr = op->reg_src1_value + op->se_imm16; // 计算内存地址：基址+偏移
            op->mem_value = op->reg_src2_value; // 要存储的值是源寄存器2的值
            break;
    }

    /* 如果分支被选中，调度分支恢复，冲刷3个阶段（取指/译码/执行） */
    if (op->branch_taken)
        pipe_recover(3, op->branch_dest);

    /* 清空当前阶段输入，把指令传给访存阶段 */
    pipe.execute_op = NULL;
    pipe.mem_op = op;
}

/*
 * 功能：流水线译码阶段(ID)
 * 负责对32位指令进行解码，提取操作码、源寄存器、目的寄存器、立即数、分支信息等
 * 完成译码后把指令传给执行阶段
 */
void pipe_stage_decode()
{
    /* 如果下游（执行阶段）有指令，流水线停顿，直接返回 */
    if (pipe.execute_op != NULL)
        return;

    /* 如果当前阶段没有指令，直接返回 */
    if (pipe.decode_op == NULL)
        return;

    /* 取出当前阶段的指令，清空阶段输入 */
    Pipe_Op *op = pipe.decode_op;
    pipe.decode_op = NULL;

    /* 拆分32位指令的各个字段 */
    uint32_t opcode = (op->instruction >> 26) & 0x3F; // 高6位是操作码
    uint32_t rs = (op->instruction >> 21) & 0x1F;     // 源寄存器1
    uint32_t rt = (op->instruction >> 16) & 0x1F;     // 源寄存器2/目的寄存器
    uint32_t rd = (op->instruction >> 11) & 0x1F;     // 目的寄存器（R型指令）
    uint32_t shamt = (op->instruction >> 6) & 0x1F;   // 移位量
    uint32_t funct1 = (op->instruction >> 0) & 0x1F;  // 功能码
    uint32_t funct2 = (op->instruction >> 0) & 0x3F;  // 功能码（6位）
    uint32_t imm16 = (op->instruction >> 0) & 0xFFFF; // 16位立即数
    uint32_t se_imm16 = imm16 | ((imm16 & 0x8000) ? 0xFFFF8000 : 0); // 符号扩展后的32位立即数
    uint32_t targ = (op->instruction & ((1UL << 26) - 1)) << 2; // 跳转指令的目标地址偏移

    op->opcode = opcode;
    op->imm16 = imm16;
    op->se_imm16 = se_imm16;
    op->shamt = shamt;

    /* 根据操作码解码指令 */
    switch (opcode) {
        case OP_SPECIAL: // R型指令
            /* 所有SPECIAL类指令都是R型，使用ALU和两个源寄存器 */
            op->reg_src1 = rs;
            op->reg_src2 = rt;
            op->reg_dst = rd;
            op->subop = funct2;
            if (funct2 == SUBOP_SYSCALL) { // 系统调用
                op->reg_src1 = 2; // 系统调用号放在v0(R2)
                op->reg_src2 = 3; // 参数放在v1(R3)
            }
            if (funct2 == SUBOP_JR || funct2 == SUBOP_JALR) { // 寄存器跳转指令
                op->is_branch = 1;
                op->branch_cond = 0; // 无条件跳转
            }

            break;

        case OP_BRSPEC: // 特殊分支指令
            op->is_branch = 1;
            op->reg_src1 = rs;
            op->reg_src2 = rt;
            op->is_branch = 1;
            op->branch_cond = 1; /* 条件分支 */
            op->branch_dest = op->pc + 4 + (se_imm16 << 2); // 分支目标地址：PC+4 + 偏移*4
            op->subop = rt;
            if (rt == BROP_BLTZAL || rt == BROP_BGEZAL) { // 带链接的分支
                /* 链接寄存器R31 */
                op->reg_dst = 31;
                op->reg_dst_value = op->pc + 4; // 返回地址是下一条指令地址
                op->reg_dst_value_ready = 1;
            }
            break;

        case OP_JAL: // 跳转并链接
            op->reg_dst = 31; // 链接寄存器R31
            op->reg_dst_value = op->pc + 4; // 返回地址
            op->reg_dst_value_ready = 1;
            op->branch_taken = 1; // 无条件跳转
            /* 跳转到J */
        case OP_J: // 无条件跳转
            op->is_branch = 1;
            op->branch_cond = 0; // 无条件
            op->branch_taken = 1;
            op->branch_dest = (op->pc & 0xF0000000) | targ; // 跳转目标地址：PC高4位 + 偏移*4
            break;

        case OP_BEQ: // 相等跳转
        case OP_BNE: // 不等跳转
        case OP_BLEZ: // 小于等于0跳转
        case OP_BGTZ: // 大于0跳转
            /* 普通条件分支，在执行阶段判断是否跳转 */
            op->is_branch = 1;
            op->branch_cond = 1; // 条件分支
            op->branch_dest = op->pc + 4 + (se_imm16 << 2); // 分支目标地址
            op->reg_src1 = rs;
            op->reg_src2 = rt;
            break;

        case OP_ADDI: // 有符号立即数加
        case OP_ADDIU: // 无符号立即数加
        case OP_SLTI: // 有符号立即数小于置1
        case OP_SLTIU: // 无符号立即数小于置1
            /* I型ALU指令，符号扩展立即数 */
            op->reg_src1 = rs;
            op->reg_dst = rt;
            break;

        case OP_ANDI: // 立即数与
        case OP_ORI: // 立即数或
        case OP_XORI: // 立即数异或
        case OP_LUI: // 加载立即数到高16位
            /* I型ALU指令，无符号扩展立即数 */
            op->reg_src1 = rs;
            op->reg_dst = rt;
            break;

        case OP_LW: // 加载字
        case OP_LH: // 加载半字
        case OP_LHU: // 加载半字无符号
        case OP_LB: // 加载字节
        case OP_LBU: // 加载字节无符号
        case OP_SW: // 存储字
        case OP_SH: // 存储半字
        case OP_SB: // 存储字节
            /* 内存访问指令 */
            op->is_mem = 1;
            op->reg_src1 = rs;
            if (opcode == OP_LW || opcode == OP_LH || opcode == OP_LHU || opcode == OP_LB || opcode == OP_LBU) {
                /* 读内存（load） */
                op->mem_write = 0;
                op->reg_dst = rt; // 加载到rt寄存器
            }
            else {
                /* 写内存（store） */
                op->mem_write = 1;
                op->reg_src2 = rt; // 要存储的值在rt寄存器
            }
            break;
    }

    /* 寄存器读取和旁路会在执行阶段处理 */

    /* 把指令传给执行阶段 */
    pipe.execute_op = op;
}

/*
 * 功能：流水线取指阶段(IF)
 * 负责从ICache中读取指令，处理ICache缺失导致的流水线停顿
 * 完成取指后把指令传给译码阶段
 */
void pipe_stage_fetch()
{
    static int mem_stall_counter = 0; // ICache缺失时的内存访问停顿计数器
    
    /* 还有剩余停顿周期时，递减计数器直接返回，不取下一条指令 */
    if (mem_stall_counter > 0) {
        mem_stall_counter--;
        return;
    }

    /* 如果下游（译码阶段）有指令，流水线停顿，直接返回 */
    if (pipe.decode_op != NULL)
        return;

    /* 分配新的指令Op结构，初始化 */
    Pipe_Op *op = malloc(sizeof(Pipe_Op));
    memset(op, 0, sizeof(Pipe_Op));
    op->reg_src1 = op->reg_src2 = op->reg_dst = -1;

    bool hit;
    // 访问ICache读取4字节指令
    hit = icache_access(pipe.PC, (uint8_t *)&op->instruction);
    if (!hit)
    {
        free(op); // 缺失时取消本次取指，等停顿结束后重新取
        mem_stall_counter = MEM_LATENCY - 1; // 本次访问已消耗1周期，剩余MEM_LATENCY-1个周期停顿
        return;
    }

    op->pc = pipe.PC;
    pipe.decode_op = op; // 把指令传给译码阶段
    pipe.PC = pipe.PC + 4; // 命中时更新PC

    stat_inst_fetch++; // 取指计数+1
}
