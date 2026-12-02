/* 作用：提供非阻塞的单批 ADC 回采接口。 */
#ifndef FOURTH_TASK_BSP_ADC_CAPTURE_H
#define FOURTH_TASK_BSP_ADC_CAPTURE_H
#include <stdbool.h>
#include <stdint.h>
typedef enum { CAPTURE_BUSY, CAPTURE_DONE, CAPTURE_ERROR } CaptureState;
typedef enum {
    CAPTURE_FAULT_NONE, CAPTURE_FAULT_START, CAPTURE_FAULT_OVERRUN,
    CAPTURE_FAULT_DMA, CAPTURE_FAULT_LATE
} CaptureFault;
CaptureFault Capture_GetFault(void); /* 读取最近一次采集错误。 */
/* samples必须分配至少2*count项，后半区为停采延迟保护区。 */
bool Capture_Start(uint16_t *samples, uint32_t count, uint32_t requested_hz, float signal_hz, float *actual_hz);
CaptureState Capture_Poll(void);
void Capture_Stop(void);
#endif
