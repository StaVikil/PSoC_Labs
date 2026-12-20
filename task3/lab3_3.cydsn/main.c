#include "project.h"

#define I2C_TIMEOUT_MS      (5u)
#define I2C_WAIT_STEP_US    (10u)
#define I2C_WAIT_STEPS      (500u)    /* 500 * 10 us = 5 ms */
#define I2C_MAX_PAYLOAD     (16u)

#define USE_REPEATED_START  (1u)

#define LSM_ADDR            (0x6Au)
#define LCD_ADDR            (0x24u)
#define LIS_ADDR            (0x1Cu)
#define BMP_ADDR            (0x76u)

#define LSM_REG_WHO_AM_I    (0x0Fu)
#define LSM_REG_CTRL1_XL    (0x10u)
#define LSM_REG_CTRL2_G     (0x11u)
#define LSM_REG_CTRL3_C     (0x12u)
#define LSM_REG_STATUS      (0x1Eu)
#define LSM_REG_OUT_TEMP_L  (0x20u)
#define LSM_REG_OUTX_L_XL   (0x28u)
#define LSM_REG_OUTZ_L_XL   (0x2Cu)
#define LSM_STATUS_XLDA     (0x01u)

#define SAMPLE_COUNT        (64u)

typedef enum
{
    I2C_RES_OK = 0,
    I2C_RES_NACK,
    I2C_RES_BUS,
    I2C_RES_TIMEOUT
} I2cResult;

static uint8 txBuf[I2C_MAX_PAYLOAD + 1u];

static void Print(const char *text)
{
    SW_Tx_UART_PutString(text);
}

static void PrintHex8(uint8 value)
{
    static const char digits[] = "0123456789ABCDEF";

    SW_Tx_UART_PutChar((uint8)digits[value >> 4]);
    SW_Tx_UART_PutChar((uint8)digits[value & 0x0Fu]);
}

static void PrintI32(int32 value)
{
    char   buf[12];
    uint8  pos = (uint8)sizeof(buf);
    uint32 u;

    if (value < 0)
    {
        SW_Tx_UART_PutChar((uint8)'-');
        u = (uint32)(-(value + 1)) + 1u;
    }
    else
    {
        u = (uint32)value;
    }

    buf[--pos] = '\0';
    do
    {
        buf[--pos] = (char)('0' + (u % 10u));
        u /= 10u;
    } while (u != 0u);

    Print(&buf[pos]);
}

static const char *ResultName(I2cResult result)
{
    switch (result)
    {
        case I2C_RES_OK:   return "OK";
        case I2C_RES_NACK: return "NACK";
        case I2C_RES_BUS:  return "BUS";
        default:           return "TIMEOUT";
    }
}

static I2cResult I2cWaitDone(uint32 doneMask)
{
    uint32 steps = I2C_WAIT_STEPS;
    uint32 status;

    for (;;)
    {
        status = I2C_I2CMasterStatus();
        if (0u != (status & (doneMask | I2C_I2C_MSTAT_ERR_XFER)))
        {
            break;
        }
        if (steps == 0u)
        {
            return I2C_RES_TIMEOUT;
        }
        steps--;
        CyDelayUs(I2C_WAIT_STEP_US);
    }

    if (0u != (status & I2C_I2C_MSTAT_ERR_ADDR_NAK))
    {
        return I2C_RES_NACK;
    }
    if (0u != (status & I2C_I2C_MSTAT_ERR_MASK))
    {
        return I2C_RES_BUS;
    }
    return I2C_RES_OK;
}

static I2cResult I2cWriteRaw(uint8 addr, uint8 *data, uint32 len, uint32 mode)
{
    (void)I2C_I2CMasterClearStatus();
    if (I2C_I2C_MSTR_NO_ERROR != I2C_I2CMasterWriteBuf(addr, data, len, mode))
    {
        return I2C_RES_BUS;
    }
    return I2cWaitDone(I2C_I2C_MSTAT_WR_CMPLT);
}

static I2cResult I2cReadRaw(uint8 addr, uint8 *data, uint32 len, uint32 mode)
{
    (void)I2C_I2CMasterClearStatus();
    if (I2C_I2C_MSTR_NO_ERROR != I2C_I2CMasterReadBuf(addr, data, len, mode))
    {
        return I2C_RES_BUS;
    }
    return I2cWaitDone(I2C_I2C_MSTAT_RD_CMPLT);
}

static I2cResult I2cWriteReg(uint8 addr, uint8 reg, const uint8 *data, uint8 len)
{
    I2cResult result;
    uint8     i;

    if (len > I2C_MAX_PAYLOAD)
    {
        return I2C_RES_BUS;
    }

    txBuf[0] = reg;
    for (i = 0u; i < len; i++)
    {
        txBuf[1u + i] = data[i];
    }

    Pin_Mark_Write(1u);
    result = I2cWriteRaw(addr, txBuf, (uint32)len + 1u, I2C_I2C_MODE_COMPLETE_XFER);
    Pin_Mark_Write(0u);
    return result;
}

static I2cResult I2cWriteReg8(uint8 addr, uint8 reg, uint8 value)
{
    return I2cWriteReg(addr, reg, &value, 1u);
}

static I2cResult I2cReadReg(uint8 addr, uint8 reg, uint8 *data, uint8 len)
{
    I2cResult result;

    txBuf[0] = reg;

    Pin_Mark_Write(1u);
#if USE_REPEATED_START
    result = I2cWriteRaw(addr, txBuf, 1u, I2C_I2C_MODE_NO_STOP);
    if (result == I2C_RES_OK)
    {
        result = I2cReadRaw(addr, data, len, I2C_I2C_MODE_REPEAT_START);
    }
#else
    result = I2cWriteRaw(addr, txBuf, 1u, I2C_I2C_MODE_COMPLETE_XFER);
    if (result == I2C_RES_OK)
    {
        result = I2cReadRaw(addr, data, len, I2C_I2C_MODE_COMPLETE_XFER);
    }
#endif
    Pin_Mark_Write(0u);
    return result;
}

static uint8 I2cProbe(uint8 addr)
{
    uint32 status;

    Pin_Mark_Write(1u);
    status = I2C_I2CMasterSendStart(addr, I2C_I2C_WRITE_XFER_MODE, I2C_TIMEOUT_MS);
    (void)I2C_I2CMasterSendStop(I2C_TIMEOUT_MS);
    Pin_Mark_Write(0u);

    return (uint8)(I2C_I2C_MSTR_NO_ERROR == status);
}

static int16 S16Le(const uint8 *p)
{
    return (int16)(((uint16)p[1] << 8) | p[0]);
}

/* ------------------------------------------------------------------------ */
/* Bus scanner & ID check                                                   */
/* ------------------------------------------------------------------------ */

static const char *KnownDevice(uint8 addr)
{
    switch (addr)
    {
        case 0x6Au: return "LSM6DS3TR-C";
        case 0x1Cu: return "LIS3MDL";
        case 0x76u: return "BMP280";
        case 0x24u: return "PCF8574 (LCD1602)";
        default:    return "unknown";
    }
}

static void ScanBus(void)
{
    uint8 addr;
    uint8 found = 0u;

    Print("Scan 0x08..0x77\r\n");
    for (addr = 0x08u; addr <= 0x77u; addr++)
    {
        if (I2cProbe(addr))
        {
            Print("  0x");
            PrintHex8(addr);
            Print(" ");
            Print(KnownDevice(addr));
            Print("\r\n");
            found++;
        }
    }
    Print("Found: ");
    PrintI32(found);
    Print("\r\n");
}

static void ReadOneId(const char *name, uint8 addr, uint8 reg, uint8 expected)
{
    uint8     id = 0u;
    I2cResult result = I2cReadReg(addr, reg, &id, 1u);

    Print(name);
    Print(": ");
    if (result != I2C_RES_OK)
    {
        Print(ResultName(result));
    }
    else
    {
        PrintHex8(id);
        Print((id == expected) ? " OK" : " WRONG");
    }
    Print("\r\n");
}

static void ReadIds(void)
{
    /* Примітка: якщо на платі LSM6DS3 (ID = 0x69), замініть 0x6Au на 0x69u */
    ReadOneId("LSM WHO_AM_I", LSM_ADDR, LSM_REG_WHO_AM_I, 0x6Au);
    ReadOneId("LIS WHO_AM_I", LIS_ADDR, 0x0Fu, 0x3Du);
    ReadOneId("BMP ID",       BMP_ADDR, 0xD0u, 0x58u);
}

/* ------------------------------------------------------------------------ */
/* Sensors initialization                                                   */
/* ------------------------------------------------------------------------ */

static void LsmInit(void)
{
    uint8 ctrl = 0u;
    uint8 tries;

    (void)I2cWriteReg8(LSM_ADDR, LSM_REG_CTRL3_C, 0x01u);     /* CTRL3_C: SW_RESET */
    for (tries = 0u; tries < 20u; tries++)
    {
        CyDelay(1u);
        (void)I2cReadReg(LSM_ADDR, LSM_REG_CTRL3_C, &ctrl, 1u);
        if (0u == (ctrl & 0x01u))
        {
            break;
        }
    }

    (void)I2cWriteReg8(LSM_ADDR, LSM_REG_CTRL3_C, 0x44u);     /* BDU = 1, IF_INC = 1 */
    (void)I2cWriteReg8(LSM_ADDR, LSM_REG_CTRL1_XL, 0x40u);    /* CTRL1_XL: 104 Hz, +-2 g */
    (void)I2cWriteReg8(LSM_ADDR, LSM_REG_CTRL2_G, 0x40u);     /* CTRL2_G: 104 Hz, 250 dps */
}

static void LisInit(void)
{
    (void)I2cWriteReg8(LIS_ADDR, 0x21u, 0x04u);
    CyDelay(10u);
    (void)I2cWriteReg8(LIS_ADDR, 0x20u, 0xF0u);
    (void)I2cWriteReg8(LIS_ADDR, 0x21u, 0x00u);
    (void)I2cWriteReg8(LIS_ADDR, 0x22u, 0x00u);
    (void)I2cWriteReg8(LIS_ADDR, 0x23u, 0x0Cu);
}

static void BmpInit(void)
{
    (void)I2cWriteReg8(BMP_ADDR, 0xE0u, 0xB6u);
    CyDelay(10u);
}

/* ------------------------------------------------------------------------ */
/* Variant 1: Accelerometer Z-axis noise vs ODR                             */
/* ------------------------------------------------------------------------ */

static void CalcStats(const int16 *samples, uint8 count, int16 *minVal, int16 *maxVal, int32 *meanVal)
{
    int32 sum = 0;
    int16 minV = samples[0];
    int16 maxV = samples[0];
    uint8 i;

    for (i = 0u; i < count; i++)
    {
        int16 v = samples[i];
        if (v < minV) { minV = v; }
        if (v > maxV) { maxV = v; }
        sum += (int32)v;
    }

    *minVal  = minV;
    *maxVal  = maxV;
    *meanVal = sum / (int32)count;
}

static void MeasureOdr(const char *label, uint8 ctrl1XlValue)
{
    int16 samples[SAMPLE_COUNT];
    uint8 count = 0u;
    uint8 status = 0u;
    uint8 raw[2];
    int16 minRaw, maxRaw, spanRaw;
    int32 meanRaw, meanMg, spanMg;

    /* 1. Змінюємо ODR та чекаємо 300 мс на стабілізацію фільтра */
    (void)I2cWriteReg8(LSM_ADDR, LSM_REG_CTRL1_XL, ctrl1XlValue);
    CyDelay(300u);

    /* Скидаємо можливий старий непрочитаний відлік перед початком серії */
    (void)I2cReadReg(LSM_ADDR, LSM_REG_OUTZ_L_XL, raw, 2u);

    /* 2. Збираємо 64 нових вимірювання за прапорцем XLDA (біт 0 у 0x1E) */
    while (count < SAMPLE_COUNT)
    {
        if (I2cReadReg(LSM_ADDR, LSM_REG_STATUS, &status, 1u) == I2C_RES_OK)
        {
            if (0u != (status & LSM_STATUS_XLDA))
            {
                if (I2cReadReg(LSM_ADDR, LSM_REG_OUTZ_L_XL, raw, 2u) == I2C_RES_OK)
                {
                    samples[count] = S16Le(raw);
                    count++;
                }
            }
        }
    }

    /* 3. Обчислюємо статистику та виводимо у потрібному форматі */
    CalcStats(samples, SAMPLE_COUNT, &minRaw, &maxRaw, &meanRaw);
    spanRaw = maxRaw - minRaw;
    meanMg  = (meanRaw * 61) / 1000;
    spanMg  = ((int32)spanRaw * 61) / 1000;

    Print(label);
    Print(": Z mean ");
    PrintI32(meanMg);
    Print(" mg, span ");
    PrintI32(spanRaw);
    Print(" LSB (");
    PrintI32(spanMg);
    Print(" mg)\r\n");
}

static void VariantTask(void)
{
    MeasureOdr("ODR 12.5 Hz", 0x10u);
    MeasureOdr("ODR 104 Hz ", 0x40u);
    MeasureOdr("ODR 416 Hz ", 0x60u);
    Print("\r\n");
}

int main(void)
{
    CyGlobalIntEnable;

    Pin_Mark_Write(0u);
    SW_Tx_UART_Start();
    I2C_Start();

    Print("\r\n=== Lab_3 Variant 1 ===\r\n");
    ScanBus();
    ReadIds();

    LsmInit();
    LisInit();
    BmpInit();

    for (;;)
    {
        VariantTask();
        CyDelay(2000u);
    }
}
