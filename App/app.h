/* 作用：应用初始化与前台调度入口。 */
#ifndef FOURTH_TASK_APP_H
#define FOURTH_TASK_APP_H

void App_Init(void);    /* 初始化界面并启动默认波形。 */
void App_Process(void); /* 调度前台，不进行逐点DAC输出。 */

#endif
