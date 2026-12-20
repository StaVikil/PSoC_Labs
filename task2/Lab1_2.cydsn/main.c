/* ========================================
 *
 * Copyright YOUR COMPANY, THE YEAR
 * All Rights Reserved
 * UNPUBLISHED, LICENSED SOFTWARE.
 *
 * CONFIDENTIAL AND PROPRIETARY INFORMATION
 * WHICH IS THE PROPERTY OF your company.
 *
 * ========================================
*/
#include "project.h"

#define TIMER_PERIOD_TICKS   (1000u)   /* Clock_1 = 1 МГц → 1000 тіків = 1 мс */

volatile uint32_t isr_count = 0u;
volatile uint8_t  blue_enabled = 1u;   /* 1 - синій світлодіод працює, 0 - вимкнений */

/* Обробник переривання від таймера */
CY_ISR(Timer_ISR_Handler)
{
    Pin_ISR_Write((uint8)(1u - Pin_ISR_Read()));
    isr_count++;
    Timer_1_ClearInterrupt(Timer_1_INTR_MASK_TC);
}

/* Обробник переривання від кнопки SW2 на P0.7  */
CY_ISR(Btn_ISR_Handler)
{
    blue_enabled = (uint8_t)(1u - blue_enabled); /* перемикаємо дозвіл */
    Pin_Btn_ClearInterrupt();
}

int main(void)
{
    CyGlobalIntEnable;

    Clock_1_Start();
    Timer_1_Start();
    Timer_1_WritePeriod(TIMER_PERIOD_TICKS);
    Timer_1_SetInterruptMode(Timer_1_INTR_MASK_TC);
    isr_Timer_StartEx(Timer_ISR_Handler);

    isr_Btn_StartEx(Btn_ISR_Handler);

    for (;;)
    {
        if (blue_enabled == 1u)
        {
            Pin_Main_Write(1u);
            CyDelay(3u);
            Pin_Main_Write(0u);
            CyDelay(3u);
        }
        else
        {
            Pin_Main_Write(1u); /*  вимкнути синій світлодіод */
        }
    }
}
