/***************************************************************/
/*                                                             */
/*   MIPS-32 Instruction Level Simulator                       */
/*                                                             */
/*   Computer Architecture - Professor Onur Mutlu              */
/*                                                             */
/***************************************************************/

/* !!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!! */
/*          DO NOT MODIFY THIS FILE!                            */
/*          You should only change sim.c!                       */
/* !!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!! */

#ifndef _SIM_SHELL_H_
#define _SIM_SHELL_H_

#include <stdint.h>

#define FALSE 0
#define TRUE  1

extern int RUN_BIT;	// 运行位，为1时模拟器运行，为0时停止

/* 内存读写接口：只有Cache模块会调用这些函数访问底层主存 */
uint32_t mem_read_32(uint32_t address); // 从指定地址读取32位字
void     mem_write_32(uint32_t address, uint32_t value); // 向指定地址写入32位字

/* 模拟器统计变量 */
extern uint32_t stat_cycles;        // 总运行周期数
extern uint32_t stat_inst_retire;   // 退休指令数（完成执行的指令数）
extern uint32_t stat_inst_fetch;    // 取到的指令数
extern uint32_t stat_squash;        // 被冲刷的指令数（分支预测错误等原因）

#endif
