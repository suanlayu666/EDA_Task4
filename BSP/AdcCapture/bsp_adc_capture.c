/* 作用：用 TIM2 触发 ADC1，DMA2 将 PA6 电压码写入 SRAM。 */
#include "bsp_adc_capture.h"
#include "adc.h"
#include "tim.h"

static volatile CaptureState state;
static volatile bool active;

void Capture_Stop(void)
{
    if (!active) return;
    active = false;
    HAL_TIM_Base_Stop(&htim2);
    HAL_ADC_Stop_DMA(&hadc1);
} /* Capture_Stop：前台停止采集硬件，允许再次启动。 */

bool Capture_Start(uint16_t *samples, uint32_t count, uint32_t requested_hz, float *actual_hz)
{
    RCC_ClkInitTypeDef clocks;
    uint32_t latency;
    HAL_RCC_GetClockConfig(&clocks, &latency);
    uint32_t clock = HAL_RCC_GetPCLK1Freq();
    if (clocks.APB1CLKDivider != RCC_HCLK_DIV1) clock *= 2U;
    /* PSC=0，Fs=Ftim/(ARR+1)，向上取整避免超过请求的采样率。 */
    uint32_t ticks = (clock + requested_hz - 1U) / requested_hz;
    *actual_hz = (float)clock / ticks;
    __HAL_TIM_SET_AUTORELOAD(&htim2, ticks - 1U);
    __HAL_TIM_SET_COUNTER(&htim2, 0U);
    __HAL_TIM_CLEAR_FLAG(&htim2, TIM_FLAG_UPDATE);
    state = CAPTURE_BUSY;
    active = true;
    if (HAL_ADC_Start_DMA(&hadc1, (uint32_t *)samples, count) != HAL_OK) {
        Capture_Stop();
        return false;
    }
    __HAL_DMA_DISABLE_IT(hadc1.DMA_Handle, DMA_IT_HT);
    if (HAL_TIM_Base_Start(&htim2) == HAL_OK) return true;
    Capture_Stop();
    return false;
} /* Capture_Start：先准备缓冲和 ADC，再启动采样触发。 */

CaptureState Capture_Poll(void)
{
    CaptureState result = state;
    if (result != CAPTURE_BUSY) Capture_Stop();
    return result;
} /* Capture_Poll：前台读取回调结果并收尾。 */

void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *adc)
{
    if (adc != &hadc1 || !active) return;
    __HAL_TIM_DISABLE(&htim2);
    if (state == CAPTURE_BUSY) state = CAPTURE_DONE;
} /* 满缓冲回调：立即停触发，让采样数组保持稳定。 */

void HAL_ADC_ErrorCallback(ADC_HandleTypeDef *adc)
{
    if (adc != &hadc1 || !active) return;
    __HAL_TIM_DISABLE(&htim2);
    state = CAPTURE_ERROR;
} /* 错误回调：停触发，交给前台清理。 */
