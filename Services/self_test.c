/* 作用：以生效的 CH1 参数为基准，按实测值和容差判定自检。 */
#include "self_test.h"
#include "bsp_adc_capture.h"
#include "generator.h"
#include "signal_measure.h"
#include "signal_spectrum.h"
#include "bsp_wave_out.h"
#include <math.h>

#define ADC_REFERENCE_V 3.3f
#define TARGET_POINTS_PER_PERIOD 128U
#define LOW_CAPTURE_PERIODS 16U /* 多周期平均降低小幅度回测的极值噪声。 */
#define MAX_SAMPLE_HZ 1000000U /* ADC21MHz，高速3采样周期+12转换周期。 */
#define CAPTURE_POINTS SPECTRUM_POINTS
#define WAIT_OUTPUT_MS 120U
#define TIMEOUT_MARGIN_MS 200U

static _Alignas(4) uint16_t samples[2U*CAPTURE_POINTS];
static SelfTestResult result;
static GeneratorStatus snapshot;
static float sample_hz;
static uint32_t started, deadline, count;
static bool capturing, analyzing;
static SignalMeasurement measurement;
static WaveOutStats output_before;

void SelfTest_Cancel(void)
{
    Capture_Stop();
    capturing = false;
    analyzing = false;
    result.state = TEST_IDLE;
} /* SelfTest_Cancel：返回主页或重测前结束本批采集。 */

void SelfTest_Start(uint32_t now)
{
    SelfTest_Cancel();
    Generator_GetStatus(&snapshot);
    result = (SelfTestResult){0};
    result.rows[0].set = snapshot.params.hz;
    result.rows[1].set = snapshot.params.channel[0].vpp;
    result.rows[2].set = snapshot.params.channel[0].offset;
    result.state = snapshot.running ? TEST_BUSY : TEST_CAPTURE_ERROR;
    SweepStatus sweep;
    Generator_GetSweepStatus(&sweep);
    if (sweep.state==SWEEP_RUNNING || sweep.state==SWEEP_PENDING) result.state=TEST_SWEEP_BUSY;
    started = now;
} /* SelfTest_Start：记录 CH1 生效参数并等待输出队列刷新。 */

static bool OutOfTolerance(unsigned index, float measured, float tolerance)
{
    SelfTestRow *row = &result.rows[index];
    row->valid = true;
    row->measured = measured;
    /* 相对误差 = |实测值-设定值| / |设定值| × 100%。 */
    row->error = 100.0f * fabsf(measured-row->set) / row->set;
    row->failed = row->error > tolerance;
    return row->failed;
} /* OutOfTolerance：保存一项测量并返回超差状态。 */

static void Publish(void)
{
    if (measurement.periodic)
        SignalMeasure_Voltage(samples,count,sample_hz,measurement.hz,ADC_REFERENCE_V,
                              snapshot.params.channel[0].type==WAVE_TRIANGLE ||
                              snapshot.params.channel[0].type==WAVE_SAWTOOTH,
                              &measurement.vpp,&measurement.offset);
    bool vpp_fail=OutOfTolerance(1,measurement.vpp,5.0f);
    bool offset_fail=OutOfTolerance(2,measurement.offset,5.0f);
    if (!measurement.periodic) {
        result.state=measurement.clipped ? TEST_CLIPPED :
                     (measurement.vpp<0.02f ? TEST_NO_SIGNAL : TEST_SIGNAL_UNSTABLE);
        return;
    }
    bool freq_fail=OutOfTolerance(0,measurement.hz,snapshot.params.hz<=10000.0f?1.0f:2.0f);
    result.state=measurement.clipped ? TEST_CLIPPED :
                 (freq_fail || vpp_fail || offset_fail ? TEST_FAIL : TEST_PASS);
} /* Publish：无周期时也显示真实电压，频率只在测量有效时显示。 */

static void Analyze(void)
{
    bool square=snapshot.params.channel[0].type==WAVE_SQUARE;
    measurement=SignalMeasure(samples,count,sample_hz,ADC_REFERENCE_V,square);
    if (count==SPECTRUM_POINTS) {
        /* 高速测量以实际采样重建周期，允许一周期的实时样点较少。 */
        Spectrum_Begin(samples,sample_hz,square);
        analyzing=true;
    } else Publish();
} /* Analyze：低频使用多边沿插值，高频使用频谱候选和折叠验证。 */

static SelfTestState CaptureFailure(void)
{
    switch (Capture_GetFault()) {
    case CAPTURE_FAULT_OVERRUN: return TEST_ADC_OVERRUN;
    case CAPTURE_FAULT_DMA: return TEST_DMA_ERROR;
    case CAPTURE_FAULT_LATE: return TEST_CAPTURE_LATE;
    default: return TEST_CAPTURE_START;
    }
} /* CaptureFailure：将驱动故障映射为明确页面提示。 */

static bool OutputChanged(void)
{
    GeneratorStatus current;
    Generator_GetStatus(&current);
    const GeneratorChannel *a=&snapshot.params.channel[0], *b=&current.params.channel[0];
    return !current.running || current.params.hz!=snapshot.params.hz ||
           a->type!=b->type || a->vpp!=b->vpp || a->offset!=b->offset || a->duty!=b->duty;
} /* OutputChanged：采样和判定期间必须对应同一套CH1参数。 */

static bool OutputFault(void)
{
    WaveOutStats current;
    WaveOut_GetStats(&current);
    return current.late_count!=output_before.late_count ||
           current.sync_errors!=output_before.sync_errors ||
           current.dma_errors!=output_before.dma_errors ||
           current.arr_errors!=output_before.arr_errors || current.dac_underrun;
} /* OutputFault：采集期间新增输出故障会让自检失败。 */

void SelfTest_Process(uint32_t now)
{
    if (result.state != TEST_BUSY) return;
    if (OutputChanged()) {
        Capture_Stop();
        capturing=false;
        result.state=TEST_OUTPUT_CHANGED;
        return;
    }
    if (analyzing) {
        if (now-started>10000U) {
            analyzing=false;
            result.state=TEST_CAPTURE_TIMEOUT;
            return;
        }
        SpectrumResult spectrum;
        if (Spectrum_Process(&spectrum)) {
            analyzing=false;
            measurement.hz=spectrum.hz;
            measurement.periodic=spectrum.periodic;
            measurement.clipped=measurement.clipped || spectrum.clipped;
            if (OutputFault()) result.state=TEST_OUTPUT_FAULT;
            else Publish();
        }
        return;
    }
    if (!capturing) {
        if (now-started < WAIT_OUTPUT_MS) return;
        uint32_t rate = (uint32_t)(snapshot.params.hz * TARGET_POINTS_PER_PERIOD);
        if (rate > MAX_SAMPLE_HZ || snapshot.params.hz>2000.0f) rate = MAX_SAMPLE_HZ;
        /* 极低频采五周期；10Hz以上采十六周期，提高小幅度平均精度。 */
        unsigned periods=snapshot.params.hz<10.0f ? 5U : LOW_CAPTURE_PERIODS;
        count = (uint32_t)((float)periods * rate / snapshot.params.hz);
        if (count < 512U) count = 512U;
        if (count > CAPTURE_POINTS || snapshot.params.hz>2000.0f) count = CAPTURE_POINTS;
        WaveOut_GetStats(&output_before);
        capturing = Capture_Start(samples, count, rate, snapshot.digital_hz, &sample_hz);
        if (!capturing) {
            result.state = CaptureFailure();
            return;
        }
        started = now;
        deadline = (uint32_t)(1000.0f*count/sample_hz) + TIMEOUT_MARGIN_MS;
        return;
    }
    CaptureState state = Capture_Poll();
    if (state == CAPTURE_DONE) {
        capturing = false;
        if (OutputFault()) result.state=TEST_OUTPUT_FAULT;
        else Analyze();
    } else if (state == CAPTURE_ERROR || now-started >= deadline) {
        Capture_Stop();
        capturing = false;
        result.state = state == CAPTURE_ERROR ? CaptureFailure() : TEST_CAPTURE_TIMEOUT;
    }
} /* SelfTest_Process：前台推进等待、采样、判定和超时处理。 */

const SelfTestResult *SelfTest_GetResult(void)
{
    return &result;
} /* SelfTest_GetResult：界面读取状态和结果。 */
