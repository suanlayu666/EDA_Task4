/* Software serial protocol and trimmed-mean filter adapted from Second_Task.
 * Drawing and interactive calibration belong to App/UI, not this driver.
 */
#include "touch.h"
#include "screen_config.h"
#include "screen_pins.h"
#include "screen_delay.h"
#include "24cxx.h"
#include <math.h>
#include <stddef.h>
#include <string.h>

#define PEN PBin(1)
#define DOUT PBin(2)
#define TDIN PFout(11)
#define TCLK PBout(0)
#define TCS PCout(13)
#define CAL_ADDRESS 200U
#define CAL_LENGTH 14U
#define FACTOR_SCALE 100000000.0f

_Static_assert(SCREEN_TOUCH_FILTER_SAMPLES >= 3U,
               "Touch filter requires at least three samples");

static TouchCalibration calibration;
static bool calibrated;
static uint16_t screen_width;
static uint16_t screen_height;
static uint8_t marker;
static uint8_t save_data[CAL_LENGTH];
static TouchSaveState save_state;
static int save_index;
static uint32_t save_last_ms;
static bool save_waiting;

static void WriteCommand(uint8_t command)
{
    for (unsigned i = 0; i < 8U; ++i) {
        TDIN = (command & 0x80U) != 0U;
        command <<= 1;
        TCLK = 0;
        Screen_DelayUs(1);
        TCLK = 1;
    }
}

static uint16_t ReadADC(uint8_t command)
{
    uint16_t value = 0;
    TCLK = 0;
    TDIN = 0;
    TCS = 0;
    WriteCommand(command);
    Screen_DelayUs(6);
    TCLK = 0;
    Screen_DelayUs(1);
    TCLK = 1;
    Screen_DelayUs(1);
    TCLK = 0;
    for (unsigned i = 0; i < 16U; ++i) {
        value <<= 1;
        TCLK = 0;
        Screen_DelayUs(1);
        TCLK = 1;
        if (DOUT != 0U) {
            value |= 1U;
        }
    }
    TCS = 1;
    return value >> 4;
}

static uint16_t ReadFiltered(uint8_t command)
{
    uint16_t values[SCREEN_TOUCH_FILTER_SAMPLES];
    uint32_t sum = 0;
    for (unsigned i = 0; i < SCREEN_TOUCH_FILTER_SAMPLES; ++i) {
        values[i] = ReadADC(command);
    }
    for (unsigned i = 1; i < SCREEN_TOUCH_FILTER_SAMPLES; ++i) {
        uint16_t value = values[i];
        unsigned j = i;
        while (j > 0U && values[j - 1U] > value) {
            values[j] = values[j - 1U];
            --j;
        }
        values[j] = value;
    }
    for (unsigned i = 1; i + 1U < SCREEN_TOUCH_FILTER_SAMPLES; ++i) {
        sum += values[i];
    }
    return (uint16_t)(sum / (SCREEN_TOUCH_FILTER_SAMPLES - 2U));
}

static int32_t DecodeSigned32(const uint8_t *p)
{
    uint32_t bits = (uint32_t)p[0] | (uint32_t)p[1] << 8 |
                    (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
    int32_t result;
    memcpy(&result, &bits, sizeof result);
    return result;
}

static int16_t DecodeSigned16(const uint8_t *p)
{
    uint16_t bits = (uint16_t)((uint16_t)p[0] | (uint16_t)p[1] << 8);
    int16_t result;
    memcpy(&result, &bits, sizeof result);
    return result;
}

static void Encode32(uint8_t *p, int32_t value)
{
    uint32_t bits = (uint32_t)value;
    for (unsigned i = 0; i < 4U; ++i) {
        p[i] = (uint8_t)(bits >> (8U * i));
    }
}

void Touch_Init(uint16_t width, uint16_t height, uint8_t direction)
{
    GPIO_InitTypeDef pins = {0};
    screen_width = width;
    screen_height = height;
    marker = (uint8_t)(0xB0U | (direction & 1U));
    calibrated = false;
    save_state = TOUCH_SAVE_IDLE;
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();
    HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_SET);
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_0, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GPIOF, GPIO_PIN_11, GPIO_PIN_RESET);
    pins.Mode = GPIO_MODE_OUTPUT_PP;
    pins.Pull = GPIO_NOPULL;
    pins.Speed = GPIO_SPEED_FREQ_LOW;
    pins.Pin = GPIO_PIN_0;
    HAL_GPIO_Init(GPIOB, &pins);
    pins.Pin = GPIO_PIN_13;
    HAL_GPIO_Init(GPIOC, &pins);
    pins.Pin = GPIO_PIN_11;
    HAL_GPIO_Init(GPIOF, &pins);
    pins.Mode = GPIO_MODE_INPUT;
    pins.Pull = GPIO_PULLUP;
    pins.Pin = GPIO_PIN_1 | GPIO_PIN_2;
    HAL_GPIO_Init(GPIOB, &pins);
    (void)ReadADC(0xD0);
    AT24CXX_Init();

    uint8_t bytes[CAL_LENGTH];
    if (AT24CXX_Read(CAL_ADDRESS, bytes, sizeof bytes) && bytes[13] == marker) {
        TouchCalibration loaded = {
            .x_factor = (float)DecodeSigned32(bytes) / FACTOR_SCALE,
            .y_factor = (float)DecodeSigned32(bytes + 4) / FACTOR_SCALE,
            .x_offset = DecodeSigned16(bytes + 8),
            .y_offset = DecodeSigned16(bytes + 10),
            .swap_axes = bytes[12]
        };
        (void)Touch_SetCalibration(&loaded);
    }
}

bool Touch_IsPressed(void)
{
    return PEN == 0U;
}

bool Touch_ReadRaw(TouchRawPoint *point)
{
    if (point == NULL || !Touch_IsPressed()) {
        return false;
    }
    uint16_t x1 = ReadFiltered(0xD0), y1 = ReadFiltered(0x90);
    uint16_t x2 = ReadFiltered(0xD0), y2 = ReadFiltered(0x90);
    int dx = (int)x1 - x2, dy = (int)y1 - y2;
    if (!Touch_IsPressed() || dx <= -50 || dx >= 50 || dy <= -50 || dy >= 50) {
        return false;
    }
    point->x = (uint16_t)((x1 + x2) / 2U);
    point->y = (uint16_t)((y1 + y2) / 2U);
    return true;
}

bool Touch_Read(TouchPoint *point)
{
    TouchRawPoint raw;
    if (point == NULL || !calibrated || !Touch_ReadRaw(&raw)) {
        return false;
    }
    float rx = calibration.swap_axes ? raw.y : raw.x;
    float ry = calibration.swap_axes ? raw.x : raw.y;
    int x = (int)(calibration.x_factor * rx + calibration.x_offset);
    int y = (int)(calibration.y_factor * ry + calibration.y_offset);
    point->x = (uint16_t)(x < 0 ? 0 : x >= screen_width ? screen_width - 1 : x);
    point->y = (uint16_t)(y < 0 ? 0 : y >= screen_height ? screen_height - 1 : y);
    return true;
}

bool Touch_IsCalibrated(void)
{
    return calibrated;
}

bool Touch_SetCalibration(const TouchCalibration *value)
{
    if (value == NULL || !isfinite(value->x_factor) || !isfinite(value->y_factor) ||
        fabsf(value->x_factor) < 0.000001f || fabsf(value->x_factor) > 2.0f ||
        fabsf(value->y_factor) < 0.000001f || fabsf(value->y_factor) > 2.0f ||
        value->swap_axes > 1U || screen_width == 0U || screen_height == 0U) {
        return false;
    }
    calibration = *value;
    calibrated = true;
    return true;
}

void Touch_SaveBegin(void)
{
    if (!calibrated || save_state == TOUCH_SAVE_BUSY) {
        return;
    }
    Encode32(save_data, (int32_t)(calibration.x_factor * FACTOR_SCALE));
    Encode32(save_data + 4, (int32_t)(calibration.y_factor * FACTOR_SCALE));
    save_data[8] = (uint8_t)calibration.x_offset;
    save_data[9] = (uint8_t)((uint16_t)calibration.x_offset >> 8);
    save_data[10] = (uint8_t)calibration.y_offset;
    save_data[11] = (uint8_t)((uint16_t)calibration.y_offset >> 8);
    save_data[12] = calibration.swap_axes;
    save_data[13] = marker;
    save_index = -1;  /* Invalidate marker first, commit it last. */
    save_waiting = false;
    save_state = TOUCH_SAVE_BUSY;
}

TouchSaveState Touch_SaveProcess(uint32_t now_ms)
{
    if (save_state != TOUCH_SAVE_BUSY ||
        (save_waiting && (uint32_t)(now_ms - save_last_ms) < 10U)) {
        return save_state;
    }
    if (save_index == (int)CAL_LENGTH) {
        uint8_t verify[CAL_LENGTH];
        save_state = AT24CXX_Read(CAL_ADDRESS, verify, sizeof verify) &&
                     memcmp(verify, save_data, sizeof verify) == 0 ?
                     TOUCH_SAVE_DONE : TOUCH_SAVE_ERROR;
        return save_state;
    }
    uint16_t address = save_index < 0 ? CAL_ADDRESS + 13U :
                       (uint16_t)(CAL_ADDRESS + save_index);
    uint8_t value = save_index < 0 ? 0U : save_data[save_index];
    if (!AT24CXX_WriteOneByte(address, value)) {
        save_state = TOUCH_SAVE_ERROR;
        return save_state;
    }
    ++save_index;
    save_last_ms = now_ms;
    save_waiting = true;
    return save_state;
}
