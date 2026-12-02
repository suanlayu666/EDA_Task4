/* 作用：同步双DAC和ARR的DMA，并在剩余时间充足时发布成对数据。 */
#include "bsp_wave_out.h"
#include "dac.h"
#include "tim.h"
#include "screen_delay.h"
#include <stddef.h>

static uint32_t *output_codes;
static uint16_t *output_reloads;
static uint32_t half_size, buffer_size, timer_hz;
#define PUBLISH_RESERVE_CYCLES (8U * WAVE_OUT_HALF_POINTS + 1024U) /* 复制一对半区、发布索引和中断退出的余量。 */
static WaveOutRefill fill_callback;
static WaveOutRefillResult finish_callback;
static uint32_t candidate_codes[WAVE_OUT_HALF_POINTS];
static uint16_t candidate_reloads[WAVE_OUT_HALF_POINTS];
static uint32_t half_ticks[2];
static volatile WaveOutStats stats;
static void CodeHalf(DMA_HandleTypeDef *handle);
static void CodeFull(DMA_HandleTypeDef *handle);
static void CodeError(DMA_HandleTypeDef *handle);

uint32_t WaveOut_Init(void)
{
    RCC_ClkInitTypeDef clocks;
    uint32_t latency;
    HAL_RCC_GetClockConfig(&clocks, &latency);
    timer_hz = HAL_RCC_GetPCLK1Freq();
    if (clocks.APB1CLKDivider != RCC_HCLK_DIV1) timer_hz *= 2U;
    __HAL_TIM_DISABLE(&htim6);
    __HAL_TIM_DISABLE_DMA(&htim6, TIM_DMA_UPDATE);
    __HAL_TIM_SET_PRESCALER(&htim6, 0);
    stats = (WaveOutStats){0};
    return timer_hz;
}

static void ArrError(DMA_HandleTypeDef *handle)
{
    (void)handle;
    ++stats.arr_errors;
} /* ArrError：记录ARR DMA错误，不等待、不绘图。 */

__attribute__((optimize("O2")))
static uint32_t SumTicks(const uint16_t *values, uint32_t count)
{
    uint32_t sum = count;
    while (count >= 4U) {
        sum += (uint32_t)values[0] + values[1] + values[2] + values[3];
        values += 4U;
        count -= 4U;
    }
    for (uint32_t i = 0; i < count; ++i) sum += values[i];
    return sum;
} /* SumTicks：以Σ(ARR+1)计算这一段的播放时间。 */

bool WaveOut_Start(uint32_t *codes, uint16_t *reloads, uint32_t count,
                   WaveOutRefill refill, WaveOutRefillResult finish)
{
    DMA_HandleTypeDef *arr_dma = htim6.hdma[TIM_DMA_ID_UPDATE];
    if (codes == NULL || reloads == NULL || refill == NULL || arr_dma == NULL ||
        timer_hz == 0U || count != 2U*WAVE_OUT_HALF_POINTS || finish == NULL) return false;
    output_codes = codes;
    output_reloads = reloads;
    buffer_size = count;
    half_size = count/2U;
    fill_callback = refill;
    finish_callback = finish;
    half_ticks[0] = SumTicks(reloads, half_size);
    half_ticks[1] = SumTicks(reloads+half_size, half_size);
    /* ARR预装载和DAC的DHR都提前一项生效：同一个DMA下标存下一对数据。
     * UG必须在开启DAC和DMA前执行，避免额外触发导致两个数组错位。 */
    __HAL_TIM_SET_AUTORELOAD(&htim6, reloads[0]);
    __HAL_TIM_SET_COUNTER(&htim6, 0);
    htim6.Instance->EGR = TIM_EGR_UG;
    __HAL_TIM_CLEAR_FLAG(&htim6, TIM_FLAG_UPDATE);
    hdac.Instance->DHR12RD = codes[0]; /* 启动前预装CH1低12位、CH2高16位起12位。 */
    arr_dma->XferErrorCallback = ArrError;
    if (HAL_DMA_Start(arr_dma, (uint32_t)reloads,
                      (uint32_t)&htim6.Instance->ARR, count) != HAL_OK) return false;
    /* ARR流只开错误中断；正常半区重填统一由DAC DMA中断调度。 */
    __HAL_DMA_ENABLE_IT(arr_dma, DMA_IT_TE | DMA_IT_DME);
    /* FE位在FCR，其余错误位在CR，HAL宏要求分开配置。 */
    __HAL_DMA_ENABLE_IT(arr_dma, DMA_IT_FE);
    DMA_HandleTypeDef *code_dma = hdac.DMA_Handle1;
    code_dma->XferHalfCpltCallback = CodeHalf;
    code_dma->XferCpltCallback = CodeFull;
    code_dma->XferErrorCallback = CodeError;
    if (HAL_DMA_Start_IT(code_dma, (uint32_t)codes,
                         (uint32_t)&hdac.Instance->DHR12RD, count) != HAL_OK) {
        HAL_DMA_Abort(arr_dma);
        return false;
    }
    /* 两个输出同时触发，只使用CH1的DMA请求搬一对码，不启用DMAEN2。 */
    SET_BIT(hdac.Instance->CR, DAC_CR_DMAEN1);
    CLEAR_BIT(hdac.Instance->CR, DAC_CR_DMAEN2);
    if (HAL_DAC_Start(&hdac, DAC_CHANNEL_1) != HAL_OK ||
        HAL_DAC_Start(&hdac, DAC_CHANNEL_2) != HAL_OK) {
        HAL_DAC_Stop(&hdac, DAC_CHANNEL_1);HAL_DAC_Stop(&hdac, DAC_CHANNEL_2);
        CLEAR_BIT(hdac.Instance->CR, DAC_CR_DMAEN1);
        HAL_DMA_Abort(code_dma);HAL_DMA_Abort(arr_dma);
        return false;
    }
    Screen_DelayUs(10); /* 仅上电等待DAC稳定，不在输出中断中等待。 */
    __HAL_TIM_ENABLE_DMA(&htim6, TIM_DMA_UPDATE);
    if (HAL_TIM_Base_Start(&htim6) != HAL_OK) {
        __HAL_TIM_DISABLE_DMA(&htim6, TIM_DMA_UPDATE);
        HAL_DAC_Stop(&hdac, DAC_CHANNEL_1);HAL_DAC_Stop(&hdac, DAC_CHANNEL_2);
        CLEAR_BIT(hdac.Instance->CR, DAC_CR_DMAEN1);
        HAL_DMA_Abort(code_dma);
        HAL_DMA_Abort(arr_dma);
        return false;
    }
    return true;
} /* WaveOut_Start：两个DMA从同一下标启动，预装首对数据只在开机重复一次。 */

__attribute__((optimize("O2")))
static bool GetWindow(uint32_t half, uint32_t *ticks)
{
    DMA_HandleTypeDef *codes_dma = hdac.DMA_Handle1;
    DMA_HandleTypeDef *arr_dma = htim6.hdma[TIM_DMA_ID_UPDATE];
    uint32_t minimum = half == 0U ? 1U : half_size+1U;
    uint32_t maximum = half == 0U ? half_size : buffer_size;
    uint32_t codes_left = 0, arr_left = 0;
    unsigned mismatches = 0;
    bool ready = false;

    /* 每次读取用 DAC 流夹住 ARR 流，跳过跨触发或跨循环装载的快照。
     * DAC 中断可能先于 ARR 流越过半区边界，有界重读后再判断。 */
    for (unsigned attempt = 0; attempt < 4U; ++attempt) {
        uint32_t before = __HAL_DMA_GET_COUNTER(codes_dma);
        arr_left = __HAL_DMA_GET_COUNTER(arr_dma);
        codes_left = __HAL_DMA_GET_COUNTER(codes_dma);
        /* 允许读取期间正常推进一项，使用较新的进度保守计算窗口。
         * 循环重装或超过一项时重新取样。 */
        if (!codes_left || !arr_left || codes_left>before || before-codes_left>1U) continue;
        uint32_t gap = codes_left > arr_left ? codes_left-arr_left : arr_left-codes_left;
        if (gap > 1U && gap < buffer_size-1U) {
            ++mismatches;
            continue;
        }
        if (codes_left >= minimum && codes_left <= maximum &&
            arr_left >= minimum && arr_left <= maximum) {
            ready = true;
            break;
        }
    }
    if (!ready) {
        if (mismatches >= 2U) ++stats.sync_errors;
        return false;
    }
    uint32_t left = codes_left < arr_left ? codes_left : arr_left;
    uint32_t active = half^1U;
    uint32_t offset = active*half_size;
    uint32_t consumed = maximum-left+1U;
    if (consumed >= half_size-1U) return false;

    if (!ticks) return true;

    /* 活动半区总时长减掉已读和可能在途的部分，保守估计剩余时间。 */
    uint32_t used = SumTicks(output_reloads+offset, consumed);
    *ticks = half_ticks[active] - used - (output_reloads[offset+half_size-1U]+1U);
    return true;
} /* GetWindow：两路DMA均离开目标半区时，返回保守的发布窗口。 */

__attribute__((optimize("O2")))
static void RefillHalf(uint32_t half)
{
    uint32_t start = DWT->CYCCNT;
    uint32_t ticks;
    if (!GetWindow(half, &ticks)) {
        ++stats.window_misses;
        ++stats.late_count;
        return;
    }
    fill_callback(candidate_codes, candidate_reloads, half_size);
    uint32_t candidate_ticks = SumTicks(candidate_reloads, half_size);

    /* 截止时间来自重填开始时的播放位置，禁止将过期结果转交给另一半区。 */
    bool safe = GetWindow(half, NULL);
    uint32_t elapsed = DWT->CYCCNT-start;
    if (elapsed>stats.max_render_cycles) stats.max_render_cycles=elapsed;
    stats.last_window_cycles=(uint32_t)((uint64_t)ticks*SystemCoreClock/timer_hz);
    if (!safe || (uint64_t)(elapsed+PUBLISH_RESERVE_CYCLES)*timer_hz >=
                 (uint64_t)ticks*SystemCoreClock) {
        finish_callback(half, false);
        uint32_t cycles = DWT->CYCCNT-start;
        if (cycles > stats.max_fill_cycles) stats.max_fill_cycles = cycles;
        ++stats.deadline_misses;
        ++stats.late_count;
        return;
    }
    uint32_t offset = half*half_size;
    uint32_t copy_start=DWT->CYCCNT;
    WaveOut_CopyPairs(output_codes+offset, output_reloads+offset,
                      candidate_codes, candidate_reloads, half_size);
    uint32_t copy_cycles=DWT->CYCCNT-copy_start;
    if (copy_cycles>stats.max_copy_cycles) stats.max_copy_cycles=copy_cycles;
    if (copy_cycles>PUBLISH_RESERVE_CYCLES) ++stats.copy_overruns;
    __DMB();
    half_ticks[half] = candidate_ticks;
    finish_callback(half, true);
    uint32_t cycles = DWT->CYCCNT-start;
    if (cycles > stats.max_fill_cycles) stats.max_fill_cycles = cycles;
} /* RefillHalf：当前窗口足够才发布，历史最大耗时只用于诊断。 */

static void CodeHalf(DMA_HandleTypeDef *handle)
{
    if (handle == hdac.DMA_Handle1) RefillHalf(0);
} /* 半传输：成对重填前半区的电压码和ARR。 */

static void CodeFull(DMA_HandleTypeDef *handle)
{
    if (handle == hdac.DMA_Handle1) RefillHalf(1);
} /* 全传输：成对重填后半区，保持两路DMA下标一致。 */

static void CodeError(DMA_HandleTypeDef *handle)
{
    if (handle == hdac.DMA_Handle1) ++stats.dma_errors;
} /* DAC DMA错误：记录异常，供开发验收检查。 */

bool WaveOut_GetPlayback(uint32_t *index, uint32_t *ticks)
{
    if (!buffer_size || !index || !ticks) return false;
    uint32_t before = __HAL_DMA_GET_COUNTER(hdac.DMA_Handle1);
    uint32_t elapsed = htim6.Instance->CNT;
    uint32_t after = __HAL_DMA_GET_COUNTER(hdac.DMA_Handle1);
    /* CNT刚回零时DAC请求可能尚未送达，此时留给调用者下一次重读。 */
    if (elapsed < 8U || !after || before != after || after > buffer_size) return false;
    uint32_t next = buffer_size - after;
    /* DMA读走的最后一项仍在DHR/ARR预装载中，再前一项才正在输出。 */
    *index = (next + buffer_size - 2U) % buffer_size;
    *ticks = elapsed;
    return true;
} /* WaveOut_GetPlayback：结合NDTR和CNT推算当前播放位置。 */

void WaveOut_GetStats(WaveOutStats *out)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    *out = stats;
    __set_PRIMASK(mask);
    out->dac_underrun = (hdac.Instance->SR & (DAC_SR_DMAUDR1 | DAC_SR_DMAUDR2)) != 0U;
} /* WaveOut_GetStats：读取内部诊断，不向参数页面添加调试内容。 */
