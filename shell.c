/***************************************************************/
/*                                                             */
/*   MIPS-32 Instruction Level Simulator                       */
/*                                                             */
/***************************************************************/

/* !!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!! */
/*          DO NOT MODIFY THIS FILE!                            */
/* !!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!! */

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "shell.h"
#include "pipe.h"
#include "cache.h"

/***************************************************************/
/* 模拟器统计变量                                               */
/***************************************************************/

uint32_t stat_cycles      = 0;    // 模拟器运行总周期数
uint32_t stat_inst_retire = 0;    // 成功退休（执行完成）的指令总数
uint32_t stat_inst_fetch  = 0;    // 取指阶段取到的指令总数
uint32_t stat_squash      = 0;    // 被冲刷的指令数（分支预测错误等原因丢弃的指令）

/***************************************************************/
/* 主存定义：MIPS地址空间分为多个内存区域                         */
/***************************************************************/

#define MEM_DATA_START  0x10000000  // 数据段起始地址
#define MEM_DATA_SIZE   0x00100000  // 数据段大小1MB
#define MEM_TEXT_START  0x00400000  // 代码段起始地址（程序入口地址）
#define MEM_TEXT_SIZE   0x00100000  // 代码段大小1MB
#define MEM_STACK_START 0x7ff00000  // 栈段起始地址
#define MEM_STACK_SIZE  0x00100000  // 栈段大小1MB
#define MEM_KDATA_START 0x90000000  // 内核数据段起始地址
#define MEM_KDATA_SIZE  0x00100000  // 内核数据段大小1MB
#define MEM_KTEXT_START 0x80000000  // 内核代码段起始地址
#define MEM_KTEXT_SIZE  0x00100000  // 内核代码段大小1MB

/* 内存区域结构体 */
typedef struct {
    uint32_t start, size;   // 区域起始地址和大小
    uint8_t *mem;           // 指向该区域内存的指针
} mem_region_t;

/* 全局内存区域数组：包含所有5个内存区域 */
mem_region_t MEM_REGIONS[] = {
    { MEM_TEXT_START, MEM_TEXT_SIZE, NULL },
    { MEM_DATA_START, MEM_DATA_SIZE, NULL },
    { MEM_STACK_START, MEM_STACK_SIZE, NULL },
    { MEM_KDATA_START, MEM_KDATA_SIZE, NULL },
    { MEM_KTEXT_START, MEM_KTEXT_SIZE, NULL }
};

#define MEM_NREGIONS (sizeof(MEM_REGIONS)/sizeof(mem_region_t)) // 内存区域总数

int RUN_BIT = TRUE; // 模拟器运行位：为TRUE时运行，为FALSE时停止

/***************************************************************/
/*                                                             */
/* Procedure: mem_read_32                                      */
/*                                                             */
/* Purpose: 从指定内存地址读取32位字，支持所有内存区域           */
/*                                                             */
/***************************************************************/
uint32_t mem_read_32(uint32_t address)
{
    int i;
    // 遍历所有内存区域，找到地址所属的区域
    for (i = 0; i < MEM_NREGIONS; i++) {
        if (address >= MEM_REGIONS[i].start &&
                address < (MEM_REGIONS[i].start + MEM_REGIONS[i].size)) {
            uint32_t offset = address - MEM_REGIONS[i].start;

            // 小端模式：低地址存低字节，高地址存高字节
            return
                (MEM_REGIONS[i].mem[offset+3] << 24) |
                (MEM_REGIONS[i].mem[offset+2] << 16) |
                (MEM_REGIONS[i].mem[offset+1] <<  8) |
                (MEM_REGIONS[i].mem[offset+0] <<  0);
        }
    }

    return 0; // 地址不在任何区域，返回0
}

/***************************************************************/
/*                                                             */
/* Procedure: mem_write_32                                     */
/*                                                             */
/* Purpose: 向指定内存地址写入32位字，支持所有内存区域           */
/*                                                             */
/***************************************************************/
void mem_write_32(uint32_t address, uint32_t value)
{
    int i;
    // 遍历所有内存区域，找到地址所属的区域
    for (i = 0; i < MEM_NREGIONS; i++) {
        if (address >= MEM_REGIONS[i].start &&
                address < (MEM_REGIONS[i].start + MEM_REGIONS[i].size)) {
            uint32_t offset = address - MEM_REGIONS[i].start;

            // 小端模式：把32位字拆分成4字节写入对应地址
            MEM_REGIONS[i].mem[offset+3] = (value >> 24) & 0xFF;
            MEM_REGIONS[i].mem[offset+2] = (value >> 16) & 0xFF;
            MEM_REGIONS[i].mem[offset+1] = (value >>  8) & 0xFF;
            MEM_REGIONS[i].mem[offset+0] = (value >>  0) & 0xFF;
            return;
        }
    }
}

/***************************************************************/
/*                                                             */
/* Procedure : help                                            */
/*                                                             */
/* Purpose   : 打印模拟器支持的所有命令帮助信息                 */
/*                                                             */
/***************************************************************/
void help() {                                                    
  printf("----------------MIPS ISIM Help-----------------------\n");
  printf("go                     -  运行程序直到结束              \n");
  printf("run n                  -  执行n个周期的指令               \n");
  printf("rdump(rd)              -  打印所有寄存器和统计信息         \n");
  printf("mdump low high         -  打印[low, high]地址范围内的内存   \n");
  printf("input reg_no reg_value -  设置寄存器reg_no的值为reg_value  \n");
  printf("?                      -  显示帮助菜单                    \n");
  printf("quit                   -  退出模拟器                      \n\n");
  printf("c                      -  打印Cache统计信息                \n");
}

/***************************************************************/
/*                                                             */
/* Procedure : cycle                                           */
/*                                                             */
/* Purpose   : 执行一个流水线周期                              */
/*                                                             */
/***************************************************************/
void cycle() {                                                
  pipe_cycle(); // 调用流水线周期执行函数

  stat_cycles++; // 总周期数+1
}

/***************************************************************/
/*                                                             */
/* Procedure : run n                                           */
/*                                                             */
/* Purpose   : 执行指定数量的周期，模拟器停止则提前退出        */
/*                                                             */
/***************************************************************/
void run(int num_cycles) {                                      
  int i;

  if (RUN_BIT == FALSE) {
    printf("Can't simulate, Simulator is halted\n\n");
    return;
  }

  printf("Simulating for %d cycles...\n\n", num_cycles);
  for (i = 0; i < num_cycles; i++) {
    if (RUN_BIT == FALSE) {
	    printf("Simulator halted\n\n");
	    break;
    }
    cycle(); // 执行一个周期
  }
}

/***************************************************************/
/*                                                             */
/* Procedure : go                                              */
/*                                                             */
/* Purpose   : 持续运行模拟器，直到RUN_BIT被置为0（程序结束）   */
/*                                                             */
/***************************************************************/
void go() {                                                     
  if (RUN_BIT == FALSE) {
    printf("Can't simulate, Simulator is halted\n\n");
    return;
  }

  printf("Simulating...\n\n");
  while (RUN_BIT)
    cycle(); // 循环执行周期直到模拟器停止
  printf("Simulator halted\n\n");
}

/***************************************************************/ 
/*                                                             */
/* Procedure : rdump                                           */
/*                                                             */
/* Purpose   : 打印所有寄存器值和模拟器统计信息                 */
/*                                                             */
/***************************************************************/
void rdump() {
    int i;

    printf("PC: 0x%08x\n", pipe.PC); // 打印当前PC值

    // 打印所有32个通用寄存器
    for (i = 0; i < 32; i++) {
        printf("R%d: 0x%08x\n", i, pipe.REGS[i]);
    }

    // 打印HI/LO寄存器
    printf("HI: 0x%08x\n", pipe.HI);
    printf("LO: 0x%08x\n", pipe.LO);
    // 打印统计信息
    printf("Cycles: %u\n", stat_cycles);
    printf("FetchedInstr: %u\n", stat_inst_fetch);
    printf("RetiredInstr: %u\n", stat_inst_retire);
    printf("IPC: %0.3f\n", ((float) stat_inst_retire) / stat_cycles); // 指令每周期数
    printf("Flushes: %u\n", stat_squash);
}

/***************************************************************/ 
/*                                                             */
/* Procedure : mdump                                           */
/*                                                             */
/* Purpose   : 打印指定地址范围内的内存内容，按4字节对齐打印    */
/*                                                             */
/***************************************************************/
void mdump(int start, int stop) {          
  int address;

  printf("\nMemory content [0x%08x..0x%08x] :\n", start, stop);
  printf("-------------------------------------\n");
  // 按4字节为单位打印内存
  for (address = start; address <= stop; address += 4)
    printf("  0x%08x (%d) : 0x%08x\n", address, address, mem_read_32(address));
  printf("\n");
}

/***************************************************************/
/*                                                             */
/* Procedure : get_command                                     */
/*                                                             */
/* Purpose   : 读取用户输入命令，执行对应的操作                 */
/*                                                             */
/***************************************************************/
void get_command() {
  char buffer[20];
  int start, stop, cycles;
  int register_no, register_value;

  printf("MIPS-SIM> ");

  if (scanf("%s", buffer) == EOF)
      exit(0);

  printf("\n");

  // 根据命令首字符处理不同操作
  switch(buffer[0]) {
  case 'G':
  case 'g':
    go(); // 运行到结束
    break;

  case 'M':
  case 'm':
    if (scanf("%i %i", &start, &stop) != 2)
        break;

    mdump(start, stop); // 打印内存
    break;

  case '?':
    help(); // 显示帮助
    break;
  case 'Q':
  case 'q':
    printf("Bye.\n");
    exit(0); // 退出模拟器

  case 'R':
  case 'r':
    if (buffer[1] == 'd' || buffer[1] == 'D')
        rdump(); // 打印寄存器
    else {
	    if (scanf("%d", &cycles) != 1) break;
	    run(cycles); // 运行指定周期
    }
    break;

  case 'I':
  case 'i':
   if (scanf("%i %i", &register_no, &register_value) != 2)
      break;
   
   printf("%i %i\n", register_no, register_value);
   pipe.REGS[register_no] = register_value; // 设置通用寄存器值
   break;
   
  case 'H':
  case 'h':
   if (scanf("%i", &register_value) != 1)
      break;

   pipe.HI = register_value;  // 设置HI寄存器值
   break;
  
  case 'L':
  case 'l':
   if (scanf("%i", &register_value) != 1)
      break;

   pipe.LO = register_value;  // 设置LO寄存器值
   break;
  case 'C':
  case 'c':
    icache_print_stats(); // 打印ICache统计
    dcache_print_stats(); // 打印DCache统计
    break;

  default:
    printf("Invalid Command\n");
    break;
  }
}

/***************************************************************/
/*                                                             */
/* Procedure : init_memory                                     */
/*                                                             */
/* Purpose   : 初始化所有内存区域，分配内存并清零               */
/*                                                             */
/***************************************************************/
void init_memory() {                                           
    int i;
    // 遍历所有内存区域，分配内存并初始化为0
    for (i = 0; i < MEM_NREGIONS; i++) {
        MEM_REGIONS[i].mem = malloc(MEM_REGIONS[i].size);
        memset(MEM_REGIONS[i].mem, 0, MEM_REGIONS[i].size);
    }
}

/**************************************************************/
/*                                                            */
/* Procedure : load_program                                   */
/*                                                            */
/* Purpose   : 加载二进制程序文件到代码段内存                 */
/*                                                            */
/**************************************************************/
void load_program(char *program_filename) {                   
  FILE * prog;
  int ii, word;

  /* 打开程序文件 */
  prog = fopen(program_filename, "r");
  if (prog == NULL) {
    printf("Error: Can't open program file %s\n", program_filename);
    exit(-1);
  }

  /* 读取程序的每个32位字，写入代码段内存 */
  ii = 0;
  while (fscanf(prog, "%x\n", &word) != EOF) {
    mem_write_32(MEM_TEXT_START + ii, word);
    ii += 4; // 每个字4字节，地址加4
  }

  printf("Read %d words from program into memory.\n\n", ii/4);
}

/************************************************************/
/*                                                          */
/* Procedure : initialize                                   */
/*                                                          */
/* Purpose   : 模拟器初始化：初始化内存、流水线、加载程序    */
/*                                                          */
/************************************************************/
void initialize(char *program_filename, int num_prog_files) { 
  int i;

  init_memory(); // 初始化内存
  pipe_init();   // 初始化流水线和Cache
  // 加载所有程序文件
  for ( i = 0; i < num_prog_files; i++ ) {
    load_program(program_filename);
    while(*program_filename++ != '\0'); // 移动到下一个文件名
  }
    
  RUN_BIT = TRUE; // 设置模拟器为运行状态
}

/***************************************************************/
/*                                                             */
/* Procedure : main                                            */
/*                                                             */
/* Purpose   : 模拟器主函数，解析命令行参数，初始化模拟器，进入命令循环 */
/*                                                             */
/***************************************************************/
int main(int argc, char *argv[]) {                              

  /* 命令行参数检查：需要至少一个程序文件作为参数 */
  if (argc < 2) {
    printf("Error: usage: %s <program_file_1> <program_file_2> ...\n",
           argv[0]);
    exit(1);
  }

  printf("MIPS Simulator\n\n");

  initialize(argv[1], argc - 1); // 初始化模拟器，加载程序

  // 进入命令处理循环，等待用户输入命令
  while (1)
    get_command();
    
}
