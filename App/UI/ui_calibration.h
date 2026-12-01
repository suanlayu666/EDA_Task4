#ifndef FOURTH_TASK_UI_CALIBRATION_H
#define FOURTH_TASK_UI_CALIBRATION_H

#include <stdbool.h>
#include <stdint.h>

void UICalibration_Begin(uint32_t now_ms);
bool UICalibration_IsActive(void);
/* Returns true once when the calibration page can be replaced. */
bool UICalibration_Process(uint32_t now_ms);
bool UICalibration_WasSaved(void);

#endif
