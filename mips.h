#ifndef _MIPS_H_
#define _MIPS_H_

/*
 * MIPS指令集操作码定义
 * 分为三类：SPECIAL类（opcode=0，用funct字段区分指令）、
 * BRSPEC类（opcode=1，分支特殊类）、其他主操作码
 */

/* SPECIAL类指令，opcode=0x00，由funct字段区分 */
#define OP_SPECIAL 0x00
#define SUBOP_SLL 0x0      // 逻辑左移
#define SUBOP_SRL 0x2      // 逻辑右移
#define SUBOP_SRA 0x3      // 算术右移
#define SUBOP_SLLV 0x4     // 寄存器值逻辑左移
#define SUBOP_SRLV 0x6     // 寄存器值逻辑右移
#define SUBOP_SRAV 0x7     // 寄存器值算术右移
#define SUBOP_JR   0x8     // 寄存器跳转
#define SUBOP_JALR 0x9     // 寄存器跳转并链接
#define SUBOP_SYSCALL 0xc  // 系统调用
#define SUBOP_MULT 0x18    // 有符号乘法
#define SUBOP_MULTU 0x19   // 无符号乘法
#define SUBOP_DIV  0x1a    // 有符号除法
#define SUBOP_DIVU 0x1b    // 无符号除法
#define SUBOP_ADD  0x20    // 有符号加法
#define SUBOP_ADDU 0x21    // 无符号加法
#define SUBOP_SUB  0x22    // 有符号减法
#define SUBOP_SUBU 0x23    // 无符号减法
#define SUBOP_AND  0x24    // 按位与
#define SUBOP_OR   0x25    // 按位或
#define SUBOP_XOR  0x26    // 按位异或
#define SUBOP_NOR  0x27    // 按位或非
#define SUBOP_SLT  0x2A    // 有符号小于置1
#define SUBOP_SLTU 0x2B    // 无符号小于置1

#define SUBOP_MFHI 0x10    // 从HI寄存器读
#define SUBOP_MTHI 0x11    // 写HI寄存器
#define SUBOP_MFLO 0x12    // 从LO寄存器读
#define SUBOP_MTLO 0x13    // 写LO寄存器

/* BRSPEC类指令，opcode=0x01，由rt字段区分 */
#define OP_BRSPEC 0x01 /* 特殊分支指令 */
#define BROP_BLTZ 0x00     // 小于0则跳转
#define BROP_BGEZ 0x1      // 大于等于0则跳转
#define BROP_BLTZAL 0x10   // 小于0则跳转并链接
#define BROP_BGEZAL 0x11   // 大于等于0则跳转并链接

/* 主操作码定义 */
#define OP_J     0x02      // 无条件跳转
#define OP_JAL   0x03      // 跳转并链接
#define OP_BEQ   0x04      // 相等则跳转
#define OP_BNE   0x05      // 不等则跳转
#define OP_BLEZ  0x06      // 小于等于0则跳转
#define OP_BGTZ  0x07      // 大于0则跳转
#define OP_ADDI  0x08      // 有符号立即数加法
#define OP_ADDIU 0x09      // 无符号立即数加法
#define OP_SLTI  0x0a      // 有符号立即数小于置1
#define OP_SLTIU 0x0b      // 无符号立即数小于置1
#define OP_ANDI  0x0c      // 立即数按位与
#define OP_ORI   0x0d      // 立即数按位或
#define OP_XORI  0x0e      // 立即数按位异或
#define OP_LUI   0x0f      // 加载立即数到高16位
#define OP_LB    0x20      // 加载字节（有符号扩展）
#define OP_LH    0x21      // 加载半字（有符号扩展）
#define OP_LW    0x23      // 加载字
#define OP_LBU   0x24      // 加载字节（无符号扩展）
#define OP_LHU   0x25      // 加载半字（无符号扩展）
#define OP_SB    0x28      // 存储字节
#define OP_SH    0x29      // 存储半字
#define OP_SW    0x2b      // 存储字

#endif
