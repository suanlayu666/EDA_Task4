/* 作用：管理两路独立参数、共用频率与CH2相对CH1的滞后相位。 */
#ifndef FOURTH_TASK_GENERATOR_H
#define FOURTH_TASK_GENERATOR_H
#include "signal_timing.h"
#include "sweep.h"
#include "bsp_wave_out.h"
#define GENERATOR_CHANNELS 2U
#define GENERATOR_MIN_HZ 1.0f
#define GENERATOR_MAX_HZ 200000.0f
#define GENERATOR_MIN_V 0.2f
#define GENERATOR_MAX_V 3.0f
#define GENERATOR_MIN_DUTY 5.0f
#define GENERATOR_MAX_DUTY 95.0f
typedef enum {
    GENERATOR_WAVE, GENERATOR_FREQUENCY, GENERATOR_VPP,
    GENERATOR_OFFSET, GENERATOR_DUTY, GENERATOR_PHASE
} GeneratorField;
typedef enum { GENERATOR_OK, GENERATOR_INVALID, GENERATOR_TIMING_LIMIT, GENERATOR_SWEEP_BUSY } GeneratorResult;
typedef struct { WaveType type; float vpp, offset, duty; } GeneratorChannel;
typedef struct {
    float hz, phase_deg;
    GeneratorChannel channel[GENERATOR_CHANNELS];
} GeneratorParams;
typedef struct {
    GeneratorParams params;
    bool limited[GENERATOR_CHANNELS], running;
    float digital_hz, digital_phase, digital_duty[GENERATOR_CHANNELS];
    WaveOutStats stats;
} GeneratorStatus;
typedef enum { SWEEP_IDLE, SWEEP_PENDING, SWEEP_RUNNING, SWEEP_DONE, SWEEP_STOPPED } SweepState;
typedef struct {
    SweepState state;
    float hz;
    uint16_t progress; /* 0～1000，对应0～100%。 */
} SweepStatus;

GeneratorResult Generator_SweepStart(const SweepConfig *config); /* 排队启动一次扫频。 */
void Generator_SweepStop(void); /* 在下一安全重填位置冻结频率。 */
void Generator_GetSweepStatus(SweepStatus *out); /* 根据DMA播放位置返回扫频状态。 */
bool Generator_Init(void); /* 同时启动PA4、PA5，默认同频同相正弦。 */
GeneratorResult Generator_Set(unsigned channel, GeneratorField field, float value); /* 前台修改指定路或共用参数。 */
void Generator_GetStatus(GeneratorStatus *out); /* 返回提交值及内部数字推算状态。 */
#endif /* FOURTH_TASK_GENERATOR_H */
