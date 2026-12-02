/* 作用：绘制双路参数、共用数字键盘、自检及扫频页面。 */
#include "ui.h"
#include "ui_calibration.h"
#include "generator.h"
#include "bsp_wave_out.h"
#include "self_test.h"
#include "lcd.h"
#include "screen_config.h"
#include "touch.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PREVIEW_TOP 4U
#define PREVIEW_HEIGHT 68U
#define WAVE_TOP 78U
#define WAVE_STEP 26U
#define WAVE_HEIGHT 22U
#define PARAM_TOP 132U
#define PARAM_STEP 26U
#define PARAM_HEIGHT 22U
#define CHANNEL_PARAM_TOP 186U
#define LIMIT_TOP 266U

static const char *names[] = { "Freq", "Vpp", "Offset", "Duty", "Phase" };
static const char *units[] = { "Hz", "V", "V", "%", "deg" };
static GeneratorField editing = GENERATOR_WAVE;
static bool previous_down, have_position;
static TouchPoint position;
static char input[14];
static uint32_t scan_ms;
static unsigned active_channel, shown_channel;
static GeneratorStatus shown;
static bool home_error, frequency_khz, test_page;
static enum {
    OUTPUT_STATUS_OK, OUTPUT_STATUS_STOPPED, OUTPUT_STATUS_LATE,
    OUTPUT_STATUS_SYNC, OUTPUT_STATUS_DMA, OUTPUT_STATUS_UNDERRUN
} output_status_shown;
static SelfTestState displayed_test_state;

typedef enum {
    SWEEP_EDIT_NONE, SWEEP_EDIT_START, SWEEP_EDIT_END, SWEEP_EDIT_STEP,
    SWEEP_EDIT_TIME, SWEEP_EDIT_DWELL
} SweepField;

static SweepField sweep_edit;
static bool sweep_page;
static SweepStatus displayed_sweep;
static uint32_t sweep_ui_ms;
static SweepConfig sweep_config = {
    .mode = SWEEP_LINEAR, .start_hz = 1000, .end_hz = 5000,
    .duration_ms = 4000, .step_hz = 1000, .dwell_ms = 500
};

static void DrawSweep(void);
static bool SetSweepField(double value);

static void Label(uint16_t x, uint16_t y, const char *text, uint16_t color)
{
    POINT_COLOR = color;
    BACK_COLOR = WHITE;
    LCD_ShowString(x, y, lcddev.width - x, 18, 16, (u8 *)text);
} /* Label：使用题目LCD函数显示一行文字。 */

static void Button(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                   const char *text, bool selected)
{
    uint16_t background = selected ? BLUE : WHITE;
    LCD_Fill(x, y, x + w, y + h, background);
    POINT_COLOR = BLUE;
    LCD_DrawRectangle(x, y, x + w, y + h);
    POINT_COLOR = selected ? WHITE : BLACK;
    BACK_COLOR = background;
    LCD_ShowString(x + 3U, y + (h - 16U)/2U, w - 6U, 16, 16, (u8 *)text);
    BACK_COLOR = WHITE;
} /* Button：绘制参数入口或波形按钮，蓝底表示当前波形。 */

static bool Inside(uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
    return position.x >= x && position.x <= x + w &&
           position.y >= y && position.y <= y + h;
} /* Inside：检查触摸释放点是否位于按钮内。 */

static void ShowLimited(uint16_t left)
{
    /* “已限幅”16×16点阵，使用LCD_DrawPoint绘制，不引入图形库。 */
    static const uint16_t glyph[3][16] = {
        {0x0000,0x3FF0,0x0010,0x0010,0x2010,0x2010,0x3FF0,0x2010,
         0x2000,0x2000,0x2010,0x2008,0x2018,0x3FF0,0x0000,0x0000},
        {0x0000,0x7DF8,0x4908,0x4908,0x59F8,0x5108,0x51F8,0x4940,
         0x4548,0x455C,0x4D20,0x7930,0x4198,0x41CE,0x0304,0x0000},
        {0x1000,0x11FE,0x1000,0x7CFC,0x5484,0x5484,0x54FC,0x5400,
         0x55FE,0x5522,0x5DFE,0x5122,0x1122,0x11FE,0x1102,0x0000}
    };
    POINT_COLOR = RED;
    for (unsigned c = 0; c < 3; ++c)
        for (unsigned y = 0; y < 16; ++y)
            for (unsigned x = 0; x < 16; ++x)
                if (glyph[c][y] & (0x8000U >> x)) LCD_DrawPoint(left+c*16U+x, LIMIT_TOP+y);
} /* ShowLimited：显示题目要求的中文限幅提示。 */

static void DrawPreview(uint16_t x, uint16_t w, unsigned ch,
                        WaveType type, float duty)
{
    Button(x, PREVIEW_TOP, w, 24, ch ? "CH2" : "CH1", ch == active_channel);
    LCD_Fill(x, 29, x+w, PREVIEW_TOP+PREVIEW_HEIGHT, WHITE);
    POINT_COLOR = ch ? RED : BLUE;
    uint16_t start = x+6U, span = w-12U, end = start+span;
    const uint16_t top=36, bottom=64, middle=(top+bottom)/2U;

    if (type == WAVE_SQUARE) {
        /* 上升沿到下降沿的水平长度 = 图宽 × Duty / 100。 */
        uint16_t fall = start+(uint16_t)(span*duty/100.0f+0.5f);
        LCD_DrawLine(start, top, fall, top);
        LCD_DrawLine(fall, top, fall, bottom);
        LCD_DrawLine(fall, bottom, end, bottom);
    } else if (type == WAVE_TRIANGLE) {
        LCD_DrawLine(start, bottom, start+span/2U, top);
        LCD_DrawLine(start+span/2U, top, end, bottom);
    } else if (type == WAVE_SAWTOOTH) {
        LCD_DrawLine(start, bottom, end, top);
        LCD_DrawLine(end, top, end, bottom);
    } else {
        uint16_t prev_x=start, prev_y=middle;
        for (unsigned i=1; i<=24; ++i) {
            /* 一周期示意：y = 中线 − 振幅 × sin(2πi/24)。 */
            uint16_t px=start+span*i/24U;
            uint16_t py=(uint16_t)(middle-14.0f*sinf(6.2831853f*i/24.0f)+0.5f);
            LCD_DrawLine(prev_x, prev_y, px, py);
            prev_x=px;
            prev_y=py;
        }
    }
} /* DrawPreview：绘制归一化的一周期示意，点击该区域选择通道。 */

static void DrawValue(uint16_t x, uint16_t y, uint16_t w, const char *name,
                      float value, const char *unit, bool available)
{
    char line[40];
    uint32_t v=(uint32_t)(value*1000.0f+0.5f);
    if (available)
        snprintf(line, sizeof line, "%s %lu.%03lu%s", name,
                 (unsigned long)(v/1000U), (unsigned long)(v%1000U), unit);
    else
        snprintf(line, sizeof line, "%s --", name);
    Button(x, y, w, PARAM_HEIGHT, line, false);
} /* DrawValue：带单位显示生效参数，非方波占空比显示为横线。 */

static void DrawOutputStatus(bool running, bool full)
{
    WaveOutStats stats;
    WaveOut_GetStats(&stats);
    static const char *const messages[] = {
        [OUTPUT_STATUS_STOPPED] = "Output stopped",
        [OUTPUT_STATUS_LATE] = "Output refill late",
        [OUTPUT_STATUS_SYNC] = "Output DMA out of sync",
        [OUTPUT_STATUS_DMA] = "Output DMA transfer error",
        [OUTPUT_STATUS_UNDERRUN] = "DAC DMA underrun",
    };
    unsigned status = OUTPUT_STATUS_OK;
    if (!running) status = OUTPUT_STATUS_STOPPED;
    else if (stats.dac_underrun) status = OUTPUT_STATUS_UNDERRUN;
    else if (stats.dma_errors || stats.arr_errors) status = OUTPUT_STATUS_DMA;
    else if (stats.sync_errors) status = OUTPUT_STATUS_SYNC;
    else if (stats.late_count) status = OUTPUT_STATUS_LATE;

    if (!full && (home_error || status == output_status_shown)) return;
    LCD_Fill(8, 300, lcddev.width-9U, 318, WHITE);
    if (messages[status]) Label(8, 300, messages[status], RED);
    output_status_shown = status;
}

static void DrawHome(bool full)
{
    GeneratorStatus s;
    Generator_GetStatus(&s);
    bool changed_channel=shown_channel!=active_channel;
    WaveType current=s.params.channel[active_channel].type;
    WaveType previous=shown.params.channel[shown_channel].type;
    uint16_t w=(lcddev.width-36U)/2U;
    if (full) {
        LCD_Clear(WHITE);
        Button(64U, LIMIT_TOP, 54, 22, "TEST", false);
        Button(178U, LIMIT_TOP, 50, 22, "SWEEP", false);
    }

    for (unsigned ch=0; ch<2; ++ch) {
        uint16_t x=12U+ch*(w+12U);
        const GeneratorChannel *c=&s.params.channel[ch];
        const GeneratorChannel *old=&shown.params.channel[ch];
        bool square=c->type==WAVE_SQUARE;
        bool duty_changed=s.digital_duty[ch]!=shown.digital_duty[ch];
        if (full || changed_channel || c->type!=old->type || (square && duty_changed))
            DrawPreview(x, w, ch, c->type, s.digital_duty[ch]);
        if (full || c->vpp!=old->vpp)
            DrawValue(x, CHANNEL_PARAM_TOP, w, "Vpp", c->vpp, "V", true);
        if (full || c->offset!=old->offset)
            DrawValue(x, CHANNEL_PARAM_TOP+PARAM_STEP, w, "Off", c->offset, "V", true);
        if (full || square!=(old->type==WAVE_SQUARE) || (square && duty_changed))
            DrawValue(x, CHANNEL_PARAM_TOP+2U*PARAM_STEP, w, "Duty", s.digital_duty[ch], "%", square);
        if (full || s.limited[ch]!=shown.limited[ch]) {
            if (!full) LCD_Fill(x,LIMIT_TOP,x+47U,LIMIT_TOP+15U,WHITE);
            if (s.limited[ch]) ShowLimited(x);
        }
    }
    for (unsigned i=0; i<WAVE_COUNT; ++i)
        if (full || (previous!=current && (i==(unsigned)previous || i==(unsigned)current)))
            Button(12U+(i%2U)*(w+12U),WAVE_TOP+(i/2U)*WAVE_STEP,
                   w,WAVE_HEIGHT,WaveShape_Name((WaveType)i),i==(unsigned)current);
    if (full || s.params.hz!=shown.params.hz)
        DrawValue(12, PARAM_TOP, lcddev.width-24U, "Freq", s.params.hz, " Hz", true);
    if (full || s.digital_phase != shown.digital_phase)
        DrawValue(12, PARAM_TOP+PARAM_STEP, lcddev.width-24U, "Phase", s.digital_phase, " deg", true);
    bool redraw_status = full || home_error;
    home_error = false;
    DrawOutputStatus(s.running, redraw_status);
    shown=s;
    shown_channel=active_channel;
    editing=GENERATOR_WAVE;
    previous_down=false;
    have_position=false;
} /* DrawHome：同时显示双路参数和共享参数，同页更新只重画相关区域。 */

static void DrawInput(void)
{
    LCD_Fill(8, 28, lcddev.width-9U, 48, WHITE);
    Label(8, 28, input[0] ? input : "_", BLUE);
} /* DrawInput：刷新数字键盘的输入字符串。 */

static void DrawKeyboardHeader(void)
{
    if (sweep_edit != SWEEP_EDIT_NONE) {
        static const char *titles[] = {"", "Start (Hz)", "End (Hz)", "Step (Hz)", "Time (s)", "Dwell (s)"};
        Label(8, 6, titles[sweep_edit], BLACK);
        Label(8, 54, sweep_edit >= SWEEP_EDIT_TIME ? "Range: 0.001 .. 600 s" :
                     sweep_edit == SWEEP_EDIT_STEP ? "Step: >0 .. 200000 Hz" : "Range: 1 .. 200000 Hz", BLACK);
        return;
    }
    char title[32];
    unsigned field = (unsigned)editing - 1U;
    LCD_Fill(8, 4, lcddev.width-9U, 26, WHITE);
    if (editing == GENERATOR_FREQUENCY)
        Button(8, 4, lcddev.width-17U, 22, frequency_khz ? "Freq kHz (tap: Hz)" : "Freq Hz (tap: kHz)", false);
    else {
        snprintf(title, sizeof title, "ENTER %s (%s)", names[field], units[field]);
        Label(8, 6, title, BLACK);
    }
    LCD_Fill(8, 54, lcddev.width-9U, 72, WHITE);
    Label(8, 54, editing == GENERATOR_FREQUENCY ? (frequency_khz ? "Range: 0.001 .. 200 kHz" : "Range: 1 .. 200000 Hz") :
                 editing == GENERATOR_DUTY ? "Range: 5 .. 95 %" :
                 editing == GENERATOR_PHASE ? "Range: 0 .. 360 deg" : "Range: 0.2 .. 3.0 V", BLACK);
} /* DrawKeyboardHeader：刷新参数名、单位和输入范围。 */

static void DrawKeyboard(void)
{
    static const char *keys[] = {
        "7","8","9","4","5","6","1","2","3",".","0","DEL","CLR","OK","BACK"
    };
    LCD_Clear(WHITE);
    DrawKeyboardHeader();
    uint16_t w = (lcddev.width-32U)/3U;
    uint16_t step = (lcddev.height-84U)/5U;
    for (unsigned i = 0; i < 15; ++i)
        Button(8U+(i%3U)*(w+8U), 78U+(i/3U)*step, w, step-6U, keys[i], false);
    DrawInput();
} /* DrawKeyboard：复用一套数字键盘编辑频率、电压、占空比及相位。 */

static void ShowError(GeneratorResult result, uint16_t y)
{
    if (editing == GENERATOR_WAVE) home_error = true;
    LCD_Fill(8, y, lcddev.width-9U, y+18U, WHITE);
    Label(8, y, result==GENERATOR_TIMING_LIMIT ? "Timing limit" :
          result==GENERATOR_SWEEP_BUSY ? "Sweep running" :
          result==GENERATOR_OUTPUT_BUSY ? "Try again" : "Invalid value", RED);
} /* ShowError：参数超出范围时提示错误并保持原输出。 */

static void HandleKey(unsigned key)
{
    static const char characters[] = "789456123.0";
    size_t length = strlen(input);
    if (key < 11U) {
        char c = characters[key];
        if (c == '.' && strchr(input, '.') != NULL) return;
        if (length+1U < sizeof input) {
            input[length] = c;
            input[length+1U] = '\0';
        }
    } else if (key == 11U) {
        if (length) input[length-1U] = '\0';
    } else if (key == 12U) {
        input[0] = '\0';
    } else if (key == 13U) {
        char *end;
        double entered = strtod(input, &end);
        if (sweep_edit != SWEEP_EDIT_NONE) {
            if (end != input && *end == '\0' && SetSweepField(entered)) {
                sweep_edit = SWEEP_EDIT_NONE;
                DrawSweep();
                return;
            }
            LCD_Fill(8, 54, lcddev.width-9U, 72, WHITE);
            Label(8, 54, "Invalid value", RED);
            DrawInput();
            return;
        }
        float value = (float)(editing == GENERATOR_FREQUENCY && frequency_khz ? entered*1000.0 : entered);
        GeneratorResult result = end == input || *end != '\0' ?
                                 GENERATOR_INVALID : Generator_Set(active_channel, editing, value);
        if (result == GENERATOR_OK) {
            DrawHome(true);
            return;
        }
        ShowError(result,54);
    } else {
        if (sweep_edit != SWEEP_EDIT_NONE) {
            sweep_edit = SWEEP_EDIT_NONE;
            DrawSweep();
        } else DrawHome(true);
        return;
    }
    DrawInput();
} /* HandleKey：编辑、校验并提交一个参数，失败时不更改当前输出。 */

static void OpenKeyboard(GeneratorField field)
{
    editing=field;
    frequency_khz=false;
    input[0]='\0';
    DrawKeyboard();
} /* OpenKeyboard：打开指定参数的数字键盘，频率默认使用Hz。 */

static void TestNumber(uint16_t x, uint16_t y, float value)
{
    char text[16];
    unsigned scaled = (unsigned)(value*1000.0f+0.5f);
    snprintf(text, sizeof text, "%u.%03u", scaled/1000U, scaled%1000U);
    Label(x, y, text, BLACK);
} /* TestNumber：用整数格式显示三位小数，避免启用浮点 printf。 */

static void DrawTest(bool full)
{
    const SelfTestResult *result = SelfTest_GetResult();
    if (full) {
        LCD_Clear(WHITE);
        Label(8, 8, "CH1 ADC SELF TEST", BLUE);
        Label(8, 50, "Item  Set      Read    Err %", BLACK);
        Button(12, 248, 94, 30, "BACK", false);
        Button(124, 248, 100, 30, "RETEST", false);
    }
    static const char *items[] = {"Hz", "Vpp V", "Off V"};
    static const char *states[] = {
        "", "Sampling...", "PASS", "FAIL: out of tolerance",
        "FAIL: clipping detected", "FAIL: no periodic signal",
        "FAIL: unstable signal", "FAIL: output not started",
        "FAIL: ADC overrun", "FAIL: DMA transfer",
        "FAIL: capture timeout", "FAIL: capture IRQ late", "FAIL: capture start",
        "FAIL: output changed", "FAIL: output unstable", "FAIL: sweep is active"
    };
    LCD_Fill(8, 75, lcddev.width-9U, 213, WHITE);
    for (unsigned i = 0; i < 3; ++i) {
        uint16_t y = 80U+i*32U;
        const SelfTestRow *row = &result->rows[i];
        Label(8, y, items[i], row->failed ? RED : BLACK);
        /* 高频用整数 Hz 显示，误差仍按完整精度计算。 */
        if (i == 0 && (row->set >= 10000.0f || row->measured >= 10000.0f)) {
            char hz[16];
            snprintf(hz, sizeof hz, "%lu", (unsigned long)(row->set+0.5f));
            Label(56, y, hz, BLACK);
            if (row->valid) {
                snprintf(hz, sizeof hz, "%lu", (unsigned long)(row->measured+0.5f));
                Label(128, y, hz, BLACK);
            } else Label(128, y, "--", BLACK);
        } else {
            TestNumber(56, y, row->set);
            if (row->valid) TestNumber(128, y, row->measured);
            else Label(128, y, "--", BLACK);
        }
        if (row->valid) {
            char error[12];
            if (row->error >= 100.0f)
                snprintf(error, sizeof error, ">99");
            else
                snprintf(error, sizeof error, "%u", (unsigned)(row->error+0.5f));
            /* 保留小数误差，确保末列在 240 像素内。 */
            if (row->error < 9.95f) {
                unsigned tenths = (unsigned)(row->error*10.0f+0.5f);
                snprintf(error, sizeof error, "%u.%u", tenths/10U, tenths%10U);
            }
            Label(200, y, error, row->failed ? RED : BLACK);
            if (row->failed) Label(232, y, "!", RED);
        } else Label(200, y, "--", BLACK);
    }
    Label(8, 190, states[result->state],
          result->state == TEST_PASS || result->state == TEST_BUSY ? BLUE : RED);
    displayed_test_state = result->state;
} /* DrawTest：显示设定值、回测值与百分比误差，状态改变才刷新。 */

static bool SweepBusy(SweepState state)
{
    return state == SWEEP_PENDING || state == SWEEP_RUNNING;
} /* SweepBusy：判断扫频是否仍持有频率控制权。 */

static void DrawSweepStatus(bool full)
{
    SweepStatus status;
    Generator_GetSweepStatus(&status);
    /* 遇到DMA下标切换的瞬间，沿用上一帧，避免进度条回退。 */
    if (status.state == SWEEP_PENDING && displayed_sweep.state == SWEEP_RUNNING) return;
    if (!full && status.state == displayed_sweep.state &&
        status.progress == displayed_sweep.progress && status.hz == displayed_sweep.hz) return;
    static const char *states[] = {"Ready", "Starting", "Running", "Done", "Stopped"};
    char label[40];
    if (status.state == SWEEP_IDLE) {
        snprintf(label, sizeof label, "Current --");
    } else {
        unsigned long value = (unsigned long)(status.hz*1000.0f+0.5f);
        snprintf(label, sizeof label, "Current %lu.%03lu Hz", value/1000U, value%1000U);
    }
    LCD_Fill(8, 177, lcddev.width-9U, 221, WHITE);
    Label(8, 178, label, BLACK);
    snprintf(label, sizeof label, "%s  %u%%", states[status.state], status.progress/10U);
    Label(8, 200, label, BLUE);
    uint16_t width = lcddev.width-26U;
    uint16_t filled = (uint32_t)width*status.progress/1000U;
    LCD_Fill(13, 227, 12U+width, 237, WHITE);
    if (filled) LCD_Fill(13, 227, 12U+filled, 237, BLUE);
    if (full || SweepBusy(status.state) != SweepBusy(displayed_sweep.state))
        Button(126, 252, 100, 28, SweepBusy(status.state) ? "STOP" : "START", false);
    displayed_sweep = status;
} /* DrawSweepStatus：按已输出时间刷新频率、状态和进度条。 */

static void DrawSweep(void)
{
    static const char *modes[] = {"LINEAR", "LOG", "STEP"};
    LCD_Clear(WHITE);
    Label(8, 6, "SWEEP CH1 + CH2", BLUE);
    for (unsigned i = 0; i < 3; ++i)
        Button(8U+78U*i, 28, 68, 26, modes[i], i == (unsigned)sweep_config.mode);
    DrawValue(12, 58, lcddev.width-24U, "Start", sweep_config.start_hz, " Hz", true);
    DrawValue(12, 86, lcddev.width-24U, "End", sweep_config.end_hz, " Hz", true);
    if (sweep_config.mode == SWEEP_STEP) {
        DrawValue(12, 114, lcddev.width-24U, "Step", sweep_config.step_hz, " Hz", true);
        DrawValue(12, 142, lcddev.width-24U, "Dwell", sweep_config.dwell_ms/1000.0f, " s", true);
    } else {
        DrawValue(12, 114, lcddev.width-24U, "Time", sweep_config.duration_ms/1000.0f, " s", true);
    }
    POINT_COLOR = BLUE;
    LCD_DrawRectangle(12, 226, lcddev.width-13U, 238);
    Button(12, 252, 94, 28, "BACK", false);
    DrawSweepStatus(true);
} /* DrawSweep：线性/对数显示总时间，阶梯显示步进和每档停留时间。 */

static bool SetSweepField(double value)
{
    if (!isfinite(value)) return false;
    if (sweep_edit == SWEEP_EDIT_TIME || sweep_edit == SWEEP_EDIT_DWELL) {
        if (value < 0.001 || value > SWEEP_MAX_TIME_MS/1000.0) return false;
        uint32_t ms = (uint32_t)(value*1000.0+0.5);
        if (sweep_edit == SWEEP_EDIT_TIME) sweep_config.duration_ms = ms;
        else sweep_config.dwell_ms = ms;
        return true;
    }
    if (value > SWEEP_MAX_HZ || value <= 0 ||
        (sweep_edit != SWEEP_EDIT_STEP && value < SWEEP_MIN_HZ)) return false;
    float hz = (float)value;
    if (hz <= 0) return false;
    if (sweep_edit == SWEEP_EDIT_START) sweep_config.start_hz = hz;
    else if (sweep_edit == SWEEP_EDIT_END) sweep_config.end_hz = hz;
    else sweep_config.step_hz = hz;
    return true;
} /* SetSweepField：校验单字段，完整时长和边沿约束在启动时核对。 */

static void HandleSweepClick(void)
{
    SweepStatus status;
    Generator_GetSweepStatus(&status);
    if (Inside(12, 252, 94, 28)) {
        sweep_page = false;
        DrawHome(true);
        return;
    }
    if (Inside(126, 252, 100, 28)) {
        LCD_Fill(8, 296, lcddev.width-9U, 314, WHITE);
        if (SweepBusy(status.state)) {
            Generator_SweepStop();
        } else {
            GeneratorResult result = Generator_SweepStart(&sweep_config);
            if (result != GENERATOR_OK) {
                Label(8, 296, result == GENERATOR_TIMING_LIMIT ? "Timing limit" :
                    result == GENERATOR_SWEEP_BUSY ? "Sweep running" : "Check range / duration", RED);
                return;
            }
            displayed_sweep = (SweepStatus){0};
        }
        DrawSweepStatus(false);
        return;
    }
    if (SweepBusy(status.state)) return;
    for (unsigned i = 0; i < 3; ++i) {
        if (Inside(8U+78U*i, 28, 68, 26)) {
            sweep_config.mode = (SweepMode)i;
            DrawSweep();
            return;
        }
    }
    uint16_t width = lcddev.width-24U;
    bool staircase = sweep_config.mode == SWEEP_STEP;
    if (Inside(12, 58, width, PARAM_HEIGHT)) sweep_edit = SWEEP_EDIT_START;
    else if (Inside(12, 86, width, PARAM_HEIGHT)) sweep_edit = SWEEP_EDIT_END;
    else if (Inside(12, 114, width, PARAM_HEIGHT)) sweep_edit = staircase ? SWEEP_EDIT_STEP : SWEEP_EDIT_TIME;
    else if (staircase && Inside(12, 142, width, PARAM_HEIGHT)) sweep_edit = SWEEP_EDIT_DWELL;
    if (sweep_edit != SWEEP_EDIT_NONE) {
        input[0] = '\0';
        DrawKeyboard();
    }
} /* HandleSweepClick：处理模式切换、参数输入和启动停止。 */

static void HandleClick(void)
{
    if (test_page) {
        if (Inside(12, 248, 94, 30)) {
            SelfTest_Cancel();
            test_page = false;
            DrawHome(true);
        } else if (Inside(124, 248, 100, 30)) {
            SelfTest_Start(HAL_GetTick());
            DrawTest(false);
        }
        return;
    }
    if (sweep_page && sweep_edit == SWEEP_EDIT_NONE) {
        HandleSweepClick();
        return;
    }
    if (editing == GENERATOR_WAVE && !sweep_page && Inside(178U, LIMIT_TOP, 50, 22)) {
        sweep_page = true;
        DrawSweep();
        return;
    }
    if (editing == GENERATOR_WAVE && !sweep_page && Inside(64U, LIMIT_TOP, 54, 22)) {
        SweepStatus status;
        Generator_GetSweepStatus(&status);
        if (SweepBusy(status.state)) {
            ShowError(GENERATOR_SWEEP_BUSY, 300);
            return;
        }
        test_page = true;
        SelfTest_Start(HAL_GetTick());
        DrawTest(true);
        return;
    }
    if (editing != GENERATOR_WAVE || sweep_edit != SWEEP_EDIT_NONE) {
        if (sweep_edit == SWEEP_EDIT_NONE && editing == GENERATOR_FREQUENCY &&
            Inside(8, 4, lcddev.width-17U, 22)) {
            frequency_khz=!frequency_khz;
            DrawKeyboardHeader();
            return;
        }
        uint16_t w = (lcddev.width-32U)/3U;
        uint16_t step = (lcddev.height-84U)/5U;
        for (unsigned i = 0; i < 15; ++i)
            if (Inside(8U+(i%3U)*(w+8U), 78U+(i/3U)*step, w, step-6U)) {
                HandleKey(i);
                return;
            }
        return;
    }
    uint16_t w = (lcddev.width-36U)/2U;
    for (unsigned ch=0;ch<2;++ch)
        if (Inside(12U+ch*(w+12U),PREVIEW_TOP,w,PREVIEW_HEIGHT)) {
            if (ch!=active_channel) {active_channel=ch;DrawHome(false);}
            return;
        }
    for (unsigned i = 0; i < WAVE_COUNT; ++i)
        if (Inside(12U+(i%2U)*(w+12U), WAVE_TOP+(i/2U)*WAVE_STEP, w, WAVE_HEIGHT)) {
            GeneratorStatus s;
            Generator_GetStatus(&s);
            if (i == (unsigned)s.params.channel[active_channel].type) return;
            GeneratorResult result = Generator_Set(active_channel, GENERATOR_WAVE, (float)i);
            if (result == GENERATOR_OK) DrawHome(false);
            else ShowError(result,300);
            return;
        }
    if (Inside(12, PARAM_TOP, lcddev.width-24U, PARAM_HEIGHT)) {
        OpenKeyboard(GENERATOR_FREQUENCY);
        return;
    }
    if (Inside(12, PARAM_TOP+PARAM_STEP, lcddev.width-24U, PARAM_HEIGHT)) {
        OpenKeyboard(GENERATOR_PHASE);
        return;
    }
    for (unsigned ch=0; ch<2; ++ch)
        for (unsigned row=0; row<3; ++row)
            if (Inside(12U+ch*(w+12U), CHANNEL_PARAM_TOP+row*PARAM_STEP, w, PARAM_HEIGHT)) {
                GeneratorField field=(GeneratorField)(GENERATOR_VPP+row);
                if (field==GENERATOR_DUTY && shown.params.channel[ch].type!=WAVE_SQUARE) return;
                active_channel=ch;
                OpenKeyboard(field);
                return;
            }
} /* HandleClick：将触摸事件映射到波形选择或参数键盘。 */

void UI_Init(void)
{
    if (Touch_IsCalibrated()) DrawHome(true);
    else UICalibration_Begin(HAL_GetTick());
} /* UI_Init：直接进入主页或首次四点触摸校准，不播放开场动画。 */

void UI_Process(uint32_t now_ms)
{
    if (UICalibration_IsActive()) {
        if (UICalibration_Process(now_ms)) DrawHome(true);
        return;
    }
    if (test_page) {
        SelfTest_Process(now_ms);
        if (SelfTest_GetResult()->state != displayed_test_state) DrawTest(false);
    }
    if ((uint32_t)(now_ms-sweep_ui_ms) >= 100U) {
        sweep_ui_ms = now_ms;
        if (sweep_page && sweep_edit == SWEEP_EDIT_NONE) DrawSweepStatus(false);
        else if (!sweep_page && !test_page && editing == GENERATOR_WAVE) {
            SweepStatus status;
            Generator_GetSweepStatus(&status);
            if (status.state >= SWEEP_RUNNING && status.hz != shown.params.hz) {
                DrawValue(12, PARAM_TOP, lcddev.width-24U, "Freq", status.hz, " Hz", true);
                shown.params.hz = status.hz;
            }
            DrawOutputStatus(shown.running, false);
        }
    }
    if ((uint32_t)(now_ms-scan_ms) < SCREEN_TOUCH_PERIOD_MS) return;
    scan_ms = now_ms;
    bool down = Touch_IsPressed();
    if (down && !previous_down) have_position = false;
    TouchPoint next;
    if (down && Touch_Read(&next)) {
        position = next;
        have_position = true;
    }
    if (!down && previous_down && have_position) {
        have_position = false;
        HandleClick();
    }
    previous_down = down;
} /* UI_Process：处理触摸与键盘，DAC由TIM6和DMA持续输出。 */
