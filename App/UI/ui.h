/* 作用：双路选择、波形、频率、电压、占空比及相位输入、扫频及首次触摸校准的界面入口。 */
#ifndef FOURTH_TASK_UI_H
#define FOURTH_TASK_UI_H

#include <stdint.h>

void UI_Init(void);                   /* 直接进入主页或首次触摸校准。 */
void UI_Process(uint32_t now_ms);     /* 处理触摸、键盘及扫频进度刷新。 */

#endif
