/* 作用：初始化显示、触摸与波形输出，并调度前台界面。 */
#include "app.h"
#include "lcd.h"
#include "screen_config.h"
#include "screen_delay.h"
#include "touch.h"
#include "ui.h"
#include "generator.h"

void App_Init(void)
{
    Screen_DelayInit();
    LCD_Init();
    LCD_Display_Dir(SCREEN_DISPLAY_DIRECTION);
    Touch_Init(lcddev.width, lcddev.height, lcddev.dir);
    (void)Generator_Init(); /* 先初始化输出状态，失败时界面显示STOPPED。 */
    UI_Init();
} /* App_Init：外设初始化完成后启动界面和默认1kHz正弦。 */

void App_Process(void)
{
    /* DAC由DMA持续输出，前台不用逐点写DAC。 */
    UI_Process(HAL_GetTick());
} /* App_Process：处理触摸和界面，波形由独立硬件链路维护。 */
