/* 作用：定义公式码表和按相位取样的纯算法接口，不依赖HAL。 */
#ifndef FOURTH_TASK_WAVE_SHAPE_H
#define FOURTH_TASK_WAVE_SHAPE_H
#include <stdbool.h>
#include <stdint.h>

#define WAVE_TABLE_BITS 10U
#define WAVE_TABLE_SIZE (1U << WAVE_TABLE_BITS)

typedef enum {
    WAVE_SINE, WAVE_SQUARE, WAVE_TRIANGLE, WAVE_SAWTOOTH, WAVE_COUNT
} WaveType;

typedef struct {
    WaveType type;
    uint16_t low, high;
    uint32_t duty_phase;
    uint16_t table[WAVE_TABLE_SIZE];
} WaveShape;

bool WaveShape_Build(WaveShape *wave, WaveType type, float vpp,
                     float offset, float duty, float vref); /* 按当前参数生成码表。 */
const char *WaveShape_Name(WaveType type); /* 获取波形名称。 */

/* 强制内联，避免Debug的O0设置给逐点取样增加函数调用开销。 */
static inline __attribute__((always_inline))
uint16_t WaveShape_Code(const WaveShape *wave, uint32_t phase)
{
    if (wave->type == WAVE_SQUARE) {
        /* D=高电平时间/周期；直接比较32位相位，边沿不插值。 */
        return phase < wave->duty_phase ? wave->high : wave->low;
    }
    if (wave->type == WAVE_SAWTOOTH) {
        /* y=low+(high-low)*P/2^32，回绕时单步回落，不跨边沿插值。 */
        return wave->low + (uint16_t)(((uint64_t)(wave->high - wave->low) * phase) >> 32);
    }
    uint32_t i = phase >> (32U - WAVE_TABLE_BITS);
    uint32_t fraction = (phase >> (16U - WAVE_TABLE_BITS)) & 0xFFFFU;
    int32_t a = wave->table[i];
    int32_t b = wave->table[(i + 1U) & (WAVE_TABLE_SIZE - 1U)];
    /* 正弦、三角线性插值：y=a+(b-a)*小数相位，减少低频查表台阶。 */
    return (uint16_t)(a + (b - a) * (int32_t)fraction / 65536);
} /* WaveShape_Code：返回一个相位的DAC码，方波和锯齿回落保持单步。 */

void WaveShape_Pack(uint32_t *table, const WaveShape wave[2], uint32_t shift); /* 生成同相位轴的双路表。 */
static inline __attribute__((always_inline))
uint32_t WaveShape_PairCode(const uint32_t *table, uint32_t phase)
{
    uint32_t i=phase>>(32U-WAVE_TABLE_BITS);
    int32_t f=(phase>>(16U-WAVE_TABLE_BITS))&0xFFFFU;
    uint32_t a=table[i], b=table[i+1U];
    int32_t lo=a&0xFFFFU, hi=a>>16;
    /* 两路分别线性插值，不能直接对打包整数插值（会串位）。 */
    lo+=((int32_t)(b&0xFFFFU)-lo)*f/65536;
    hi+=((int32_t)(b>>16)-hi)*f/65536;
    return (uint32_t)lo | ((uint32_t)hi<<16);
} /* WaveShape_PairCode：共用索引和小数，一次取得两路平滑波形电压码。 */

#endif /* FOURTH_TASK_WAVE_SHAPE_H */
