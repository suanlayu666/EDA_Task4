/* 作用：统一双路周期、相位和方波边沿，输出合法的定时器间隔。 */
#ifndef FOURTH_TASK_SIGNAL_TIMING_H
#define FOURTH_TASK_SIGNAL_TIMING_H
#include "wave_shape.h"

#define SIGNAL_MIN_TICKS 16U
typedef struct {
    uint32_t period, high[2], shift, edge[4], count;
    uint64_t phase_rate;
} SignalTiming;

bool SignalTiming_Build(SignalTiming *out, uint32_t timer_hz, float hz,
                        float phase_deg, const WaveType type[2], const float duty[2]); /* 生成共同周期与边沿。 */
#endif /* FOURTH_TASK_SIGNAL_TIMING_H */
