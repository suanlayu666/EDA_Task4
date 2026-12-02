/* 作用：管理 CH1 回采请求及三项测量的结果。 */
#ifndef FOURTH_TASK_SELF_TEST_H
#define FOURTH_TASK_SELF_TEST_H
#include <stdbool.h>
#include <stdint.h>
typedef enum {
    TEST_IDLE, TEST_BUSY, TEST_PASS, TEST_FAIL, TEST_CLIPPED,
    TEST_NO_SIGNAL, TEST_SIGNAL_UNSTABLE, TEST_CAPTURE_ERROR, TEST_ADC_OVERRUN,
    TEST_DMA_ERROR, TEST_CAPTURE_TIMEOUT, TEST_CAPTURE_LATE, TEST_CAPTURE_START,
    TEST_OUTPUT_CHANGED, TEST_OUTPUT_FAULT, TEST_SWEEP_BUSY
} SelfTestState;
typedef struct {
    float set, measured, error;
    bool valid, failed;
} SelfTestRow;
typedef struct {
    SelfTestState state;
    SelfTestRow rows[3]; /* 频率、峰峰值、偏置。 */
} SelfTestResult;
void SelfTest_Start(uint32_t now);
void SelfTest_Process(uint32_t now);
void SelfTest_Cancel(void);
const SelfTestResult *SelfTest_GetResult(void);
#endif
