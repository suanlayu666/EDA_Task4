/* 作用：封装TIM6与两路循环DMA，同步输出电压码和保持时间。 */
#ifndef FOURTH_TASK_BSP_WAVE_OUT_H
#define FOURTH_TASK_BSP_WAVE_OUT_H

#include <stdbool.h>
#include <stdint.h>

/* 4 MS/s 时每半区约为 128 us。 */
#define WAVE_OUT_HALF_POINTS 512U
typedef void (*WaveOutRefill)(uint32_t *codes, uint16_t *reloads, uint32_t count);
typedef void (*WaveOutRefillResult)(uint32_t half, bool published);

typedef struct {
    uint32_t max_fill_cycles;
    uint32_t late_count;
    uint32_t dma_errors;
    uint32_t dac_underrun;
    uint32_t arr_errors;
    uint32_t sync_errors;
} WaveOutStats;

static inline __attribute__((always_inline))
void WaveOut_CopyPairs(uint32_t *codes, uint16_t *reloads,
                       const uint32_t *source_codes, const uint16_t *source_reloads,
                       uint32_t count)
{
    /* SRAM 数组按组复制，减少每项的循环开销。源与目标区间不重叠。 */
    while (count >= 4U) {
        __builtin_memcpy(codes, source_codes, 4U*sizeof(*codes));
        __builtin_memcpy(reloads, source_reloads, 4U*sizeof(*reloads));
        codes += 4U;
        reloads += 4U;
        source_codes += 4U;
        source_reloads += 4U;
        count -= 4U;
    }
    for (uint32_t i = 0; i < count; ++i) {
        codes[i] = source_codes[i];
        reloads[i] = source_reloads[i];
    }
} /* WaveOut_CopyPairs：两个数组按相同下标区间复制。 */

uint32_t WaveOut_Init(void); /* 返回 TIM6 计数频率。 */
bool WaveOut_Start(uint32_t *codes, uint16_t *reloads, uint32_t count,
                   WaveOutRefill refill, WaveOutRefillResult finish); /* 初始化成对输出与发布回调。 */
bool WaveOut_GetPlayback(uint32_t *index, uint32_t *ticks); /* 获取当前生效数组下标和电平已保持计数。 */
void WaveOut_GetStats(WaveOutStats *out); /* 获取填充耗时、迟到和硬件错误。 */

#endif /* FOURTH_TASK_BSP_WAVE_OUT_H */
