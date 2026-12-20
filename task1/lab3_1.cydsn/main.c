#include "project.h"

static void PrintHex8(uint8 value)
{
    static const char digits[] = "0123456789ABCDEF";

    SW_Tx_UART_PutChar((uint8)digits[value >> 4]);
    SW_Tx_UART_PutChar((uint8)digits[value & 0x0Fu]);
}

int main(void)
{
    uint8  addr;
    uint32 status;

    CyGlobalIntEnable;
    Pin_Mark_Write(0u);
    SW_Tx_UART_Start();
    I2C_Start();

    for (;;)
    {
        SW_Tx_UART_PutString("\r\nScan 0x08..0x77\r\n");

        for (addr = 0x08u; addr <= 0x77u; addr++)
        {
            Pin_Mark_Write(1u);
            status = I2C_I2CMasterSendStart(addr, I2C_I2C_WRITE_XFER_MODE, 5u);
            (void)I2C_I2CMasterSendStop(5u);
            Pin_Mark_Write(0u);

            if (status == I2C_I2C_MSTR_NO_ERROR)
            {
                SW_Tx_UART_PutString("  found 0x");
                PrintHex8(addr);
                SW_Tx_UART_PutString("\r\n");
            }
        }

        CyDelay(2000u);
    }
}
