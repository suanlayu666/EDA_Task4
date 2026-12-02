/* 作用：统一时间轴生成双路打包电压和ARR，不重启硬件地更新频率及相位。 */
#include "generator.h"
#include "bsp_wave_out.h"
#include "main.h"
#include <math.h>

#define DEFAULT_FREQUENCY_HZ 1000.0f
#define DEFAULT_VPP_V 2.0f
#define DEFAULT_OFFSET_V 1.65f
#define DEFAULT_DUTY_PERCENT 50.0f
#define REFERENCE_VOLTAGE_V 3.3f
/* 片内输出缓冲开启时，DAC有效摆幅约为 0.2 V 到 VDDA-0.2 V。 */
#define OUTPUT_MIN_V 0.2f
#define OUTPUT_MAX_V (REFERENCE_VOLTAGE_V - 0.2f)
#define CYCLE_TABLE_MIN_HZ 10000U
/* 本板 TIM6 最高 84 MHz，按 10 kHz 周期和最短触发间隔预留整张表。 */
#define CYCLE_TABLE_CAPACITY (84000000U / CYCLE_TABLE_MIN_HZ / SIGNAL_MIN_TICKS)
#define MANUAL_LOW_SAMPLE_HZ 500000U
#define HALF_BUFFER_POINTS WAVE_OUT_HALF_POINTS
#define SWEEP_MIN_SAMPLE_HZ 500000U
#define SWEEP_POINTS_PER_CYCLE 8U
#define SWEEP_ENTRY_SAMPLE_HZ 1000000U
#define MAX_HOLD_US 100U
#define TRANSITION_POINTS 32U

typedef struct {
    uint32_t codes[CYCLE_TABLE_CAPACITY];
    uint16_t reloads[CYCLE_TABLE_CAPACITY];
    uint16_t positions[CYCLE_TABLE_CAPACITY];
    uint32_t count;
} ManualCycle;

typedef struct {
    GeneratorParams params;
    bool limited[2], smooth, paired;
    SignalTiming timing;
    ManualCycle cycle;
    WaveShape wave[2];
    uint32_t pair_table[WAVE_TABLE_SIZE+1U];
} WavePlan;
static WavePlan plans[2];
static volatile unsigned selected;
_Alignas(4) static uint32_t dma_buffer[2U*HALF_BUFFER_POINTS];
_Alignas(4) static uint16_t arr_buffer[2U*HALF_BUFFER_POINTS];
static uint32_t timer_hz;
static bool running;

typedef enum {
    OUTPUT_MANUAL, OUTPUT_PREPARE_MANUAL, OUTPUT_PREPARE_SWEEP, OUTPUT_START_SWEEP, OUTPUT_SWEEP
} OutputMode;
typedef struct {
    uint32_t id, serial;
    uint64_t start;
    uint64_t tail[2]; /* 重填后，旧半区最后两项仍可能在DAC/ARR流水线中。 */
    uint32_t tail_ticks[2];
} SweepMark;

static volatile OutputMode output_mode;
static WavePlan manual_entry_plan;
static unsigned pending_selected, manual_entry_halves;
static volatile bool stop_requested;
static SweepPlan sweep_plan;
static uint32_t sweep_id, phase_shift, duty_phase[2], phase_edges[4], edge_count;
static float sweep_rate_scale;
/* 只在成对半区提交成功后保留生成进度。 */
typedef struct {
    uint64_t sweep_phase, generated_ticks, knot_end, stopped_at;
    int64_t rate, slope;
    float held_hz;
    uint32_t position, current_period;
    WaveType current_type[2];
    uint16_t last_code[2], transition_start[2];
    uint32_t transition_index[2];
    bool sweep_rendered, stopped;
} RenderCursor;

static RenderCursor cursor, before_fill;
static OutputMode mode_before_fill;
static SweepMark marks[2], old_marks[2], staged_mark;
static uint32_t sweep_sample_ticks;
static ManualCycle sweep_entry_cycle;
static volatile uint32_t revision;

#define PHASE_MASK (SWEEP_PHASE_SCALE - 1U)

static inline __attribute__((always_inline))
uint64_t PhaseDelta(int64_t current, int64_t change, uint32_t ticks)
{
    /* ΔP = (r + α·Δt/2)·Δt。r和α分别为相位速度与斜率，时间单位为TIM6计数。 */
    return (uint64_t)((current + change*ticks/2) * ticks);
} /* PhaseDelta：积分当前线性频率段，而非重新设置相位。 */

static void BeginKnot(void)
{
    float start = cursor.held_hz;
    float end = cursor.held_hz;
    cursor.knot_end = UINT64_MAX;
    if (!cursor.stopped && cursor.generated_ticks < sweep_plan.duration_ticks) {
        start = Sweep_Frequency(&sweep_plan, cursor.generated_ticks);
        cursor.knot_end = Sweep_NextKnot(&sweep_plan, cursor.generated_ticks);
        /* 阶梯档位内部保持常数，换档处不做频率插值。 */
        end = sweep_plan.config.mode == SWEEP_STEP ? start : Sweep_Frequency(&sweep_plan, cursor.knot_end);
    }
    cursor.rate = (int64_t)(start*sweep_rate_scale + 0.5f);
    cursor.slope = end == start ? 0 : (int64_t)roundf((end-start)*sweep_rate_scale /
                                              (float)(cursor.knot_end-cursor.generated_ticks));
} /* BeginKnot：只在曲线端点或换档处计算频率，不在逐点路径调用expf。 */

static inline __attribute__((always_inline))
uint32_t EdgeDelay(uint64_t distance, uint64_t advance, uint32_t limit)
{
    if (distance > advance) return limit;
    /* 求 r·t+α·t²/2=相位距离。使用稳定的正根形式，避免相近数相减。 */
    float d = (float)distance;
    float r = (float)cursor.rate;
    float ticks = d/r;
    if (cursor.slope) {
        float discriminant = r*r+2.0f*(float)cursor.slope*d;
        ticks = 2.0f*d/(r + sqrtf(discriminant > 0 ? discriminant : 0));
    }
    uint32_t n = (uint32_t)ticks;
    if (PhaseDelta(cursor.rate, cursor.slope, n) < distance) ++n;
    if (n < SIGNAL_MIN_TICKS) n = SIGNAL_MIN_TICKS;
    if (n > limit) n = limit;
    return n;
} /* EdgeDelay：在候选区间内对齐方波边沿，同时满足最短触发间隔。 */

static inline __attribute__((always_inline))
uint32_t SweepCode(const WavePlan *plan, uint32_t phase)
{
    if (plan->paired) return WaveShape_PairCode(plan->pair_table, phase);
    uint32_t shifted = phase-phase_shift;
    const WaveShape *a = &plan->wave[0], *b = &plan->wave[1];
    uint16_t lo = a->type == WAVE_SQUARE ? (phase < duty_phase[0] ? a->high : a->low) : WaveShape_Code(a, phase);
    uint16_t hi = b->type == WAVE_SQUARE ? (shifted < duty_phase[1] ? b->high : b->low) : WaveShape_Code(b, shifted);
    return (uint32_t)lo | ((uint32_t)hi << 16);
} /* SweepCode：两路从同一DDS基准取样，第二路保留相位偏移。 */

__attribute__((optimize("O2","no-math-errno")))
static void FillSweep(const WavePlan *plan, uint32_t *codes, uint16_t *reloads, uint32_t count)
{
    uint32_t step = plan->smooth ? sweep_sample_ticks :
                    timer_hz/1000000U*MAX_HOLD_US;
    uint64_t phase = cursor.sweep_phase;
    unsigned edge = 0;
    if (edge_count) {
        while (edge < edge_count && ((uint64_t)phase_edges[edge] << 16) <= phase) ++edge;
        if (edge == edge_count) edge = 0;
    }
    uint64_t distance = edge_count ? (((uint64_t)phase_edges[edge] << 16) - phase) & PHASE_MASK : 0;
    for (uint32_t i = 0; i < count;) {
        if (cursor.generated_ticks >= cursor.knot_end) BeginKnot();
        uint64_t left = cursor.knot_end - cursor.generated_ticks;
        uint32_t ticks = left < step ? (uint32_t)left : step;
        if (ticks < SIGNAL_MIN_TICKS) ticks = SIGNAL_MIN_TICKS;
        else if (left > ticks && left - ticks < SIGNAL_MIN_TICKS) ticks = (uint32_t)left;

        /* 无方波边沿时批量生成固定间隔样点。ΔP每点按同一斜率递推。 */
        if (!edge_count && ticks == step && left >= step) {
            uint32_t batch = count-i;
            if (left < (uint64_t)batch*step) batch = (uint32_t)left/step;
            int64_t delta = (int64_t)PhaseDelta(cursor.rate, cursor.slope, step);
            int64_t increment = cursor.slope*step*step;
            uint64_t raw = phase;
            uint32_t end = i+batch;
            if (plan->paired) {
                const uint32_t *table = plan->pair_table;
                for (; i < end; ++i) {
                    codes[i] = WaveShape_PairCode(table, (uint32_t)(raw >> 16));
                    reloads[i] = (uint16_t)(step-1U);
                    raw += (uint64_t)delta;
                    delta += increment;
                }
            } else {
                for (; i < end; ++i) {
                    codes[i] = SweepCode(plan, (uint32_t)(raw >> 16));
                    reloads[i] = (uint16_t)(step-1U);
                    raw += (uint64_t)delta;
                    delta += increment;
                }
            }
            phase = raw & PHASE_MASK;
            cursor.generated_ticks += (uint64_t)batch*step;
            cursor.rate += cursor.slope*batch*step;
            continue;
        }
        uint64_t advance;
        uint32_t apply = ticks;
        if (left < SIGNAL_MIN_TICKS) {
            /* 间隔不可再短时，跨边界分两段积分，保持相位和档位时间。 */
            uint32_t before = (uint32_t)left;
            apply = ticks-before;
            advance = PhaseDelta(cursor.rate, cursor.slope, before);
            cursor.generated_ticks += before;
            BeginKnot();
            advance += PhaseDelta(cursor.rate, cursor.slope, apply);
        } else {
            advance = PhaseDelta(cursor.rate, cursor.slope, ticks);
            if (edge_count && distance <= advance) {
                ticks = EdgeDelay(distance, advance, ticks);
                apply = ticks;
                advance = PhaseDelta(cursor.rate, cursor.slope, ticks);
            }
        }
        codes[i] = SweepCode(plan, (uint32_t)(phase >> 16));
        reloads[i++] = (uint16_t)(ticks-1U);
        phase = (phase+advance) & PHASE_MASK;
        cursor.generated_ticks += apply;
        cursor.rate += cursor.slope*apply;
        if (edge_count) {
            if (distance > advance) distance -= advance;
            else {
                /* 只在跨过边沿时找下一个，逐点路径不遍历整个边沿表。 */
                for (unsigned crossed = 0; distance <= advance && crossed < 4; ++crossed) {
                    unsigned next = edge+1U == edge_count ? 0 : edge+1U;
                    distance += ((uint64_t)(phase_edges[next]-phase_edges[edge]) << 16);
                    edge = next;
                }
                distance -= advance;
            }
        }
    }
    cursor.sweep_phase = phase;
} /* FillSweep：沿真实ARR时间累加相位，分批复用双路电压码表。 */

static bool ReadPlayback(uint64_t *elapsed)
{
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        uint32_t version = revision;
        uint32_t index, in_sample;
        if ((version & 1U) || !WaveOut_GetPlayback(&index, &in_sample) ||
            index >= 2U*HALF_BUFFER_POINTS) continue;
        unsigned half = index/HALF_BUFFER_POINTS;
        uint32_t offset = index%HALF_BUFFER_POINTS;
        SweepMark mark = marks[half];
        uint64_t time = mark.start;
        uint32_t ticks = arr_buffer[index]+1U;
        if (offset >= HALF_BUFFER_POINTS-2U &&
            (int32_t)(mark.serial - marks[half^1U].serial) > 0) {
            /* DMA已进入另一半区，此处仍播放刚被覆盖的旧尾项。 */
            mark = old_marks[half];
            unsigned tail = offset-(HALF_BUFFER_POINTS-2U);
            time = mark.tail[tail];
            ticks = mark.tail_ticks[tail];
        } else {
            for (uint32_t i = half*HALF_BUFFER_POINTS; i < index; ++i)
                time += arr_buffer[i]+1U;
        }
        __DMB();
        if (revision != version) continue;
        if (mark.id != sweep_id) return false;
        *elapsed = time + (in_sample < ticks ? in_sample : ticks-1U);
        return true;
    }
    return false;
} /* ReadPlayback：读取当前播放时间，修正DMA预装载带来的两个数组位置差。 */

void Generator_GetSweepStatus(SweepStatus *out)
{
    *out = (SweepStatus){0};
    if (output_mode == OUTPUT_MANUAL || output_mode == OUTPUT_PREPARE_MANUAL) return;
    out->state = SWEEP_PENDING;
    out->hz = sweep_plan.config.start_hz;
    uint64_t elapsed;
    if (!ReadPlayback(&elapsed)) return;
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    bool frozen = cursor.stopped;
    uint64_t stop_tick = cursor.stopped_at;
    float freeze_hz = cursor.held_hz;
    __set_PRIMASK(mask);
    if (frozen && elapsed >= stop_tick) {
        elapsed = stop_tick;
        out->state = SWEEP_STOPPED;
        out->hz = freeze_hz;
    } else if (elapsed >= sweep_plan.duration_ticks) {
        elapsed = sweep_plan.duration_ticks;
        out->state = SWEEP_DONE;
        out->hz = sweep_plan.config.end_hz;
    } else {
        out->state = SWEEP_RUNNING;
        out->hz = Sweep_Frequency(&sweep_plan, elapsed);
    }
    out->progress = (uint16_t)(elapsed*1000U/sweep_plan.duration_ticks);
} /* Generator_GetSweepStatus：只按已播放的时间显示频率和进度。 */

static bool BuildManualCycle(const WavePlan *plan, ManualCycle *cycle, uint32_t min_ticks);

GeneratorResult Generator_SweepStart(const SweepConfig *config)
{
    if (output_mode == OUTPUT_PREPARE_MANUAL) return GENERATOR_OUTPUT_BUSY;
    SweepStatus status;
    Generator_GetSweepStatus(&status);
    if (status.state == SWEEP_PENDING || status.state == SWEEP_RUNNING) return GENERATOR_SWEEP_BUSY;
    SweepPlan next;
    if (!running || !Sweep_Build(&next, config, timer_hz)) return GENERATOR_INVALID;
    const WavePlan *plan = &plans[selected];
    WaveType type[2] = {plan->params.channel[0].type, plan->params.channel[1].type};
    float duty[2] = {plan->params.channel[0].duty, plan->params.channel[1].duty};
    SignalTiming timing;
    /* 在最高频率校验并固定归一化方波边沿。其它频率的周期更长。 */
    float max_hz = fmaxf(config->start_hz, config->end_hz);
    uint32_t shortest_period = (uint32_t)(timer_hz/(double)max_hz);
    float check_hz = timer_hz/(float)shortest_period;
    if (!SignalTiming_Build(&timing, timer_hz, check_hz,
                            plan->params.phase_deg, type, duty)) return GENERATOR_TIMING_LIMIT;
    /* 先播一个同频周期表半区，为首个 DDS 半区留下足够的生成时间。 */
    bool bridge = output_mode == OUTPUT_MANUAL && plan->smooth && plan->cycle.count &&
                  (uint64_t)plan->cycle.count*timer_hz >
                  (uint64_t)SWEEP_ENTRY_SAMPLE_HZ*plan->timing.period;
    uint32_t entry_ticks = (timer_hz + SWEEP_ENTRY_SAMPLE_HZ - 1U)/SWEEP_ENTRY_SAMPLE_HZ;
    if (bridge && !BuildManualCycle(plan, &sweep_entry_cycle, entry_ticks))
        return GENERATOR_TIMING_LIMIT;
    /* IRQ保持使用旧扫频配置，直到下一次安全重填才采用新配置。 */
    uint32_t edges[4];
    for (unsigned i = 0; i < timing.count; ++i)
        edges[i] = (uint32_t)(((uint64_t)timing.edge[i] << 32)/timing.period);
    uint32_t shift = (uint32_t)(((uint64_t)timing.shift << 32)/timing.period);
    uint32_t high[2];
    high[0] = (uint32_t)(((uint64_t)timing.high[0] << 32)/timing.period);
    uint32_t fall = (timing.shift + timing.high[1]) % timing.period;
    high[1] = (uint32_t)(((uint64_t)fall << 32)/timing.period) - shift;
    /* 低频扫频使用较长采样间隔，缩短单位时间内的DMA重填工作。 */
    uint32_t target = (uint32_t)ceilf(max_hz*SWEEP_POINTS_PER_CYCLE);
    if (target < SWEEP_MIN_SAMPLE_HZ) target = SWEEP_MIN_SAMPLE_HZ;
    uint32_t ticks = timer_hz/target;
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    ++sweep_id;
    sweep_sample_ticks = ticks;
    sweep_plan = next;
    phase_shift = shift;
    duty_phase[0] = high[0];
    duty_phase[1] = high[1];
    edge_count = timing.count;
    for (unsigned i = 0; i < edge_count; ++i) phase_edges[i] = edges[i];
    stop_requested = false;
    __DMB();
    output_mode = bridge ? OUTPUT_PREPARE_SWEEP : OUTPUT_START_SWEEP;
    __set_PRIMASK(mask);
    return GENERATOR_OK;
} /* Generator_SweepStart：校验边沿并排队，输出流始终保持运行。 */

void Generator_SweepStop(void)
{
    SweepStatus status;
    Generator_GetSweepStatus(&status);
    if (status.state == SWEEP_PENDING || status.state == SWEEP_RUNNING) stop_requested = true;
} /* Generator_SweepStop：下次重填时冻结频率，已排队数据自然播完。 */

static inline __attribute__((always_inline))
uint16_t Sample(const WaveShape *wave, uint32_t phase, uint32_t local, uint32_t high)
{
    return wave->type==WAVE_SQUARE ? (local<high ? wave->high : wave->low) : WaveShape_Code(wave,phase);
} /* Sample：方波按整数边沿取值，其他波形按归一化相位取样。 */

static inline __attribute__((always_inline))
uint32_t ManualCode(const WavePlan *plan, uint32_t p)
{
    const SignalTiming *t = &plan->timing;
    uint32_t p2 = p >= t->shift ? p-t->shift : p+t->period-t->shift;
    /* P = floor(位置 × 2^32 / N)，用同一份预计算倒数。 */
    uint32_t phase1 = (uint32_t)(((uint64_t)p*t->phase_rate)>>16);
    uint32_t phase2 = (uint32_t)(((uint64_t)p2*t->phase_rate)>>16);
    uint32_t ch1 = Sample(&plan->wave[0], phase1, p, t->high[0]);
    uint32_t ch2 = Sample(&plan->wave[1], phase2, p2, t->high[1]);
    return ch1 | (ch2<<16);
} /* ManualCode：按共同周期位置生成双路打包码。 */

static void FitSawtoothRange(ManualCycle *cycle, const WaveShape *wave, uint32_t shift)
{
    const uint32_t dac_mask = 0x0FFFU;
    uint32_t minimum = dac_mask;
    uint32_t maximum = 0;
    for (uint32_t i = 0; i < cycle->count; ++i) {
        uint32_t code = (cycle->codes[i] >> shift) & dac_mask;
        if (code < minimum) minimum = code;
        if (code > maximum) maximum = code;
    }

    uint32_t sampled_span = maximum - minimum;
    if (sampled_span == 0U) return;

    /* 周期回绕直接取下一周期的首点，按本周期真正采到的范围补齐端点。 */
    uint32_t target_span = wave->high - wave->low;
    for (uint32_t i = 0; i < cycle->count; ++i) {
        uint32_t code = (cycle->codes[i] >> shift) & dac_mask;
        uint32_t scaled = wave->low +
            ((code - minimum) * target_span + sampled_span/2U) / sampled_span;
        cycle->codes[i] = (cycle->codes[i] & ~(dac_mask << shift)) | (scaled << shift);
    }
}

static bool BuildManualCycle(const WavePlan *plan, ManualCycle *cycle, uint32_t min_ticks)
{
    const SignalTiming *t = &plan->timing;
    cycle->count = 0;
    if (t->period > timer_hz/CYCLE_TABLE_MIN_HZ) return true;

    if (min_ticks < SIGNAL_MIN_TICKS) min_ticks = SIGNAL_MIN_TICKS;

    /* 方波边沿作为段的起点。没有方波时，整个周期是一段。 */
    uint32_t segments = t->count ? t->count : 1U;
    for (uint32_t i=0; i<segments; ++i) {
        uint32_t start = t->count ? t->edge[i] : 0U;
        uint32_t end = i+1U < segments ? t->edge[i+1U] :
                       t->period + (t->count ? t->edge[0] : 0U);
        uint32_t span = end-start;
        if (span < SIGNAL_MIN_TICKS) return false;
        /* 将每段能容纳的样点排满。扫频交接的短区段保留方波边沿。 */
        uint32_t parts = plan->smooth && span >= min_ticks ? span/min_ticks : 1U;
        if (parts > CYCLE_TABLE_CAPACITY-cycle->count) return false;
        for (uint32_t k=0; k<parts; ++k) {
            /* 均分整数计数：相邻分点之差是保持时间，所有差值之和等于一周期。 */
            uint32_t left = start + span*k/parts;
            uint32_t right = start + span*(k+1U)/parts;
            uint32_t pos = left % t->period;
            uint32_t index = cycle->count++;
            cycle->positions[index] = (uint16_t)pos;
            cycle->codes[index] = ManualCode(plan, pos);
            cycle->reloads[index] = (uint16_t)(right-left-1U);
        }
    }
    for (unsigned ch = 0; ch < GENERATOR_CHANNELS; ++ch) {
        if (plan->wave[ch].type == WAVE_SAWTOOTH) {
            FitSawtoothRange(cycle, &plan->wave[ch], 16U*ch);
        }
    }
    return true;
} /* BuildManualCycle：前台准备高频一周期，方波边沿按计划落点。 */

__attribute__((optimize("O2")))
static void CopyManualCycle(const WavePlan *plan, const ManualCycle *cycle,
                            uint32_t *codes, uint16_t *reloads, uint32_t count)
{
    /* 周期表按相对首点的相位递增；二分定位，避免10kHz的525点线性扫描。
     * 方波首边沿可能非零，先转到以首点为零的循环坐标。 */
    uint32_t period=plan->timing.period, origin=cycle->positions[0];
    uint32_t target=(cursor.position+period-origin)%period;
    uint32_t low=0,high=cycle->count;
    while (low<high) {
        uint32_t middle=low+(high-low)/2U;
        uint32_t position=(cycle->positions[middle]+period-origin)%period;
        if (position<target) low=middle+1U;
        else high=middle;
    }
    uint32_t slot=low==cycle->count ? 0U : low;
    uint32_t distance=(cycle->positions[slot]+period-cursor.position)%period;

    uint32_t written = 0;
    if (distance >= SIGNAL_MIN_TICKS) {
        /* 改频或扫频退出后，先在原相位输出一项，再接入周期表。 */
        codes[0] = ManualCode(plan, cursor.position);
        reloads[0] = (uint16_t)(distance-1U);
        written = 1;
    }
    /* 小于最短硬件间隔时直接接入下一个表点，提前量不足16计数。 */
    uint32_t remaining = count-written;
    uint32_t seed = remaining < cycle->count ? remaining : cycle->count;
    uint32_t first = cycle->count-slot;
    if (first > seed) first = seed;
    WaveOut_CopyPairs(codes+written, reloads+written, cycle->codes+slot, cycle->reloads+slot, first);
    if (first < seed) {
        WaveOut_CopyPairs(codes+written+first, reloads+written+first,
                          cycle->codes, cycle->reloads, seed-first);
    }
    for (uint32_t filled=seed; filled<remaining;) {
        uint32_t copy = remaining-filled;
        if (copy > filled) copy = filled;
        WaveOut_CopyPairs(codes+written+filled, reloads+written+filled,
                          codes+written, reloads+written, copy);
        filled += copy;
    }
    cursor.position = cycle->positions[(slot+remaining)%cycle->count];
} /* CopyManualCycle：复制周期数据并保存下一项位置供跨半区续播。 */

__attribute__((optimize("O2")))
static void FillManual(const WavePlan *plan, const ManualCycle *cycle,
                       uint32_t *codes, uint16_t *reloads, uint32_t count)
{
    const SignalTiming *t=&plan->timing;
    if (cursor.current_period!=t->period) {
        /* 改频保留周期位置比例，两路仍共享同一实际周期。 */
        cursor.position=cursor.current_period ? (uint32_t)((uint64_t)cursor.position*t->period/cursor.current_period) : 0;
        cursor.current_period=t->period;
    }
    if (cycle->count) {
        CopyManualCycle(plan, cycle, codes, reloads, count);
        return;
    }
    bool smooth=plan->smooth || cursor.transition_index[0]<TRANSITION_POINTS || cursor.transition_index[1]<TRANSITION_POINTS;
    uint32_t step=smooth ? timer_hz/MANUAL_LOW_SAMPLE_HZ : timer_hz/1000000U*MAX_HOLD_US;
    uint32_t p=cursor.position, period=t->period, shift=t->shift;
    uint64_t phase_rate=t->phase_rate;
    /* CH2相位=P1-shift/N；共同基准只需一次64位乘法，逐点不做除法。 */
    uint32_t manual_shift=(uint32_t)(((uint64_t)shift*phase_rate)>>16);
    const WaveShape *w0=&plan->wave[0], *w1=&plan->wave[1];
    if (plan->paired) {
        uint32_t phase=(uint32_t)(((uint64_t)p*phase_rate)>>16);
        uint32_t delta=(uint32_t)(((uint64_t)step*phase_rate)>>16);
        for (uint32_t i=0;i<count;++i) {
            codes[i]=WaveShape_PairCode(plan->pair_table,phase);
            uint32_t left = period-p;
            if (left <= step+SIGNAL_MIN_TICKS-1U) {
                uint32_t ticks = left < SIGNAL_MIN_TICKS ? SIGNAL_MIN_TICKS : left;
                reloads[i] = (uint16_t)(ticks-1U);
                p = ticks-left;
                phase = (uint32_t)(((uint64_t)p*phase_rate)>>16);
            } else {
                reloads[i] = (uint16_t)(step-1U);
                p += step;
                phase += delta;
            }
        }
    } else {
        uint32_t distance=UINT32_MAX, edge=0;
        if (t->count) {
            while (edge<t->count && t->edge[edge]<=p) ++edge;
            if (edge==t->count) edge=0;
            distance=t->edge[edge]>p ? t->edge[edge]-p : period-p+t->edge[edge];
        }
        for (uint32_t i=0;i<count;++i) {
            uint32_t local=p>=shift ? p-shift : p+period-shift;
            uint32_t phase=(uint32_t)(((uint64_t)p*phase_rate)>>16);
            uint16_t v0=Sample(w0,phase,p,t->high[0]);
            uint16_t v1=Sample(w1,phase-manual_shift,local,t->high[1]);
            uint32_t ticks=step;
            if (t->count) {
                if (distance<SIGNAL_MIN_TICKS) ticks=SIGNAL_MIN_TICKS;
                else if (distance<=step) ticks=distance;
                else if (distance-step<SIGNAL_MIN_TICKS) ticks=smooth ? distance : distance-SIGNAL_MIN_TICKS;
            } else if (period-p <= step+SIGNAL_MIN_TICKS-1U) {
                uint32_t left = period-p;
                ticks = left < SIGNAL_MIN_TICKS ? SIGNAL_MIN_TICKS : left;
            }
            codes[i]=(uint32_t)v0 | ((uint32_t)v1<<16);
            reloads[i]=(uint16_t)(ticks-1U); /* 同一下标：两路电压及随后保持时间。 */
            p+=ticks;
            if (p>=period) p-=period;
            if (t->count) {
                if (ticks>=distance) {
                    /* 每到边沿才查下一事件，不再逐样扫描所有边沿。 */
                    if (++edge==t->count) edge=0;
                    distance=t->edge[edge]>p ? t->edge[edge]-p : period-p+t->edge[edge];
                } else distance-=ticks;
            }
        }
    }
    cursor.position=p;
} /* FillManual：沿共同整数周期生成固定频率数据。 */

__attribute__((optimize("O2")))
static void FillBuffer(uint32_t *codes, uint16_t *reloads, uint32_t count)
{
    const WavePlan *plan = output_mode==OUTPUT_PREPARE_MANUAL ? &manual_entry_plan : &plans[selected];
    before_fill = cursor;
    mode_before_fill = output_mode;
    staged_mark.id = 0;
    for (unsigned ch=0;ch<2;++ch)
        if (cursor.current_type[ch]!=plan->params.channel[ch].type) {
            cursor.current_type[ch]=plan->params.channel[ch].type;
            cursor.transition_start[ch]=cursor.last_code[ch];cursor.transition_index[ch]=0;
        }

    OutputMode mode = output_mode;
    if (mode == OUTPUT_START_SWEEP) {
        if (!cursor.sweep_rendered && cursor.current_period)
            cursor.sweep_phase = ((uint64_t)cursor.position << 32)/cursor.current_period << 16;
        cursor.generated_ticks = 0;
        cursor.knot_end = 0;
        cursor.stopped = false;
        cursor.held_hz = sweep_plan.config.end_hz;
        cursor.sweep_rendered = true;
        output_mode = OUTPUT_SWEEP;
    }
    if (mode == OUTPUT_MANUAL || mode == OUTPUT_PREPARE_MANUAL || mode == OUTPUT_PREPARE_SWEEP) {
        if (cursor.sweep_rendered) {
            cursor.current_period = plan->timing.period;
            cursor.position = (uint32_t)(((cursor.sweep_phase >> 16)*cursor.current_period) >> 32);
            cursor.sweep_rendered = false;
        }
        const ManualCycle *cycle = mode == OUTPUT_PREPARE_SWEEP ? &sweep_entry_cycle : &plan->cycle;
        FillManual(plan, cycle, codes, reloads, count);
        if (mode == OUTPUT_PREPARE_SWEEP) output_mode = OUTPUT_START_SWEEP;
    } else if (stop_requested && !cursor.stopped && cursor.generated_ticks < sweep_plan.duration_ticks) {
        cursor.stopped = true;
        cursor.stopped_at = cursor.generated_ticks;
        cursor.held_hz = Sweep_Frequency(&sweep_plan, cursor.generated_ticks);
        cursor.knot_end = cursor.generated_ticks;
    }

    if (mode == OUTPUT_START_SWEEP || mode == OUTPUT_SWEEP) {
        staged_mark.id = sweep_id;
        staged_mark.start = cursor.generated_ticks;
        FillSweep(plan, codes, reloads, count);
        staged_mark.tail_ticks[1] = reloads[count-1U]+1U;
        staged_mark.tail_ticks[0] = reloads[count-2U]+1U;
        staged_mark.tail[1] = cursor.generated_ticks-staged_mark.tail_ticks[1];
        staged_mark.tail[0] = staged_mark.tail[1]-staged_mark.tail_ticks[0];
    }
    /* 切换类型才做32点过渡，稳态逐点路径不读写过渡状态。 */
    for (unsigned ch=0;ch<2;++ch) {
        uint32_t n=0, bit=ch*16U;
        while (n<count && cursor.transition_index[ch]<TRANSITION_POINTS) {
            int32_t a=cursor.transition_start[ch], b=(codes[n]>>bit)&0x0FFFU;
            uint32_t v=(uint32_t)(a+(b-a)*(int32_t)cursor.transition_index[ch]/(int32_t)TRANSITION_POINTS);
            codes[n]=(codes[n]&~(0x0FFFU<<bit)) | (v<<bit);
            ++n;++cursor.transition_index[ch];
        }
        cursor.last_code[ch]=(uint16_t)((codes[count-1U]>>bit)&0x0FFFU);
    }
} /* FillBuffer：生成下一半区和时间记录，等DMA驱动安全发布。 */

__attribute__((optimize("O2")))
static void FinishBuffer(uint32_t half, bool published)
{
    if (!published) {
        cursor = before_fill;
        output_mode = mode_before_fill;
        return;
    }
    ++revision;
    __DMB();
    old_marks[half] = marks[half];
    marks[half] = staged_mark;
    marks[half].serial = revision;
    __DMB();
    ++revision;
    if (output_mode==OUTPUT_PREPARE_MANUAL) {
        manual_entry_halves|=1U<<half;
        if (manual_entry_halves==3U) {
            selected=pending_selected;
            output_mode=OUTPUT_MANUAL;
        }
    }
} /* 发布已提交半区的播放时间，或丢弃过期半区的生成进度。 */

GeneratorResult Generator_Set(unsigned channel, GeneratorField field, float value)
{
    if (channel>=2 || !isfinite(value) || !timer_hz) return GENERATOR_INVALID;
    if (output_mode==OUTPUT_PREPARE_MANUAL) return GENERATOR_OUTPUT_BUSY;
    SweepStatus sweep;
    Generator_GetSweepStatus(&sweep);
    if (sweep.state == SWEEP_RUNNING || sweep.state == SWEEP_PENDING) return GENERATOR_SWEEP_BUSY;
    WavePlan *next=&plans[selected^1U];
    next->params=plans[selected].params;
    if (sweep.state != SWEEP_IDLE) next->params.hz = sweep.hz;
    next->limited[0]=plans[selected].limited[0];next->limited[1]=plans[selected].limited[1];
    GeneratorChannel *p=&next->params.channel[channel];
    switch (field) {
    case GENERATOR_WAVE:
        if (value<0 || value>=WAVE_COUNT || value!=floorf(value)) return GENERATOR_INVALID;
        p->type=(WaveType)(unsigned)value;break;
    case GENERATOR_FREQUENCY:
        if (value<GENERATOR_MIN_HZ || value>GENERATOR_MAX_HZ) return GENERATOR_INVALID;
        next->params.hz=value;break;
    case GENERATOR_PHASE:
        if (value<0 || value>360) return GENERATOR_INVALID;
        next->params.phase_deg=value;break;
    case GENERATOR_VPP:
        if (value<GENERATOR_MIN_V || value>GENERATOR_MAX_V) return GENERATOR_INVALID;
        /* 先将 Vpp 限到可用摆幅，再按 Offset ± Vpp/2 调整偏置。 */
        p->vpp=fminf(value, OUTPUT_MAX_V-OUTPUT_MIN_V);
        p->offset=fminf(OUTPUT_MAX_V-p->vpp/2, fmaxf(OUTPUT_MIN_V+p->vpp/2,p->offset));
        next->limited[channel]=value-p->vpp>0.000001f ||
            fabsf(p->offset-plans[selected].params.channel[channel].offset)>0.000001f;
        break;
    case GENERATOR_OFFSET:
        if (value<GENERATOR_MIN_V || value>GENERATOR_MAX_V) return GENERATOR_INVALID;
        /* 先为最小 Vpp 留出半幅，再按偏置到两条边界的距离限幅。 */
        p->offset=fminf(OUTPUT_MAX_V-GENERATOR_MIN_V/2,
                        fmaxf(OUTPUT_MIN_V+GENERATOR_MIN_V/2,value));
        p->vpp=fminf(p->vpp,2*fminf(p->offset-OUTPUT_MIN_V,OUTPUT_MAX_V-p->offset));
        next->limited[channel]=fabsf(p->offset-value)>0.000001f ||
            fabsf(p->vpp-plans[selected].params.channel[channel].vpp)>0.000001f;
        break;
    case GENERATOR_DUTY:
        if (p->type!=WAVE_SQUARE || value<GENERATOR_MIN_DUTY || value>GENERATOR_MAX_DUTY)
            return GENERATOR_INVALID;
        p->duty=value;break;
    default:return GENERATOR_INVALID;
    }
    WaveType types[2]={next->params.channel[0].type,next->params.channel[1].type};
    float duties[2]={next->params.channel[0].duty,next->params.channel[1].duty};
    if (!SignalTiming_Build(&next->timing,timer_hz,next->params.hz,
                            next->params.phase_deg,types,duties)) return GENERATOR_TIMING_LIMIT;
    next->smooth=types[0]!=WAVE_SQUARE || types[1]!=WAVE_SQUARE;
    for (unsigned ch=0;ch<2;++ch) {
        const GeneratorChannel *c=&next->params.channel[ch];
        if (!WaveShape_Build(&next->wave[ch],c->type,c->vpp,c->offset,REFERENCE_VOLTAGE_V))
            return GENERATOR_INVALID;
    }
    next->paired=(types[0]==WAVE_SINE || types[0]==WAVE_TRIANGLE) &&
                 (types[1]==WAVE_SINE || types[1]==WAVE_TRIANGLE);
    if (next->paired) {
        uint32_t shift=(uint32_t)(((uint64_t)next->timing.shift*next->timing.phase_rate)>>16);
        WaveShape_Pack(next->pair_table,next->wave,shift);
    }
    if (!BuildManualCycle(next, &next->cycle, SIGNAL_MIN_TICKS)) return GENERATOR_TIMING_LIMIT;
    float old_hz=sweep.state==SWEEP_IDLE ? plans[selected].params.hz : sweep.hz;
    bool bridge=running && next->cycle.count==0 && old_hz>=CYCLE_TABLE_MIN_HZ;
    if (bridge) {
        /* 从高采样率切到低频计算路径，先把两个DMA半区换成低采样率的旧波形。
         * 旧频率/相位继续推进，随后才用较长窗口生成新参数，避免永久超时。 */
        manual_entry_plan=plans[selected];
        manual_entry_plan.params.hz=old_hz;
        WaveType old_types[2]={manual_entry_plan.params.channel[0].type,manual_entry_plan.params.channel[1].type};
        float old_duties[2]={manual_entry_plan.params.channel[0].duty,manual_entry_plan.params.channel[1].duty};
        if (!SignalTiming_Build(&manual_entry_plan.timing,timer_hz,old_hz,
                                manual_entry_plan.params.phase_deg,old_types,old_duties) ||
            !BuildManualCycle(&manual_entry_plan,&manual_entry_plan.cycle,timer_hz/MANUAL_LOW_SAMPLE_HZ))
            return GENERATOR_TIMING_LIMIT;
    }
    uint32_t mask=__get_PRIMASK();
    __disable_irq();
    pending_selected=selected^1U;
    manual_entry_halves=0;
    __DMB();
    if (bridge) output_mode=OUTPUT_PREPARE_MANUAL;
    else { selected=pending_selected;output_mode=OUTPUT_MANUAL; }
    __set_PRIMASK(mask);
    return GENERATOR_OK;
} /* Generator_Set：计算备用双路计划，成功后一次提交；失败保留原输出。 */

bool Generator_Init(void)
{
    timer_hz = WaveOut_Init();
    if (timer_hz < GENERATOR_MAX_HZ * SIGNAL_MIN_TICKS * 4U) return false;
    sweep_rate_scale = (float)SWEEP_PHASE_SCALE/timer_hz;
    output_mode = OUTPUT_MANUAL;
    selected=0;
    plans[0].params.hz=DEFAULT_FREQUENCY_HZ;
    plans[0].params.phase_deg=0;
    for (unsigned ch=0;ch<2;++ch) {
        plans[0].params.channel[ch]=(GeneratorChannel){WAVE_SINE,DEFAULT_VPP_V,DEFAULT_OFFSET_V,DEFAULT_DUTY_PERCENT};
        plans[0].limited[ch]=false;
    }
    if (Generator_Set(0,GENERATOR_WAVE,WAVE_SINE)!=GENERATOR_OK) return false;
    cursor.position=0;cursor.current_period=plans[selected].timing.period;
    for (unsigned ch=0;ch<2;++ch) {
        cursor.current_type[ch]=WAVE_SINE;cursor.transition_index[ch]=TRANSITION_POINTS;
        cursor.last_code[ch]=WaveShape_Code(&plans[selected].wave[ch],0);
    }
    FillBuffer(dma_buffer,arr_buffer,2U*HALF_BUFFER_POINTS);
    running=WaveOut_Start(dma_buffer,arr_buffer,2U*HALF_BUFFER_POINTS,FillBuffer,FinishBuffer);
    return running;
} /* Generator_Init：两个通道准备完成后一起启动，初始化阶段不产生相位差。 */

void Generator_GetStatus(GeneratorStatus *out)
{
    const WavePlan *p=&plans[output_mode==OUTPUT_PREPARE_MANUAL ? pending_selected : selected];
    out->params=p->params;out->running=running;
    out->digital_hz=p->timing.period ? timer_hz/(float)p->timing.period : 0;
    out->digital_phase=p->timing.period ? 360.0f*p->timing.shift/p->timing.period : 0;
    for (unsigned ch=0;ch<2;++ch) {
        out->limited[ch]=p->limited[ch];
        out->digital_duty[ch]=p->timing.period ? 100.0f*p->timing.high[ch]/p->timing.period : 0;
    }
    SweepStatus sweep;
    Generator_GetSweepStatus(&sweep);
    if (sweep.state >= SWEEP_RUNNING) {
        out->params.hz = out->digital_hz = sweep.hz;
        if (!p->paired) out->digital_phase = phase_shift*(360.0f/4294967296.0f);
        for (unsigned ch = 0; ch < 2; ++ch)
            out->digital_duty[ch] = duty_phase[ch]*(100.0f/4294967296.0f);
    }
    if (out->digital_phase == 0.0f && p->params.phase_deg == 360.0f)
        out->digital_phase = 360.0f;
} /* Generator_GetStatus：返回两路生效配置及数字推算值，不冒充模拟测量。 */
