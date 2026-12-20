
#include "project.h"

#define I2C_TIMEOUT_MS      (5u)
#define I2C_WAIT_STEP_US    (10u)
#define I2C_WAIT_STEPS      (500u)    /* 500 * 10 us = 5 ms */
#define I2C_MAX_PAYLOAD     (16u)

#define USE_REPEATED_START  (1u)      /* 0 = separate transactions with STOP between register write and read */

/* Step 10 experiments: set to 1, rebuild and program */
#define EXP_LSM_WRONG_ADDR  (0u)      /* use 0x6B instead of 0x6A for LSM6DS3TR-C */
#define EXP_LCD_BACKLIGHT   (0u)      /* write 0x00 / 0x08 to the PCF8574 (LCD backlight) */

#if EXP_LSM_WRONG_ADDR
#define LSM_ADDR            (0x6Bu)
#else
#define LSM_ADDR            (0x6Au)
#endif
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
#define LSM_STATUS_XLDA     (0x01u)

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

/* Value in hundredths: 2537 -> 25.37 */
static void PrintFixed2(int32 hundredths)
{
    int32 absValue = (hundredths < 0) ? -hundredths : hundredths;

    if (hundredths < 0)
    {
        SW_Tx_UART_PutChar((uint8)'-');
    }
    PrintI32(absValue / 100);
    SW_Tx_UART_PutChar((uint8)'.');
    SW_Tx_UART_PutChar((uint8)('0' + ((absValue / 10) % 10)));
    SW_Tx_UART_PutChar((uint8)('0' + (absValue % 10)));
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

/* Waits until the transfer is finished: success, error or timeout. */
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

/* S Addr+W Reg Data... P. Pin_Mark = 1 for the whole transaction. */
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

/* S Addr+W Reg Sr Addr+R Data... P (or with STOP in between if USE_REPEATED_START = 0) */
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

/* Address only: S Addr+W P. Returns 1 if the device answered with ACK. */
static uint8 I2cProbe(uint8 addr)
{
    uint32 status;

    Pin_Mark_Write(1u);
    status = I2C_I2CMasterSendStart(addr, I2C_I2C_WRITE_XFER_MODE, I2C_TIMEOUT_MS);
    (void)I2C_I2CMasterSendStop(I2C_TIMEOUT_MS);
    Pin_Mark_Write(0u);

    return (uint8)(I2C_I2C_MSTR_NO_ERROR == status);
}

/* Signed 16-bit value from two bytes (low byte first) */
static int16 S16Le(const uint8 *p)
{
    return (int16)(((uint16)p[1] << 8) | p[0]);
}

/* ------------------------------------------------------------------------ */
/* Bus scanner                                                              */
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

/* ------------------------------------------------------------------------ */
/* Device identifiers                                                       */
/* ------------------------------------------------------------------------ */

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
    ReadOneId("LSM WHO_AM_I", LSM_ADDR, LSM_REG_WHO_AM_I, 0x69u); /* LSM6DS3 on the board: 0x69 (LSM6DS3TR-C: 0x6A) */
    ReadOneId("LIS WHO_AM_I", LIS_ADDR, 0x0Fu, 0x3Du);
    ReadOneId("BMP ID",       BMP_ADDR, 0xD0u, 0x58u);
}

/* ------------------------------------------------------------------------ */
/* LSM6DS3TR-C: accelerometer, gyroscope, temperature                       */
/* ------------------------------------------------------------------------ */

static uint8 lsmReady = 0u;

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
    lsmReady = 1u;
}

static void LsmPrint(void)
{
    uint8     d[14];
    I2cResult result;

    result = I2cReadReg(LSM_ADDR, LSM_REG_OUT_TEMP_L, d, 14u);   /* OUT_TEMP, gyroscope, accelerometer */
    Print("LSM  ");
    if (result != I2C_RES_OK)
    {
        Print(ResultName(result));
        Print("\r\n");
        return;
    }

    Print("acc[mg] ");
    PrintI32(((int32)S16Le(&d[8])  * 61) / 1000);  Print(" ");
    PrintI32(((int32)S16Le(&d[10]) * 61) / 1000);  Print(" ");
    PrintI32(((int32)S16Le(&d[12]) * 61) / 1000);
    Print("  gyr[mdps] ");
    PrintI32(((int32)S16Le(&d[2]) * 875) / 100);   Print(" ");
    PrintI32(((int32)S16Le(&d[4]) * 875) / 100);   Print(" ");
    PrintI32(((int32)S16Le(&d[6]) * 875) / 100);
    Print("  T[C] ");
    PrintFixed2(2500 + (((int32)S16Le(&d[0]) * 100) / 256));
    Print("\r\n");
}

/* ------------------------------------------------------------------------ */
/* LIS3MDL: magnetometer                                                    */
/* ------------------------------------------------------------------------ */

static uint8 lisReady = 0u;

static void LisInit(void)
{
    (void)I2cWriteReg8(LIS_ADDR, 0x21u, 0x04u);       /* CTRL_REG2: SOFT_RST */
    CyDelay(10u);
    (void)I2cWriteReg8(LIS_ADDR, 0x20u, 0xF0u);       /* CTRL_REG1: TEMP_EN, UHP XY, 10 Hz */
    (void)I2cWriteReg8(LIS_ADDR, 0x21u, 0x00u);       /* CTRL_REG2: +-4 gauss */
    (void)I2cWriteReg8(LIS_ADDR, 0x22u, 0x00u);       /* CTRL_REG3: continuous conversion */
    (void)I2cWriteReg8(LIS_ADDR, 0x23u, 0x0Cu);       /* CTRL_REG4: UHP Z */
    lisReady = 1u;
}

static void LisPrint(void)
{
    uint8     d[8];
    I2cResult result;

    /* MSB of the register address = 1: auto-increment for multi-byte reads */
    result = I2cReadReg(LIS_ADDR, (uint8)(0x28u | 0x80u), d, 8u);
    Print("LIS  ");
    if (result != I2C_RES_OK)
    {
        Print(ResultName(result));
        Print("\r\n");
        return;
    }

    Print("mag[mG] ");
    PrintI32(((int32)S16Le(&d[0]) * 1000) / 6842);  Print(" ");
    PrintI32(((int32)S16Le(&d[2]) * 1000) / 6842);  Print(" ");
    PrintI32(((int32)S16Le(&d[4]) * 1000) / 6842);
    Print("  T[C] ");
    PrintFixed2(2500 + (((int32)S16Le(&d[6]) * 100) / 8));
    Print("\r\n");
}

/* ------------------------------------------------------------------------ */
/* BMP280: temperature and pressure                                         */
/* ------------------------------------------------------------------------ */

static uint8  bmpReady = 0u;
static uint16 bmpT1;
static int16  bmpT2;
static int16  bmpT3;

static void BmpInit(void)
{
    uint8 cal[6];

    (void)I2cWriteReg8(BMP_ADDR, 0xE0u, 0xB6u);       /* reset */
    CyDelay(10u);

    if (I2C_RES_OK != I2cReadReg(BMP_ADDR, 0x88u, cal, 6u))   /* dig_T1..dig_T3 */
    {
        Print("BMP calibration read failed\r\n");
        return;
    }
    bmpT1 = (uint16)S16Le(&cal[0]);
    bmpT2 = S16Le(&cal[2]);
    bmpT3 = S16Le(&cal[4]);
    bmpReady = 1u;
}

/* Bosch datasheet formula; result in hundredths of a degree Celsius */
static int32 BmpCompensateT(int32 adcT)
{
    int32 var1 = (((adcT >> 3) - ((int32)bmpT1 << 1)) * (int32)bmpT2) >> 11;
    int32 diff = (adcT >> 4) - (int32)bmpT1;
    int32 var2 = (((diff * diff) >> 12) * (int32)bmpT3) >> 14;

    return (((var1 + var2) * 5) + 128) >> 8;
}

static void BmpPrint(void)
{
    uint8     d[6];
    uint8     status = 0x08u;
    uint8     tries;
    I2cResult result;
    int32     rawT;
    int32     rawP;

    /* ctrl_meas: osrs_t x1, osrs_p x1, forced mode: start a single measurement */
    result = I2cWriteReg8(BMP_ADDR, 0xF4u, 0x25u);
    for (tries = 0u; (result == I2C_RES_OK) && (tries < 20u) && (0u != (status & 0x08u)); tries++)
    {
        CyDelay(1u);
        result = I2cReadReg(BMP_ADDR, 0xF3u, &status, 1u);   /* status.measuring */
    }
    if (result == I2C_RES_OK)
    {
        result = I2cReadReg(BMP_ADDR, 0xF7u, d, 6u);
    }

    Print("BMP  ");
    if (result != I2C_RES_OK)
    {
        Print(ResultName(result));
        Print("\r\n");
        return;
    }

    rawP = ((int32)d[0] << 12) | ((int32)d[1] << 4) | (d[2] >> 4);
    rawT = ((int32)d[3] << 12) | ((int32)d[4] << 4) | (d[5] >> 4);

    Print("T[C] ");
    PrintFixed2(BmpCompensateT(rawT));
    Print("  raw P ");
    PrintI32(rawP);
    Print("\r\n");
}

#if EXP_LCD_BACKLIGHT
/* Single data byte without a register address: S Addr+W Data P.
 * PCF8574 puts the byte straight on its outputs, bit 3 drives the backlight. */
static void LcdBacklight(uint8 value)
{
    I2cResult result;

    Pin_Mark_Write(1u);
    result = I2cWriteRaw(LCD_ADDR, &value, 1u, I2C_I2C_MODE_COMPLETE_XFER);
    Pin_Mark_Write(0u);

    Print("LCD  0x");
    PrintHex8(value);
    Print(" ");
    Print(ResultName(result));
    Print("\r\n");
}
#endif

int main(void)
{
    CyGlobalIntEnable;

    Pin_Mark_Write(0u);
    SW_Tx_UART_Start();
    I2C_Start();

    Print("\r\n=== Lab_3 I2C ===\r\n");
    ScanBus();
    ReadIds();

    LsmInit();
    LisInit();
    BmpInit();

    for (;;)
    {
#if EXP_LCD_BACKLIGHT
        LcdBacklight(0x00u);
        CyDelay(500u);
        LcdBacklight(0x08u);
        CyDelay(500u);
#else
        if (lsmReady) { LsmPrint(); }
        if (lisReady) { LisPrint(); }
        if (bmpReady) { BmpPrint(); }
        Print("\r\n");
        CyDelay(500u);
#endif
    }
}
