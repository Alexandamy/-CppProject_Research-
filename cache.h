#ifndef CACHE_H
#define CACHE_H
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>

/*
 * Cache整体参数说明：
 * 采用哈佛结构，独立的指令Cache(ICache)和数据Cache(DCache)
 * 地址划分规则：32位地址 = 标签(tag) + 组索引(set index) + 块内偏移(offset)
 */

// I‑Cache：8KB 4路组相联，块大小32B，共64组
// 总块数 = 8KB / 32B = 256块，每组4块 => 组数 = 256 / 4 = 64
// 地址划分：offset=5bit(32B)，index=6bit(64组)，tag=32-5-6=21bit
#define ICACHE_SETS     64
#define ICACHE_WAYS     4
#define ICACHE_BLOCK    32

// D‑Cache：64KB 8路组相联，块大小32B，共256组
// 总块数 = 64KB / 32B = 2048块，每组8块 => 组数 = 2048 / 8 = 256
// 地址划分：offset=5bit(32B)，index=8bit(256组)，tag=32-5-8=19bit
#define DCACHE_SETS     256
#define DCACHE_WAYS     8
#define DCACHE_BLOCK    32

#define MEM_LATENCY     50  // 内存访问延迟，单位：周期

// Cache行结构体：每个组内的每一路对应一个Cache行
typedef struct {
    bool valid;     // 有效位：标记该Cache行是否存放有效数据
    bool dirty;     // 脏位：标记该Cache行数据是否被修改过（与主存不一致）
    uint32_t tag;   // 标签：对应内存地址的高位，用来匹配同一组内的不同内存块
    uint8_t data[32];// 数据块：存放32字节的内存数据
    int age;        // LRU年龄计数器：值越大表示该路越久未被访问，用于LRU替换策略
} CacheLine;

// ICache结构体
typedef struct{
    CacheLine sets[ICACHE_SETS][ICACHE_WAYS]; // 所有Cache行：组数 * 路数
    uint32_t hit_cnt;     // 命中次数统计
    uint32_t miss_cnt;    // 缺失次数统计
} ICache;

// DCache结构体
typedef struct{
    CacheLine sets[DCACHE_SETS][DCACHE_WAYS]; // 所有Cache行：组数 * 路数
    uint32_t hit_cnt;     // 命中次数统计
    uint32_t miss_cnt;    // 缺失次数统计
} DCache;

extern ICache icache;
extern DCache dcache;

// pipe.c实现的内存块读写接口：Cache缺失时调用，读写整个32字节块
extern void mem_read_block(uint32_t addr, uint8_t *buf, int len);
extern void mem_write_block(uint32_t addr, uint8_t *buf, int len);

// Cache初始化接口：重置所有Cache行，清空统计计数
void icache_init(void);
void dcache_init(void);

// Cache访问接口：
// icache_access: 用PC访问ICache，读取4字节指令到out_data，返回true表示命中，false表示缺失
// dcache_access: 用地址访问DCache，is_write为true是写操作，data是读写的数据，返回true表示命中，false表示缺失
bool icache_access(uint32_t pc, uint8_t *out_data);
bool dcache_access(uint32_t addr, bool is_write, uint8_t *data);

// 打印Cache统计信息：总访问次数、命中、缺失、命中率
void icache_print_stats(void);
void dcache_print_stats(void);

#endif
