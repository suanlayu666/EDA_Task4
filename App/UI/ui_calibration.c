#include "ui_calibration.h"
#include "lcd.h"
#include "screen_config.h"
#include "touch.h"
#include <math.h>
#include <stddef.h>

typedef enum { CAL_IDLE, CAL_COLLECT, CAL_SAVE, CAL_NOTICE } CalState;
static CalState state;
static TouchRawPoint samples[4];
static TouchRawPoint latest;
static unsigned point_index;
static bool have_sample;
static bool previous_down;
static bool saved;
static uint32_t last_scan_ms;
static uint32_t last_activity_ms;
static uint32_t notice_ms;

static void Cross(unsigned index, uint16_t color)
{
    uint16_t x = (index & 1U) ? lcddev.width - 20U : 20U;
    uint16_t y = (index & 2U) ? lcddev.height - 20U : 20U;
    POINT_COLOR = color;
    LCD_DrawLine(x - 8U, y, x + 8U, y);
    LCD_DrawLine(x, y - 8U, x, y + 8U);
}

static void Text(uint16_t y, const char *message, uint16_t color)
{
    POINT_COLOR = color;
    BACK_COLOR = WHITE;
    LCD_ShowString(8, y, lcddev.width - 16U, 20, 16, (u8 *)message);
}

/* Fit both possible axis orders and validate all four measured targets. */
static bool FitCalibration(TouchCalibration *out)
{
    for (unsigned swap = 0; swap < 2U; ++swap) {
        float x[4], y[4];
        for (unsigned i = 0; i < 4U; ++i) {
            x[i] = swap ? samples[i].y : samples[i].x;
            y[i] = swap ? samples[i].x : samples[i].y;
        }
        float left = (x[0] + x[2]) * 0.5f;
        float right = (x[1] + x[3]) * 0.5f;
        float top = (y[0] + y[1]) * 0.5f;
        float bottom = (y[2] + y[3]) * 0.5f;
        if (fabsf(right - left) < 100.0f || fabsf(bottom - top) < 100.0f) {
            continue;
        }
        float xf = (lcddev.width - 40.0f) / (right - left);
        float yf = (lcddev.height - 40.0f) / (bottom - top);
        float xo = 20.0f - xf * left;
        float yo = 20.0f - yf * top;
        if (!isfinite(xf) || !isfinite(yf) || fabsf(xf) > 2.0f ||
            fabsf(yf) > 2.0f || fabsf(xo) > 32767.0f || fabsf(yo) > 32767.0f) {
            continue;
        }
        bool valid = true;
        for (unsigned i = 0; i < 4U; ++i) {
            float target_x = (i & 1U) ? lcddev.width - 20.0f : 20.0f;
            float target_y = (i & 2U) ? lcddev.height - 20.0f : 20.0f;
            if (fabsf(xf * x[i] + xo - target_x) > 12.0f ||
                fabsf(yf * y[i] + yo - target_y) > 12.0f) {
                valid = false;
                break;
            }
        }
        if (valid) {
            out->x_factor = xf;
            out->y_factor = yf;
            out->x_offset = (int16_t)lroundf(xo);
            out->y_offset = (int16_t)lroundf(yo);
            out->swap_axes = (uint8_t)swap;
            return true;
        }
    }
    return false;
}

static void Restart(uint32_t now_ms, bool retry)
{
    point_index = 0;
    have_sample = false;
    previous_down = Touch_IsPressed();
    last_scan_ms = now_ms;
    last_activity_ms = now_ms;
    state = CAL_COLLECT;
    LCD_Clear(WHITE);
    Text(52, "TOUCH CALIBRATION", BLACK);
    Text(76, "Tap each cross, then lift.", BLACK);
    if (retry) {
        Text(100, "No valid points. Try again.", RED);
    }
    Cross(0, RED);
}

void UICalibration_Begin(uint32_t now_ms)
{
    saved = false;
    Restart(now_ms, false);
}

bool UICalibration_IsActive(void)
{
    return state != CAL_IDLE;
}

bool UICalibration_WasSaved(void)
{
    return saved;
}

bool UICalibration_Process(uint32_t now_ms)
{
    if (state == CAL_IDLE) {
        return false;
    }
    if (state == CAL_NOTICE) {
        if ((uint32_t)(now_ms - notice_ms) >= 1000U) {
            state = CAL_IDLE;
            return true;
        }
        return false;
    }
    if (state == CAL_SAVE) {
        TouchSaveState result = Touch_SaveProcess(now_ms);
        if (result == TOUCH_SAVE_DONE || result == TOUCH_SAVE_ERROR) {
            saved = result == TOUCH_SAVE_DONE;
            LCD_Fill(0, 96, lcddev.width - 1U, 140, WHITE);
            Text(100, saved ? "Calibration saved." : "EEPROM error: RAM only.",
                 saved ? BLUE : RED);
            notice_ms = now_ms;
            state = CAL_NOTICE;
        }
        return false;
    }
    if ((uint32_t)(now_ms - last_scan_ms) < SCREEN_TOUCH_PERIOD_MS) {
        return false;
    }
    last_scan_ms = now_ms;
    bool down = Touch_IsPressed();
    if (down) {
        last_activity_ms = now_ms;
        if (Touch_ReadRaw(&latest)) {
            have_sample = true;
        }
    } else if (previous_down && have_sample) {
        samples[point_index] = latest;
        Cross(point_index, WHITE);
        have_sample = false;
        ++point_index;
        last_activity_ms = now_ms;
        if (point_index < 4U) {
            Cross(point_index, RED);
        } else {
            TouchCalibration value;
            if (!FitCalibration(&value) || !Touch_SetCalibration(&value)) {
                Restart(now_ms, true);
            } else {
                LCD_Clear(WHITE);
                Text(76, "Saving calibration...", BLACK);
                Touch_SaveBegin();
                state = CAL_SAVE;
            }
        }
    }
    previous_down = down;
    if (state == CAL_COLLECT && (uint32_t)(now_ms - last_activity_ms) >= 10000U) {
        Restart(now_ms, true);
    }
    return false;
}
