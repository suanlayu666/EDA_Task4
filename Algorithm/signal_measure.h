/* 作用：从均匀采样的 ADC 数组估算信号参数。 */
#ifndef FOURTH_TASK_SIGNAL_MEASURE_H
#define FOURTH_TASK_SIGNAL_MEASURE_H
#include <stdbool.h>
#include <stdint.h>
typedef struct {
    float hz, vpp, offset;
    bool periodic, clipped;
} SignalMeasurement;
SignalMeasurement SignalMeasure(const uint16_t *samples, uint32_t count,
                                float sample_hz, float reference, bool square);
void SignalMeasure_Voltage(const uint16_t *samples, uint32_t count, float sample_hz,
                           float hz, float reference, bool linear, float *vpp, float *offset);
#endif
