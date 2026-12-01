/* 作用：封装TIM6与两路循环DMA，同步输出电压码和保持时间。 */
#ifndef FOURTH_TASK_BSP_WAVE_OUT_H
#define FOURTH_TASK_BSP_WAVE_OUT_H

#include <stdbool.h>
#include <stdint.h>

#define WAVE_OUT_HALF_POINTS 256U
typedef void (*WaveOutRefill)(uint32_t *codes, uint16_t *reloads, uint32_t count);
typedef void (*WaveOutPublished)(uint32_t half);

typedef struct {
    uint32_t timer_hz;
    uint32_t sample_ticks;
} WaveOutClock;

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
    for (uint32_t i=0; i<count; ++i) {
        codes[i] = source_codes[i];
        reloads[i] = source_reloads[i];
    }
} /* WaveOut_CopyPairs：用字和半字成对复制，源和目标区间不重叠。 */

bool WaveOut_Init(uint32_t sample_hz, WaveOutClock *clock); /* 读取时钟并设置启动间隔。 */
bool WaveOut_Start(uint32_t *codes, uint16_t *reloads, uint32_t count,
                   WaveOutRefill refill, WaveOutPublished published); /* 初始化成对输出与发布回调。 */
bool WaveOut_GetPlayback(uint32_t *index, uint32_t *ticks); /* 获取当前生效数组下标和电平已保持计数。 */
void WaveOut_GetStats(WaveOutStats *out); /* 获取填充耗时、迟到和硬件错误。 */

#endif /* FOURTH_TASK_BSP_WAVE_OUT_H */
