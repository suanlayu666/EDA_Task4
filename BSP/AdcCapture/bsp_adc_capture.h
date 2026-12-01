/* 作用：提供非阻塞的单批 ADC 回采接口。 */
#ifndef FOURTH_TASK_BSP_ADC_CAPTURE_H
#define FOURTH_TASK_BSP_ADC_CAPTURE_H
#include <stdbool.h>
#include <stdint.h>
typedef enum { CAPTURE_BUSY, CAPTURE_DONE, CAPTURE_ERROR } CaptureState;
bool Capture_Start(uint16_t *samples, uint32_t count, uint32_t requested_hz, float *actual_hz);
CaptureState Capture_Poll(void);
void Capture_Stop(void);
#endif
