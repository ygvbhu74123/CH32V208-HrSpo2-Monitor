/********************************** (C) COPYRIGHT *******************************
 * File Name          : main.c
 * Description        : CH32V208 心率血氧终端固件入口（配套 Qt 上位机 HrSpo2Host）
 *******************************************************************************/
#include "ch32v20x.h"
#include "debug.h"
#include "app_tasks.h"

/*********************************************************************
 * @fn      main
 *
 * @brief   Main program. 初始化时钟后进入裸机协作式五任务调度，永不返回。
 *
 * @return  none
 */
int main(void)
{
    SystemCoreClockUpdate();
    Delay_Init();
    app_tasks_start();
    return 0;
}
