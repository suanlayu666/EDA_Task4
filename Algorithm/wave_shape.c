/* 作用：根据波形、峰峰值、偏置和占空比生成合法DAC码表。 */
#include "wave_shape.h"
#include <math.h>
#include <stddef.h>

#define TWO_PI 6.28318530718f
#define DAC_MAX_CODE 4095.0f
#define PHASE_CIRCLE 4294967296.0

bool WaveShape_Build(WaveShape *wave, WaveType type, float vpp,
                     float offset, float duty, float vref)
{
    if (wave == NULL || (unsigned)type >= WAVE_COUNT || !isfinite(vpp) ||
        !isfinite(offset) || !isfinite(duty) || !isfinite(vref) ||
        vpp <= 0 || vref <= 0 || duty <= 0 || duty >= 100 ||
        offset - vpp/2 < 0 || offset + vpp/2 > vref) return false;
    wave->type = type;
    wave->low = (uint16_t)lroundf((offset - vpp/2) * DAC_MAX_CODE / vref);
    wave->high = (uint16_t)lroundf((offset + vpp/2) * DAC_MAX_CODE / vref);
    wave->duty_phase = (uint32_t)(duty * (PHASE_CIRCLE/100.0) + 0.5);
    for (uint32_t i = 0; i < WAVE_TABLE_SIZE; ++i) {
        float p = (float)i / WAVE_TABLE_SIZE;
        float value;
        switch (type) {
        case WAVE_SINE: value = sinf(TWO_PI * p); break;          /* sin(2πp)。 */
        case WAVE_SQUARE: value = p < duty/100 ? 1 : -1; break; /* D占比高电平。 */
        case WAVE_TRIANGLE: value = p < 0.5f ? 4*p - 1 : 3 - 4*p; break;
        default: value = 2.0f*i/(WAVE_TABLE_SIZE - 1U) - 1; break;
        }
        /* V=offset+Vpp/2*w；12位DAC端点近似D=round(V/Vref*4095)。 */
        wave->table[i] = (uint16_t)lroundf((offset + vpp/2*value) * DAC_MAX_CODE / vref);
    }
    return true;
} /* WaveShape_Build：在备用表中计算当前参数对应的四种波形之一。 */

const char *WaveShape_Name(WaveType type)
{
    static const char *names[] = { "SINE", "SQUARE", "TRIANGLE", "SAWTOOTH" };
    return (unsigned)type < WAVE_COUNT ? names[type] : "INVALID";
} /* WaveShape_Name：把波形枚举转换为界面名称。 */

void WaveShape_Pack(uint32_t *table, const WaveShape wave[2], uint32_t shift)
{
    for (uint32_t i=0;i<WAVE_TABLE_SIZE;++i) {
        uint32_t phase=i<<(32U-WAVE_TABLE_BITS);
        table[i]=(uint32_t)WaveShape_Code(&wave[0],phase) |
                 ((uint32_t)WaveShape_Code(&wave[1],phase-shift)<<16);
    }
    table[WAVE_TABLE_SIZE]=table[0];
} /* WaveShape_Pack：前台把CH2滞后移入双路表，仅供连续的正弦/三角使用。 */
