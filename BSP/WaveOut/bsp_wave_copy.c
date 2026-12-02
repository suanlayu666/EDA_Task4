/* 作用：降低双DMA数组成对复制的CPU开销，给高速输出保留补数余量。 */
#include "bsp_wave_out.h"
#include <string.h>

__attribute__((optimize("O2")))
void WaveOut_CopyPairs(uint32_t *codes, uint16_t *reloads,
                       const uint32_t *source_codes, const uint16_t *source_reloads,
                       uint32_t count)
{
#if defined(__arm__) && defined(__GNUC__)
    while (count>=4U) {
        /* 电压码4字节对齐；ARR源可能仅2字节对齐，使用LDR而非LDM。
         * Cortex-M4普通SRAM允许非对齐LDR/STR，当前工程未启用UNALIGN_TRP。 */
        __asm volatile(
            "ldmia %[sc]!, {r4-r7}\n"
            "stmia %[dc]!, {r4-r7}\n"
            "ldr r4, [%[sr]], #4\n"
            "ldr r5, [%[sr]], #4\n"
            "str r4, [%[dr]], #4\n"
            "str r5, [%[dr]], #4\n"
            : [sc] "+r"(source_codes), [dc] "+r"(codes),
              [sr] "+r"(source_reloads), [dr] "+r"(reloads)
            : : "r4", "r5", "r6", "r7", "memory");
        count-=4U;
    }
#endif
    /* 尾部及主机测试路径按原始字节复制，避免编译器类型转换影响对齐。 */
    memcpy(codes,source_codes,count*sizeof(*codes));
    memcpy(reloads,source_reloads,count*sizeof(*reloads));
} /* WaveOut_CopyPairs：两张数组同步复制，源与目标不得重叠。 */
