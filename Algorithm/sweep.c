/* 作用：计算线性、对数和阶梯扫频的频率、换档时间和终点。 */
#include "sweep.h"
#include <math.h>

bool Sweep_Build(SweepPlan *plan, const SweepConfig *c, uint32_t timer_hz)
{
    if (!plan || !c || timer_hz < 4000 || (unsigned)c->mode > SWEEP_STEP ||
        !isfinite(c->start_hz) || !isfinite(c->end_hz) ||
        c->start_hz < SWEEP_MIN_HZ || c->start_hz > SWEEP_MAX_HZ ||
        c->end_hz < SWEEP_MIN_HZ || c->end_hz > SWEEP_MAX_HZ) return false;

    SweepPlan next = {.config = *c, .timer_hz = timer_hz};
    if (c->mode == SWEEP_STEP) {
        if (!isfinite(c->step_hz) || c->step_hz <= 0 || c->step_hz > SWEEP_MAX_HZ ||
            !c->dwell_ms || c->dwell_ms > SWEEP_MAX_TIME_MS) return false;
        /* 最后一档可不足一个步长，起点和终点均停留一档。 */
        double stages = ceil(fabs((double)c->end_hz - c->start_hz) / c->step_hz) + 1;
        if (stages > SWEEP_MAX_STAGES) return false;
        next.last_stage = (uint32_t)stages - 1U;
        if (next.last_stage > 1U) {
            /* 与界面及每档频率使用相同的浮点精度，避免重复的终点档。 */
            float before_end = (next.last_stage-1U)*c->step_hz;
            if (c->end_hz > c->start_hz ? c->start_hz+before_end >= c->end_hz :
                                         c->start_hz-before_end <= c->end_hz) --next.last_stage;
        }
        if ((uint64_t)(next.last_stage+1U)*c->dwell_ms > SWEEP_MAX_TIME_MS) return false;
        next.dwell_ticks = (uint64_t)timer_hz * c->dwell_ms / 1000U;
        next.duration_ticks = next.dwell_ticks * (next.last_stage + 1U);
    } else {
        if (!c->duration_ms || c->duration_ms > SWEEP_MAX_TIME_MS) return false;
        next.duration_ticks = (uint64_t)timer_hz * c->duration_ms / 1000U;
        next.knot_ticks = timer_hz / 4000U; /* 常规曲线每0.25ms计算一个插值端点。 */
        uint64_t short_interval = next.duration_ticks / 128U;
        uint32_t minimum = timer_hz / 40000U + 1U; /* 短扫频的计算间隔至少约25us。 */
        if (short_interval < next.knot_ticks)
            next.knot_ticks = short_interval > minimum ? (uint32_t)short_interval : minimum;
        if (c->mode == SWEEP_LOG) next.log_ratio = logf(c->end_hz / c->start_hz);
    }
    *plan = next;
    return true;
} /* Sweep_Build：准备时间轴和对数系数，成功后才写入完整计划。 */

float Sweep_Frequency(const SweepPlan *plan, uint64_t elapsed)
{
    const SweepConfig *c = &plan->config;
    if (elapsed == 0) return c->start_hz;
    if (elapsed >= plan->duration_ticks) return c->end_hz;
    if (c->mode == SWEEP_STEP) {
        uint32_t stage = (uint32_t)(elapsed / plan->dwell_ticks);
        if (stage >= plan->last_stage) return c->end_hz;
        /* f=f0+方向×档号×步长，独立计算每档，避免累计浮点误差。 */
        return c->end_hz >= c->start_hz ? c->start_hz + stage*c->step_hz :
                                         c->start_hz - stage*c->step_hz;
    }
    float progress = (float)elapsed / (float)plan->duration_ticks;
    /* 线性 f=f0+(f1-f0)t/T；对数 f=f0×exp(ln(f1/f0)×t/T)。 */
    float hz = c->mode == SWEEP_LOG ? c->start_hz * expf(plan->log_ratio * progress) :
                                     c->start_hz + (c->end_hz - c->start_hz) * progress;
    return fminf(fmaxf(hz, fminf(c->start_hz, c->end_hz)), fmaxf(c->start_hz, c->end_hz));
} /* Sweep_Frequency：返回曲线在指定输出时刻的频率，末档精确取终点。 */

uint64_t Sweep_NextKnot(const SweepPlan *plan, uint64_t elapsed)
{
    uint64_t interval = plan->dwell_ticks ? plan->dwell_ticks : plan->knot_ticks;
    uint64_t boundary = elapsed + interval - elapsed % interval;
    return boundary < plan->duration_ticks ? boundary : plan->duration_ticks;
} /* Sweep_NextKnot：找到下一换档或插值端点，并截在扫频终点。 */
