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
    uint32_t window_misses, deadline_misses, copy_overruns;
    uint32_t max_render_cycles, max_copy_cycles, last_window_cycles;
} WaveOutStats;

void WaveOut_CopyPairs(uint32_t *codes, uint16_t *reloads,
                       const uint32_t *source_codes, const uint16_t *source_reloads,
                       uint32_t count); /* 成对复制不重叠的SRAM区间，支持半字对齐源。 */

uint32_t WaveOut_Init(void); /* 返回 TIM6 计数频率。 */
bool WaveOut_Start(uint32_t *codes, uint16_t *reloads, uint32_t count,
                   WaveOutRefill refill, WaveOutRefillResult finish); /* 初始化成对输出与发布回调。 */
bool WaveOut_GetPlayback(uint32_t *index, uint32_t *ticks); /* 获取当前生效数组下标和电平已保持计数。 */
void WaveOut_GetStats(WaveOutStats *out); /* 获取填充耗时、迟到和硬件错误。 */

#endif /* FOURTH_TASK_BSP_WAVE_OUT_H */
