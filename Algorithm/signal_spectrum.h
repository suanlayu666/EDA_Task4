/* 作用：从高速ADC回采中估计真实周期，识别窄脉冲谐波与非方波平顶。 */
#ifndef FOURTH_TASK_SIGNAL_SPECTRUM_H
#define FOURTH_TASK_SIGNAL_SPECTRUM_H
#include <stdint.h>
#include <stdbool.h>
#define SPECTRUM_POINTS 4096U
typedef struct { float hz, coherence; bool periodic, clipped; } SpectrumResult;
void Spectrum_Begin(const uint16_t *samples, float sample_hz, bool square);
bool Spectrum_Process(SpectrumResult *result);
#endif
