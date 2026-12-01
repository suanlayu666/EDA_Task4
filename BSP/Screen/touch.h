#ifndef FOURTH_TASK_TOUCH_H
#define FOURTH_TASK_TOUCH_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t x;
    uint16_t y;
} TouchRawPoint;

typedef struct {
    uint16_t x;
    uint16_t y;
} TouchPoint;

typedef struct {
    float x_factor;
    float y_factor;
    int16_t x_offset;
    int16_t y_offset;
    uint8_t swap_axes;
} TouchCalibration;

typedef enum {
    TOUCH_SAVE_IDLE,
    TOUCH_SAVE_BUSY,
    TOUCH_SAVE_DONE,
    TOUCH_SAVE_ERROR
} TouchSaveState;

/* Initializes software buses and loads calibration, never waits for touches. */
void Touch_Init(uint16_t width, uint16_t height, uint8_t direction);
bool Touch_IsPressed(void);
bool Touch_ReadRaw(TouchRawPoint *point);
bool Touch_Read(TouchPoint *point);
bool Touch_IsCalibrated(void);
bool Touch_SetCalibration(const TouchCalibration *calibration);
void Touch_SaveBegin(void);
TouchSaveState Touch_SaveProcess(uint32_t now_ms);

#endif
