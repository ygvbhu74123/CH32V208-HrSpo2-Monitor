/********************************** (C) COPYRIGHT *******************************
 * File Name          : ch32v20x_it.c
 * Description        : Main Interrupt Service Routines.
 *******************************************************************************/
#include "ch32v20x_it.h"
#include "bsp_conf.h"

void NMI_Handler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
void HardFault_Handler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
void TIM2_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
void USART1_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));

void NMI_Handler(void)
{
  while (1)
  {
  }
}

void HardFault_Handler(void)
{
  while (1)
  {
  }
}

/*********************************************************************
 * @fn      TIM2_IRQHandler
 *
 * @brief   TIM2 1ms 系统时基，给 bsp_millis() 提供时间戳
 */
void TIM2_IRQHandler(void)
{
    if (TIM_GetITStatus(TIM2, TIM_IT_Update) != RESET) {
        TIM_ClearITPendingBit(TIM2, TIM_IT_Update);
        bsp_tick_inc();
    }
}

/*********************************************************************
 * @fn      USART1_IRQHandler
 *
 * @brief   USART1 接收中断：把字节推入环形缓冲，主循环按 AA55 帧解析
 *          严禁在中断中 printf 到 USART1
 */
void USART1_IRQHandler(void)
{
    if (USART_GetITStatus(USART1, USART_IT_RXNE) != RESET) {
        uint8_t d = (uint8_t)USART_ReceiveData(USART1);
        USART_ClearITPendingBit(USART1, USART_IT_RXNE);
        bsp_uart_on_rx_byte(d);
    }
}
