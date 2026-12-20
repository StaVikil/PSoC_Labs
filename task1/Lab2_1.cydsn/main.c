#include "project.h"
int main(void){

CyGlobalIntEnable;
    UART_1_Start();
    UART_1_UartPutString("\r\n=== Lab2_1 UART ===\r\n");
    for(;;){
    if(UART_1_SpiUartGetRxBufferSize() >0u)
    { UART_1_UartPutChar(UART_1_SpiUartReadRxData());}
    }
}