#ifndef _PIPE_H_
#define _PIPE_H_

#include "shell.h"

/*
 * Pipeline Op结构体：表示流水线中流动的指令
 * 包含指令的所有信息：PC、指令编码、操作数、目的寄存器、分支信息、内存访问信息等
 * 随着指令在流水线各阶段流动，信息会逐步填充完整
 */
typedef struct Pipe_Op {
    uint32_t pc;                // 指令的PC地址
    uint32_t instruction;       // 原始32位指令编码
    int opcode, subop;          // 解码后的操作码和子操作码

    uint32_t imm16, se_imm16;   // 16位立即数和符号扩展后的32位立即数
    int shamt;                  // 移位指令的移位量

    /* 源寄存器信息 */
    int reg_src1, reg_src2;     // 源寄存器编号，-1表示没有该源寄存器
    uint32_t reg_src1_value, reg_src2_value; // 源寄存器的值

    /* 内存访问信息 */
    int is_mem;                 // 是否是load/store指令
    uint32_t mem_addr;          // 内存访问地址
    int mem_write;              // 是否是写内存操作（store）
    uint32_t mem_value;         // 要写入内存的值，或者从内存读出的值

    /* 目的寄存器信息 */
    int reg_dst;                // 目的寄存器编号，-1表示没有目的寄存器
    uint32_t reg_dst_value;     // 要写入目的寄存器的值
    int reg_dst_value_ready;    // 目的寄存器的值是否已经准备好

    /* 分支跳转信息 */
    int is_branch;              // 是否是分支/跳转指令
    uint32_t branch_dest;       // 分支目标地址
    int branch_cond;            // 是否是条件分支
    int branch_taken;           // 分支是否被选中
    int is_link;                // 是否是链接类指令（jal, bltzal等）
    int link_reg;               // 要写入返回地址的寄存器（通常是$31）

} Pipe_Op;

/*
 * 流水线状态结构体：保存整个流水线的当前状态
 * 包含各阶段的指令、寄存器堆、PC、分支恢复信息、乘法器停顿信息等
 */
typedef struct Pipe_State {
    /* 各阶段输入的指令，NULL表示该阶段没有指令 */
    Pipe_Op *decode_op, *execute_op, *mem_op, *wb_op;

    /* 寄存器堆：32个通用寄存器 + HI/LO寄存器 */
    uint32_t REGS[32];
    uint32_t HI, LO;

    uint32_t PC;                // 取指阶段的PC值

    /* 分支恢复信息：分支选中时用来重定向PC和冲刷流水线 */
    int branch_recover;         // 置1表示需要加载新的PC进行分支恢复
    uint32_t branch_dest;       // 分支恢复后的新PC
    int branch_flush;           // 需要冲刷的流水线阶段数：1=取指，2=取指/译码，以此类推

    /* 乘法器停顿信息：乘法/除法指令需要多周期完成，这里记录剩余停顿周期数 */
    int multiplier_stall;       // HI/LO寄存器就绪前的剩余周期数

} Pipe_State;

extern Pipe_State pipe;         // 全局流水线状态变量

void pipe_init();               // 流水线初始化
void pipe_cycle();              // 执行一个流水线周期
void pipe_recover(int flush, uint32_t dest); // 分支恢复接口，冲刷指定阶段，设置新PC

/* 流水线五个阶段的实现函数 */
void pipe_stage_fetch();        // 取指阶段
void pipe_stage_decode();       // 译码阶段
void pipe_stage_execute();      // 执行阶段
void pipe_stage_mem();          // 访存阶段
void pipe_stage_wb();           // 写回阶段

#endif
