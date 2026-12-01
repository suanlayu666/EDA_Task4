/* 作用：校验扫频参数，将三种扫频规律转换为按定时器计数行进的频率曲线。 */
#ifndef FOURTH_TASK_SWEEP_H
#define FOURTH_TASK_SWEEP_H

#include <stdbool.h>
#include <stdint.h>

#define SWEEP_MIN_HZ 1.0f
#define SWEEP_MAX_HZ 200000.0f
#define SWEEP_MAX_TIME_MS 600000U
#define SWEEP_MAX_STAGES 200001U
#define SWEEP_PHASE_SCALE 281474976710656ULL /* 2^48：高32位为DDS查表相位。 */

typedef enum { SWEEP_LINEAR, SWEEP_LOG, SWEEP_STEP } SweepMode;
typedef struct {
    SweepMode mode;
    float start_hz, end_hz, step_hz;
    uint32_t duration_ms, dwell_ms;
} SweepConfig;

typedef struct {
    SweepConfig config;
    uint64_t duration_ticks, dwell_ticks;
    uint32_t timer_hz, knot_ticks, last_stage;
    float log_ratio;
} SweepPlan;

bool Sweep_Build(SweepPlan *plan, const SweepConfig *config, uint32_t timer_hz); /* 准备扫频曲线。 */
float Sweep_Frequency(const SweepPlan *plan, uint64_t elapsed); /* 计算指定时刻的目标频率。 */
uint64_t Sweep_NextKnot(const SweepPlan *plan, uint64_t elapsed); /* 找到下个插值点或阶梯边界。 */

#endif /* FOURTH_TASK_SWEEP_H */
