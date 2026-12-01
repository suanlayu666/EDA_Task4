/* 作用：以生效的 CH1 参数为基准，按实测值和容差判定自检。 */
#include "self_test.h"
#include "bsp_adc_capture.h"
#include "generator.h"
#include "signal_measure.h"
#include <math.h>

#define ADC_REFERENCE_V 3.3f
#define TARGET_POINTS_PER_PERIOD 128U
#define MAX_SAMPLE_HZ 250000U /* 21 MHz / (56+12) 约309 kS/s，保留触发余量。 */
#define MIN_SMOOTH_POINTS 32.0f
#define MIN_PULSE_POINTS 3.0f
#define CAPTURE_POINTS 2048U
#define WAIT_OUTPUT_MS 120U
#define TIMEOUT_MARGIN_MS 200U

static _Alignas(4) uint16_t samples[CAPTURE_POINTS];
static SelfTestResult result;
static GeneratorStatus snapshot;
static float sample_hz;
static uint32_t started, deadline, count;
static bool capturing;

void SelfTest_Cancel(void)
{
    Capture_Stop();
    capturing = false;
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

static void Analyze(void)
{
    bool square = snapshot.params.channel[0].type == WAVE_SQUARE;
    float points = sample_hz / snapshot.digital_hz;
    float duty = snapshot.digital_duty[0] / 100.0f;
    bool enough = square ? points*fminf(duty,1.0f-duty) >= MIN_PULSE_POINTS :
                           points >= MIN_SMOOTH_POINTS;
    SignalMeasurement m = SignalMeasure(samples, count, sample_hz, ADC_REFERENCE_V, square);
    if (!enough) {
        result.state = TEST_UNRESOLVED;
        return;
    }
    if (!m.periodic) {
        result.state = TEST_NO_SIGNAL;
        return;
    }
    bool freq_fail = OutOfTolerance(0, m.hz, snapshot.params.hz <= 10000.0f ? 1.0f : 2.0f);
    bool vpp_fail = OutOfTolerance(1, m.vpp, 5.0f);
    bool offset_fail = OutOfTolerance(2, m.offset, 5.0f);
    result.state = m.clipped ? TEST_CLIPPED :
                   (freq_fail || vpp_fail || offset_fail ? TEST_FAIL : TEST_PASS);
} /* Analyze：采样密度足够时比较频率、电压并识别削顶。 */

void SelfTest_Process(uint32_t now)
{
    if (result.state != TEST_BUSY) return;
    if (!capturing) {
        if (now-started < WAIT_OUTPUT_MS) return;
        uint32_t rate = (uint32_t)(snapshot.params.hz * TARGET_POINTS_PER_PERIOD);
        if (rate > MAX_SAMPLE_HZ) rate = MAX_SAMPLE_HZ;
        /* 低频至少覆盖约五个周期，高频将数组控制在固定上限内。 */
        count = (uint32_t)(5.0f * rate / snapshot.params.hz);
        if (count < 512U) count = 512U;
        if (count > CAPTURE_POINTS) count = CAPTURE_POINTS;
        capturing = Capture_Start(samples, count, rate, &sample_hz);
        if (!capturing) {
            result.state = TEST_CAPTURE_ERROR;
            return;
        }
        started = now;
        deadline = (uint32_t)(1000.0f*count/sample_hz) + TIMEOUT_MARGIN_MS;
        return;
    }
    CaptureState state = Capture_Poll();
    if (state == CAPTURE_DONE) {
        capturing = false;
        Analyze();
    } else if (state == CAPTURE_ERROR || now-started >= deadline) {
        Capture_Stop();
        capturing = false;
        result.state = TEST_CAPTURE_ERROR;
    }
} /* SelfTest_Process：前台推进等待、采样、判定和超时处理。 */

const SelfTestResult *SelfTest_GetResult(void)
{
    return &result;
} /* SelfTest_GetResult：界面读取状态和结果。 */
