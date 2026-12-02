/* 作用：用 TIM2 触发 ADC1，DMA2 将 PA6 电压码写入 SRAM。 */
#include "bsp_adc_capture.h"
#include "adc.h"
#include "tim.h"

static volatile CaptureState state;
static volatile bool active;
static volatile CaptureFault fault;

static void StopTrigger(void)
{
    __HAL_TIM_DISABLE(&htim2);
    CLEAR_BIT(hadc1.Instance->CR2, ADC_CR2_EXTEN);
} /* StopTrigger：立即停止TIM2和新的ADC外部触发。 */

CaptureFault Capture_GetFault(void)
{
    return fault;
} /* Capture_GetFault：返回可区分的现场错误。 */

void Capture_Stop(void)
{
    /* 回调只清CEN，前台必须调用HAL Stop把State恢复为READY。
     * 即便上次启动失败已经清active，也恢复TIM2状态以允许重试。 */
    HAL_TIM_Base_Stop(&htim2);
    if (!active) return;
    StopTrigger();
    active = false;
    HAL_ADC_Stop_DMA(&hadc1);
} /* Capture_Stop：前台停止采集硬件，允许再次启动。 */

static uint32_t Gcd(uint32_t a, uint32_t b)
{
    while (b) { uint32_t remainder=a%b;a=b;b=remainder; }
    return a;
} /* Gcd：挑选采样步长，避免每周期只采到同几个位置。 */

bool Capture_Start(uint16_t *samples, uint32_t count, uint32_t requested_hz, float signal_hz, float *actual_hz)
{
    Capture_Stop();
    fault = CAPTURE_FAULT_NONE;
    if (!samples || !actual_hz || !requested_hz || signal_hz<1 || !count || count>32767U) {
        fault = CAPTURE_FAULT_START;
        return false;
    }
    RCC_ClkInitTypeDef clocks;
    uint32_t latency;
    HAL_RCC_GetClockConfig(&clocks, &latency);
    uint32_t clock = HAL_RCC_GetPCLK1Freq();
    if (clocks.APB1CLKDivider != RCC_HCLK_DIV1) clock *= 2U;
    /* PSC=0，Fs=Ftim/(ARR+1)，向上取整避免超过请求的采样率。 */
    uint32_t ticks = (clock + requested_hz - 1U) / requested_hz;
    if (requested_hz>250000U) {
        uint32_t period=(uint32_t)(clock/(double)signal_hz+0.5);
        for (unsigned extra=0;extra<64U;++extra)
            if (Gcd(ticks+extra,period)==1U) { ticks+=extra;break; }
    }
    *actual_hz = (float)clock / ticks;
    ADC_ChannelConfTypeDef channel={0};
    channel.Channel=ADC_CHANNEL_6;
    channel.Rank=1;
    /* 高速时缩短采样窗口，低速恢复工程原有15周期。 */
    channel.SamplingTime=requested_hz>250000U ? ADC_SAMPLETIME_3CYCLES : ADC_SAMPLETIME_15CYCLES;
    if (HAL_ADC_ConfigChannel(&hadc1,&channel)!=HAL_OK) {
        fault=CAPTURE_FAULT_START;
        return false;
    }
    __HAL_TIM_SET_AUTORELOAD(&htim2, ticks - 1U);
    __HAL_TIM_SET_COUNTER(&htim2, 0U);
    __HAL_TIM_CLEAR_FLAG(&htim2, TIM_FLAG_UPDATE);
    /* 上批停采关闭了EXTEN，每次启动重新打开上升沿触发。 */
    MODIFY_REG(hadc1.Instance->CR2, ADC_CR2_EXTEN, ADC_EXTERNALTRIGCONVEDGE_RISING);
    state = CAPTURE_BUSY;
    active = true;
    if (HAL_ADC_Start_DMA(&hadc1, (uint32_t *)samples, 2U*count) != HAL_OK) {
        fault = CAPTURE_FAULT_START;
        Capture_Stop();
        return false;
    }
    if (HAL_TIM_Base_Start(&htim2) == HAL_OK) return true;
    fault = CAPTURE_FAULT_START;
    Capture_Stop();
    return false;
} /* Capture_Start：先准备缓冲和 ADC，再启动采样触发。 */

CaptureState Capture_Poll(void)
{
    CaptureState result = state;
    if (result == CAPTURE_BUSY) return result;
    Capture_Stop();
    /* 停采前若又收到错误中断，以最新错误状态为准。 */
    return state;
} /* Capture_Poll：前台读取回调结果并收尾。 */

void HAL_ADC_ConvHalfCpltCallback(ADC_HandleTypeDef *adc)
{
    if (adc != &hadc1 || !active || state != CAPTURE_BUSY) return;
    StopTrigger();
    /* 保护区耗尽时拒绝成功结果，不能掩盖中断长时间延迟。 */
    if (__HAL_DMA_GET_COUNTER(adc->DMA_Handle) == 0U) {
        fault = CAPTURE_FAULT_LATE;
        state = CAPTURE_ERROR;
    } else state = CAPTURE_DONE;
} /* 半传输：前半区已收满，停止触发，后半区承接在途转换。 */

void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *adc)
{
    if (adc != &hadc1 || !active) return;
    StopTrigger();
    fault = CAPTURE_FAULT_LATE;
    state = CAPTURE_ERROR;
} /* 全传输：保护区已耗尽，报告中断延迟异常。 */

void HAL_ADC_ErrorCallback(ADC_HandleTypeDef *adc)
{
    if (adc != &hadc1 || !active) return;
    StopTrigger();
    fault = (adc->ErrorCode & HAL_ADC_ERROR_OVR) ? CAPTURE_FAULT_OVERRUN : CAPTURE_FAULT_DMA;
    state = CAPTURE_ERROR;
} /* 错误回调：保留溢出与DMA异常，不接受错误采集。 */
