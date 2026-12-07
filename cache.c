#include "cache.h"
#include <string.h>

// 全局ICache和DCache实例
ICache icache;//指令缓存
DCache dcache;//数据缓存
//age（LRU 年龄）
/*
 * 功能：ICache初始化
 * 遍历所有ICache的组和路，重置所有Cache行的有效位、脏位、tag、age为0，清空数据块
 * 同时重置命中和缺失统计计数
 */
void icache_init(void)
{
    // 遍历所有组
    for(int s = 0; s < ICACHE_SETS; s++)
    {
        // 遍历组内所有路
        for(int w = 0; w < ICACHE_WAYS; w++)
        {
            icache.sets[s][w].valid = false;
            icache.sets[s][w].dirty = false;
            icache.sets[s][w].tag = 0;
            icache.sets[s][w].age = 0;
            memset(icache.sets[s][w].data, 0, 32);
        }
    }
    icache.hit_cnt = 0;
    icache.miss_cnt = 0;
}

/*
 * 功能：DCache初始化
 * 逻辑和ICache初始化一致，遍历所有DCache的组和路，重置所有Cache行参数，清空统计计数
 */
void dcache_init(void)
{
    // 遍历所有256组
    for(int s = 0; s < DCACHE_SETS; s++)
    {
        // 遍历组内所有8路
        for(int w = 0; w < DCACHE_WAYS; w++)
        {
            dcache.sets[s][w].valid = false;
            dcache.sets[s][w].dirty = false;
            dcache.sets[s][w].tag = 0;
            dcache.sets[s][w].age = 0;
            memset(dcache.sets[s][w].data, 0, 32);
        }
    }
    dcache.hit_cnt = 0;
    dcache.miss_cnt = 0;
}

/*
 * 功能：ICache访问接口
 * 参数：pc - 要访问的指令地址；out_data - 存放读取到的4字节指令的缓冲区
 * 返回值：true表示命中，false表示缺失
 */
bool icache_access(uint32_t pc, uint8_t *out_data)
{
    // 32位地址拆分：低5位是块内偏移，对应32B块大小
    uint32_t offset = pc & 0x1F;
    // 接下来6位是组索引，对应64组，找到对应的组
    uint32_t set_idx = (pc >> 5) & 0x3F;
    // 剩下的高21位是标签，用来匹配组内的Cache行
    uint32_t tag = pc >> 11;
    // 指向对应组的首地址
    CacheLine *set = icache.sets[set_idx];

    int hit_way = -1;
    // 遍历组内所有4路，查找是否有匹配的有效Cache行
    for(int w = 0; w < ICACHE_WAYS; w++)
    {
        if(set[w].valid && set[w].tag == tag)
        {
            hit_way = w;
            break;
        }
    }

    // 命中处理
    if(hit_way != -1)
    {
        // 命中计数+1
        icache.hit_cnt++;
        // 从命中的Cache行对应偏移处拷贝4字节指令到输出缓冲区
        memcpy(out_data, &set[hit_way].data[offset], 4);

        // LRU策略更新：命中的路age置0，同组其他路age+1，表示最近被访问过
        for(int w = 0; w < ICACHE_WAYS; w++){
            if(w == hit_way)
                set[w].age = 0;
            else
                set[w].age++;
        }
        return true;//一旦命中就返回true，直接结束，后续的缺失处理不会执行
    }

    // Cache缺失处理
    icache.miss_cnt++;
    int victim = -1;
    // 优先查找组内无效的Cache行，作为替换候选
    for(int w = 0; w < ICACHE_WAYS; w++)
    {
        if(!set[w].valid){
            victim = w;
            break;
        }
    }
    // 如果组内所有行都有效，选择age最大的（最久未被访问）作为被替换的victim
    if(victim == -1)
    {
        int max_age = -1;
        for(int w = 0; w < ICACHE_WAYS; w++)
        {
            if(set[w].age > max_age)
            {
                max_age = set[w].age;
                victim = w;
            }
        }
    }

    // ICache是只读的，不需要写回脏块，直接从主存读取整个32B块到victim行
    uint32_t block_addr = pc & (~0x1F); // 计算块起始地址，低5位清零
    mem_read_block(block_addr, set[victim].data, 32);

    // 更新被替换Cache行的元信息
    set[victim].valid = true;
    set[victim].dirty = false; // 指令只读，脏位永远为false
    set[victim].tag = tag;
    set[victim].age = 0; // 刚被访问，age置0

    // 从刚加载的块中拷贝4字节指令到输出缓冲区
    memcpy(out_data, &set[victim].data[offset], 4);
    return false;
}

/*
 * 功能：DCache访问接口
 * 参数：addr - 要访问的数据地址；is_write - true是写操作，false是读操作；data - 读写数据的缓冲区
 * 返回值：true表示命中，false表示缺失
 */
bool dcache_access(uint32_t addr, bool is_write, uint8_t *data)
{
    // 地址拆分：低5位块内偏移，对应32B块
    uint32_t offset = addr & 0x1F;
    // 接下来8位是组索引，对应256组
    uint32_t set_idx = (addr >> 5) & 0xFF;
    // 剩下的高19位是标签
    uint32_t tag = addr >> 13;
    CacheLine *set = dcache.sets[set_idx];

    int hit_way = -1;
    // 遍历组内8路查找匹配的有效Cache行
    for(int w = 0; w < DCACHE_WAYS; w++)
    {
        if(set[w].valid && set[w].tag == tag)
        {
            hit_way = w;
            break;
        }
    }

    // 命中处理
    if(hit_way != -1)
    {
        dcache.hit_cnt++;
        if(is_write)
        {
            // 写命中：把data中的4字节写入Cache行对应偏移处
            memcpy(&set[hit_way].data[offset], data, 4);
            set[hit_way].dirty = true; // 标记为脏，后续淘汰需要写回主存
        }
        else
        {
            // 读命中：从Cache行对应偏移处拷贝4字节到data
            memcpy(data, &set[hit_way].data[offset], 4);
        }
        // LRU更新：命中路age置0，其余路age+1
        for(int w = 0; w < DCACHE_WAYS; w++){
            if(w == hit_way)
                set[w].age = 0;
            else
                set[w].age++;
        }
        return true;
    }

    // DCache缺失处理
    dcache.miss_cnt++;
    int victim = -1;
    // 优先找无效行作为替换候选
    for(int w = 0; w < DCACHE_WAYS; w++)
    {
        if(!set[w].valid){
            victim = w;
            break;
        }
    }
    // 所有行都有效，选age最大的（最久未访问）作为victim
    if(victim == -1)
    {
        int max_age = -1;
        for(int w = 0; w < DCACHE_WAYS; w++)
        {
            if(set[w].age > max_age)
            {
                max_age = set[w].age;
                victim = w;
            }
        }
    }

    // 如果被替换的行是有效且脏的，需要先写回主存
    if(set[victim].valid && set[victim].dirty)
    {
        // 计算被淘汰块的主存地址：tag<<13 | set_idx<<5
        uint32_t victim_block_addr = (set[victim].tag << 13) | ( (uint32_t)set_idx << 5 );
        mem_write_block(victim_block_addr, set[victim].data, 32);
    }

    // 从主存读取当前需要访问的整个32B块到victim行
    uint32_t block_addr = addr & (~0x1F);
    mem_read_block(block_addr, set[victim].data, 32);

    // 更新被替换Cache行的元信息
    set[victim].valid = true;
    set[victim].tag = tag;
    set[victim].age = 0;

    if(is_write)
    {
        // 写缺失：把要写的4字节写入刚加载的Cache行对应偏移处
        memcpy(&set[victim].data[offset], data, 4);
        set[victim].dirty = true;
    }
    else
    {
        // 读缺失：从刚加载的Cache行拷贝4字节到data
        memcpy(data, &set[victim].data[offset], 4);
        set[victim].dirty = false; // 刚从内存读入，和主存一致，脏位为false
    }
    return false;
}

/*
 * 功能：打印ICache统计信息
 * 输出总访问次数、命中次数、缺失次数、命中率
 */
void icache_print_stats(void)
{
    uint32_t total = icache.hit_cnt + icache.miss_cnt;
    printf("\n==== I‑Cache Stats ====\n");
    printf("Total access: %u\n", total);
    printf("Hit: %u, Miss: %u\n", icache.hit_cnt, icache.miss_cnt);
    if(total != 0)
        printf("Hit rate: %.2f%%\n", 100.0 * icache.hit_cnt / total);
}

/*
 * 功能：打印DCache统计信息
 * 输出总访问次数、命中次数、缺失次数、命中率
 */
void dcache_print_stats(void)
{
    uint32_t total = dcache.hit_cnt + dcache.miss_cnt;
    printf("\n==== D‑Cache Stats ====\n");
    printf("Total access: %u\n", total);
    printf("Hit: %u, Miss: %u\n", dcache.hit_cnt, dcache.miss_cnt);
    if(total != 0)
        printf("Hit rate: %.2f%%\n", 100.0 * dcache.hit_cnt / total);
}
//流水线阶段执行顺序：本实验流水线执行顺序是写回->访存->执行->译码->取指（反向执行），目的是避免数据依赖导致的覆盖问题，新指令从取指阶段流入，退休指令从写回阶段流出。
//2. 数据旁路（转发）实现：在执行阶段会检查后续阶段（访存、写回）的目的寄存器是否是当前指令的源寄存器，如果是直接转发结果，不需要等写回寄存器堆，减少流水线停顿。
//3. Cache缺失处理：ICache缺失时取指阶段停顿，DCache缺失时访存阶段停顿，缺失时会调用mem_read_block读取整个32B块到Cache。
//4. 写回策略优势：本实验用写回策略，只有Cache行被淘汰时才写回主存，减少了主存访问次数，提高性能，需要dirty位标记数据是否被修改。

//为什么ICache不需要dirty位？ 答：指令是只读的，运行过程中不会被修改，ICache数据永远和主存一致，不需要脏位，淘汰时也不需要写回主存。
//2. LRU是怎么实现的？ 答：每个Cache路有age计数器，命中时该路age置0，同组其他路age加1；缺失时优先选无效行，无无效行时选age最大的路（最久未被访问）淘汰。
//3. 组相联Cache的优势是什么？ 答：是直接映射和全相联的折中，既比直接映射冲突命中率低，又比全相联硬件成本低、查找速度快。
//4. 写回和写直达的区别？本实验用哪种？答：写直达每次写都同时写Cache和主存，一致性好性能低；写回只写Cache，淘汰时才写回主存，性能更高需要dirty位。本实验用写回策略。
//5. 地址怎么划分成tag/index/offset？答：块大小32B，offset=5bit；ICache64组，index=6bit，tag=21bit；DCache256组，index=8bit，tag=19bit。
//6. Cache缺失的影响？ 答：会暂停流水线，访问主存需要50周期，每次缺失损失50个周期，降低IPC。
// 其他结构：
//mips.h
// 定义了指令的操作码和子操作码
// pipe.h
// 结构体
// Pipe_Op 指令
// Pipe_State 流水线
// 函数
// pipe_init 初始化流水线
// pipe_cycle 模拟流水线在一个cycle做的工作
//  此处思考：为何函数中流水线的五个阶段与课本上的流水线五个阶段的执行顺序相反（验收可能会问哦~）
// pipe_recover 恢复流水线，当出现分支指令时会用上
// 重点关注下面这5个函数，分析指令和数据在内存中读写的流程，找到cache的插入点
// pipe_stage_fetch 取指阶段模拟
// pipe_stage_decode 译码阶段模拟
// pipe_stage_execute 执行阶段模拟
// pipe_stage_mem 访存阶段模拟
// pipe_stage_wb 写回阶段模拟
// shell.h
// 主要关注mem_read_32和mem_write_32这两个函数，负责从内存中读写数据