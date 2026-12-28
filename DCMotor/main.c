/**************************************************************************//**
 * @file     main.c
 * @version  V1.00
 * @brief    DC Motor PWM control via L9110S on NuMaker-M031SE with
 *           interactive UART0 serial console (+ forward, - reverse, 12-bit speed).
 *
 * Wiring (NuMaker-M031SE <-> L9110S):
 *   PB.5 (UNO A2 / PWM0_CH0) -> L9110S IA
 *   PB.4 (UNO A3 / PWM0_CH1) -> L9110S IB
 *   GND                      -> L9110S GND (common ground with motor power supply)
 *   UART0: PB.12 (RXD), PB.13 (TXD) @ 115200 8-N-1 (Nu-Link2-Me VCOM)
 *
 * SPDX-License-Identifier: Apache-2.0
 ******************************************************************************/
#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "NuMicro.h"

/*---------------------------------------------------------------------------------------------------------*/
/* Macro, type and constant definitions                                                                    */
/*---------------------------------------------------------------------------------------------------------*/
#define MOTOR_PWM_PORT          PWM0
#define MOTOR_CH_IA             0UL     /* PB.5 -> PWM0_CH0 -> L9110S IA */
#define MOTOR_CH_IB             1UL     /* PB.4 -> PWM0_CH1 -> L9110S IB */
#define MOTOR_CH_MASK           (BIT0 | BIT1)

#define MOTOR_PWM_PRESCALER     5UL     /* 48 MHz / (5 + 1) = 8 MHz counter clock */
#define MOTOR_PWM_PERIOD        4095UL  /* CNR = 4095 -> 4096 ticks/period (1953.125 Hz) */
#define MOTOR_SPEED_MAX         (MOTOR_PWM_PERIOD + 1UL) /* 4096 (0 = 0%, 2048 = 50%, 4096 = 100%) */
#define MOTOR_DIR_DEADTIME_US   50000UL /* 50 ms coast delay on direction reversal */

#define CONSOLE_BUF_SIZE        32U

typedef struct
{
    int32_t  speed12;   /* -4096 .. +4096 (>0: forward, <0: reverse, 0: stop) */
    uint32_t pwm_freq;  /* Actual PWM frequency in Hz */
    uint32_t period;    /* PWM CNR value (ticks = period + 1) */
} MotorState_t;

/*---------------------------------------------------------------------------------------------------------*/
/* Global variables                                                                                        */
/*---------------------------------------------------------------------------------------------------------*/
static MotorState_t g_motor = {0, 0UL, 0UL};

/*---------------------------------------------------------------------------------------------------------*/
/*  System Initialization                                                                                  */
/*---------------------------------------------------------------------------------------------------------*/
static void SYS_Init(void)
{
    /* Enable HIRC clock (48 MHz) */
    CLK_EnableXtalRC(CLK_PWRCTL_HIRCEN_Msk);
    CLK_WaitClockReady(CLK_STATUS_HIRCSTB_Msk);

    /* Switch HCLK clock source to HIRC and HCLK source divide 1 */
    CLK_SetHCLK(CLK_CLKSEL0_HCLKSEL_HIRC, CLK_CLKDIV0_HCLK(1));

    /* Enable PWM0 and UART0 module clocks */
    CLK_EnableModuleClock(PWM0_MODULE);
    CLK_EnableModuleClock(UART0_MODULE);

    /* Use HIRC as UART0 clock source */
    CLK_SetModuleClock(UART0_MODULE, CLK_CLKSEL1_UART0SEL_HIRC, CLK_CLKDIV0_UART0(1));

    /* Select PCLK0 (48 MHz) as PWM0 clock source so it works on all M031 revisions */
    CLK_SetModuleClock(PWM0_MODULE, CLK_CLKSEL2_PWM0SEL_PCLK0, (uint32_t)NULL);

    /* Reset PWM0 module */
    SYS_ResetModule(PWM0_RST);

    /* Update System Core Clock */
    SystemCoreClockUpdate();

    /* Set PB.5 / PB.4 multi-function pins for PWM0 Channel 0 / Channel 1 */
    SYS->GPB_MFPL = (SYS->GPB_MFPL & ~(SYS_GPB_MFPL_PB5MFP_Msk |
                                       SYS_GPB_MFPL_PB4MFP_Msk)) |
                    (SYS_GPB_MFPL_PB5MFP_PWM0_CH0 |
                     SYS_GPB_MFPL_PB4MFP_PWM0_CH1);

    /* Set PB.12 / PB.13 multi-function pins for UART0 RXD / TXD */
    SYS->GPB_MFPH = (SYS->GPB_MFPH & ~(SYS_GPB_MFPH_PB12MFP_Msk |
                                       SYS_GPB_MFPH_PB13MFP_Msk)) |
                    (SYS_GPB_MFPH_PB12MFP_UART0_RXD |
                     SYS_GPB_MFPH_PB13MFP_UART0_TXD);
}

/*---------------------------------------------------------------------------------------------------------*/
/*  UART0 Initialization & Helpers                                                                         */
/*---------------------------------------------------------------------------------------------------------*/
static void UART0_Init(void)
{
    SYS_ResetModule(UART0_RST);
    UART_Open(UART0, 115200);
}

static void Console_WriteStr(const char *str)
{
    size_t len = strlen(str);
    if (len > 0U)
    {
        UART_Write(UART0, (uint8_t *)str, (uint32_t)len);
    }
}

static void Console_ReadLine(char *buf, size_t buf_size)
{
    size_t idx = 0U;

    if (buf_size == 0U)
    {
        return;
    }

    while (1)
    {
        if (UART0->FIFOSTS & (UART_FIFOSTS_BIF_Msk | UART_FIFOSTS_FEF_Msk |
                              UART_FIFOSTS_PEF_Msk | UART_FIFOSTS_RXOVIF_Msk))
        {
            UART0->FIFOSTS = (UART_FIFOSTS_BIF_Msk | UART_FIFOSTS_FEF_Msk |
                              UART_FIFOSTS_PEF_Msk | UART_FIFOSTS_RXOVIF_Msk);
        }

        while (UART_GET_RX_EMPTY(UART0) != 0U)
        {
            /* Wait for incoming character in RX FIFO */
        }

        uint8_t ch = UART_READ(UART0);

        if (ch == '\r' || ch == '\n')
        {
            Console_WriteStr("\r\n");
            buf[idx] = '\0';
            return;
        }
        else if (ch == '\b' || ch == 0x7FU)
        {
            if (idx > 0U)
            {
                idx--;
                Console_WriteStr("\b \b");
            }
        }
        else if (ch >= 0x20U && ch <= 0x7EU)
        {
            if (idx + 1U < buf_size)
            {
                buf[idx++] = (char)ch;
                UART_Write(UART0, &ch, 1U);
            }
        }
    }
}

/*---------------------------------------------------------------------------------------------------------*/
/*  Motor PWM Control (L9110S Dual-PWM, Hardware-Native 12-bit Up-Count Mode)                              */
/*---------------------------------------------------------------------------------------------------------*/
static void Motor_ConfigChannelUpCount(uint32_t ch)
{
    uint32_t shift = ch << 1UL;

    PWM_SET_CNR(MOTOR_PWM_PORT, ch, MOTOR_PWM_PERIOD);
    PWM_SET_CMR(MOTOR_PWM_PORT, ch, 0UL);

    /* Up-count waveform: ZP -> HIGH, CMPU -> LOW (hardware priority: CMPU > ZP)
     *   CMR = 0    -> constant LOW  (true 0%)
     *   CMR = 1..4095 -> duty = CMR / 4096
     *   CMR = 4096 -> never matches CMPU -> constant HIGH (true 100%)
     */
    MOTOR_PWM_PORT->WGCTL0 &= ~((PWM_WGCTL0_PRDPCTL0_Msk | PWM_WGCTL0_ZPCTL0_Msk) << shift);
    MOTOR_PWM_PORT->WGCTL0 |= (PWM_OUTPUT_HIGH << (shift + PWM_WGCTL0_ZPCTL0_Pos));
    MOTOR_PWM_PORT->WGCTL1 &= ~((PWM_WGCTL1_CMPDCTL0_Msk | PWM_WGCTL1_CMPUCTL0_Msk) << shift);
    MOTOR_PWM_PORT->WGCTL1 |= (PWM_OUTPUT_LOW << (shift + PWM_WGCTL1_CMPUCTL0_Pos));
}

static void Motor_Init(void)
{
    uint32_t pclk0 = CLK_GetPCLK0Freq();

    /* CH0 and CH1 share prescaler 0 and up-count mode (CNTTYPE0 = 0) */
    PWM_SET_PRESCALER(MOTOR_PWM_PORT, MOTOR_CH_IA, MOTOR_PWM_PRESCALER);
    MOTOR_PWM_PORT->CTL1 &= ~PWM_CTL1_CNTTYPE0_Msk;

    Motor_ConfigChannelUpCount(MOTOR_CH_IA);
    Motor_ConfigChannelUpCount(MOTOR_CH_IB);

    g_motor.period = MOTOR_PWM_PERIOD;
    g_motor.pwm_freq = pclk0 / ((MOTOR_PWM_PRESCALER + 1UL) * MOTOR_SPEED_MAX);

    PWM_EnableOutput(MOTOR_PWM_PORT, MOTOR_CH_MASK);
    PWM_Start(MOTOR_PWM_PORT, MOTOR_CH_MASK);

    g_motor.speed12 = 0;
}

static void Motor_Apply(int32_t speed12)
{
    if (speed12 > (int32_t)MOTOR_SPEED_MAX)
    {
        speed12 = (int32_t)MOTOR_SPEED_MAX;
    }
    else if (speed12 < -(int32_t)MOTOR_SPEED_MAX)
    {
        speed12 = -(int32_t)MOTOR_SPEED_MAX;
    }

    if (speed12 == 0)
    {
        PWM_SET_CMR(MOTOR_PWM_PORT, MOTOR_CH_IA, 0UL);
        PWM_SET_CMR(MOTOR_PWM_PORT, MOTOR_CH_IB, 0UL);
        g_motor.speed12 = 0;
        return;
    }

    /* Insert brief coast dead-time when reversing direction to protect L9110S & power rail */
    if ((g_motor.speed12 > 0 && speed12 < 0) || (g_motor.speed12 < 0 && speed12 > 0))
    {
        PWM_SET_CMR(MOTOR_PWM_PORT, MOTOR_CH_IA, 0UL);
        PWM_SET_CMR(MOTOR_PWM_PORT, MOTOR_CH_IB, 0UL);
        CLK_SysTickDelay(MOTOR_DIR_DEADTIME_US);
    }

    if (speed12 > 0)
    {
        PWM_SET_CMR(MOTOR_PWM_PORT, MOTOR_CH_IB, 0UL);
        PWM_SET_CMR(MOTOR_PWM_PORT, MOTOR_CH_IA, (uint32_t)speed12);
    }
    else
    {
        PWM_SET_CMR(MOTOR_PWM_PORT, MOTOR_CH_IA, 0UL);
        PWM_SET_CMR(MOTOR_PWM_PORT, MOTOR_CH_IB, (uint32_t)(-speed12));
    }

    g_motor.speed12 = speed12;
}

/*---------------------------------------------------------------------------------------------------------*/
/*  Command Parsing & Status Reporting                                                                     */
/*---------------------------------------------------------------------------------------------------------*/
static bool ParseCommand(const char *line, int32_t *out_speed12)
{
    const char *p = line;
    int32_t sign = 1;
    uint32_t val = 0UL;
    bool has_digits = false;

    while (*p != '\0' && isspace((unsigned char)*p))
    {
        p++;
    }

    if (*p == '\0')
    {
        return false;
    }

    if (*p == '+')
    {
        sign = 1;
        p++;
    }
    else if (*p == '-')
    {
        sign = -1;
        p++;
    }

    while (*p != '\0' && isdigit((unsigned char)*p))
    {
        has_digits = true;
        val = (val * 10UL) + (uint32_t)(*p - '0');
        if (val > MOTOR_SPEED_MAX)
        {
            return false;
        }
        p++;
    }

    while (*p != '\0' && isspace((unsigned char)*p))
    {
        p++;
    }

    if (!has_digits || *p != '\0')
    {
        return false;
    }

    *out_speed12 = (val == 0UL) ? 0 : (sign * (int32_t)val);
    return true;
}

static void Console_PrintStatus(void)
{
    char msg[128];
    const char *dir_str = (g_motor.speed12 > 0) ? "FWD (+)" :
                          (g_motor.speed12 < 0) ? "REV (-)" : "STOP";
    uint32_t mag = (uint32_t)((g_motor.speed12 < 0) ? -g_motor.speed12 : g_motor.speed12);
    uint32_t duty_x10 = (mag * 1000UL + (MOTOR_SPEED_MAX / 2UL)) / MOTOR_SPEED_MAX;

    int len = snprintf(msg, sizeof(msg),
                       "[Motor] %s | speed=%ld (%lu.%lu%%) | freq=%luHz | CNR=%lu | IA=%lu IB=%lu\r\n",
                       dir_str,
                       (long)g_motor.speed12,
                       duty_x10 / 10UL,
                       duty_x10 % 10UL,
                       g_motor.pwm_freq,
                       g_motor.period,
                       PWM_GET_CMR(MOTOR_PWM_PORT, MOTOR_CH_IA),
                       PWM_GET_CMR(MOTOR_PWM_PORT, MOTOR_CH_IB));
    if (len > 0)
    {
        size_t write_len = ((size_t)len < sizeof(msg)) ? (size_t)len : (sizeof(msg) - 1U);
        UART_Write(UART0, (uint8_t *)msg, (uint32_t)write_len);
    }
}

/*---------------------------------------------------------------------------------------------------------*/
/*  Main Function                                                                                          */
/*---------------------------------------------------------------------------------------------------------*/
int main(void)
{
    char line[CONSOLE_BUF_SIZE];

    /* Unlock protected registers */
    SYS_UnlockReg();

    /* Init System, IP clock and multi-function I/O */
    SYS_Init();

    /* Init UART0 before locking protected registers */
    UART0_Init();

    /* Lock protected registers */
    SYS_LockReg();

    /* Init PWM0 CH0/CH1 for L9110S in stopped state */
    Motor_Init();

    Console_WriteStr("\r\n==================================================\r\n");
    Console_WriteStr(" NuMaker-M031SE DC Motor PWM Control (L9110S)\r\n");
    Console_WriteStr(" PWM0_CH0 (PB.5 / UNO A2) -> L9110S IA\r\n");
    Console_WriteStr(" PWM0_CH1 (PB.4 / UNO A3) -> L9110S IB\r\n");
    Console_WriteStr(" Native 12-bit PWM: 1953.125 Hz (CNR=4095) | Input: -4096..4096\r\n");
    Console_WriteStr("==================================================\r\n");
    Console_PrintStatus();

    while (1)
    {
        int32_t speed12 = 0;

        Console_WriteStr("Enter speed (-4096..4096, >0 FWD, <0 REV, 0 STOP): ");
        Console_ReadLine(line, sizeof(line));

        if (ParseCommand(line, &speed12))
        {
            Motor_Apply(speed12);
            Console_PrintStatus();
        }
        else
        {
            Console_WriteStr("Invalid input! Enter an integer from -4096 to 4096.\r\n");
        }
    }

    return 0;
}
