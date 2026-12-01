/* 作用：端点测电压，带滞回的多周期过零测频，并识别削顶迹象。 */
#include "signal_measure.h"

#define ADC_FULL_SCALE 4095U
#define RAIL_MARGIN 8U
#define MIN_SIGNAL_CODES 24U
#define FLAT_MARGIN 2U
#define FLAT_PERIOD_FRACTION 0.15f

SignalMeasurement SignalMeasure(const uint16_t *samples, uint32_t count,
                                float sample_hz, float reference, bool square)
{
    SignalMeasurement out = {0};
    if (count < 2U) return out;
    uint16_t lo = samples[0], hi = samples[0];
    for (uint32_t i = 1; i < count; ++i) {
        if (samples[i] < lo) lo = samples[i];
        if (samples[i] > hi) hi = samples[i];
    }
    /* Vpp=Vmax-Vmin；Offset=(Vmax+Vmin)/2，方波不使用时间平均。 */
    unsigned span = hi - lo;
    float volts = reference / ADC_FULL_SCALE;
    out.vpp = span * volts;
    out.offset = (hi + lo) * 0.5f * volts;
    out.clipped = lo <= RAIL_MARGIN || hi >= ADC_FULL_SCALE - RAIL_MARGIN;
    if (span < MIN_SIGNAL_CODES) return out;

    unsigned mid = lo + span / 2U, hysteresis = span / 10U;
    float first = 0, last = 0, crossing = 0;
    unsigned crossings = 0, flat_hi = 0, flat_lo = 0, longest = 0;
    bool armed = false, pending = false;
    for (uint32_t i = 1; i < count; ++i) {
        unsigned prev = samples[i-1U], value = samples[i];
        if (value <= mid - hysteresis) {
            armed = true;
            pending = false;
        }
        if (armed && prev < mid && value >= mid) {
            /* 在相邻点之间线性插值得到越过中值的采样编号。 */
            crossing = (float)(i-1U) + (float)(mid-prev)/(value-prev);
            pending = true;
        }
        if (pending && value >= mid + hysteresis) {
            if (crossings == 0) first = crossing;
            last = crossing;
            ++crossings;
            pending = false;
            armed = false;
        }
        flat_hi = value + FLAT_MARGIN >= hi ? flat_hi+1U : 0;
        flat_lo = value <= lo + FLAT_MARGIN ? flat_lo+1U : 0;
        if (flat_hi > longest) longest = flat_hi;
        if (flat_lo > longest) longest = flat_lo;
    }
    if (crossings >= 3U && last > first) {
        /* f=(跨越周期数 × 采样率)/首尾边沿的采样编号差。 */
        float period = (last-first)/(crossings-1U);
        out.hz = sample_hz / period;
        out.periodic = true;
        if (!square && longest > period * FLAT_PERIOD_FRACTION) out.clipped = true;
    }
    return out;
} /* SignalMeasure：返回采样测值、周期有效性和削顶迹象。 */
