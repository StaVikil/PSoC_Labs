#include "project.h"

#define TIMER_PERIOD_TICKS   (1000u)   /*  Clock_1 = 1 МГц (тік = 1 мкс) → 1000 тіків = 1 мс */

volatile uint32_t isr_count = 0u;

CY_ISR(Timer_ISR_Handler)
{
    Pin_ISR_Write((uint8)(1u - Pin_ISR_Read()));   /* інверсія поточного стану піна — toggle */

    isr_count++;

    Timer_1_ClearInterrupt(Timer_1_INTR_MASK_TC);   /* обов'язково — інакше ISR більше не спрацює */
}

int main(void)
{
    CyGlobalIntEnable;
    Clock_1_Start();
    Timer_1_Start();                                /* ініціалізує апаратуру (Init виконується один раз) */
    Timer_1_WritePeriod(TIMER_PERIOD_TICKS);        /* явно, а не покладатись на значення з Customizer */
    Timer_1_SetInterruptMode(Timer_1_INTR_MASK_TC); /* явно вмикаємо переривання по TC */
    isr_Timer_StartEx(Timer_ISR_Handler);           /* реєструємо обробник і вмикаємо NVIC — останнім */

    for (;;)
    {
        Pin_Main_Write(1u);
        CyDelay(3u);          /* затримка 3 мс в основному циклі */
        Pin_Main_Write(0u);
        CyDelay(3u);
    }
}
