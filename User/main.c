 /**
 * ???????STM32F103VET6 —— SOS ?????
 *
 * ????:???? 3 ?,BEEP ??? PA8,? R19(1K) ?? Q4(S8050 NPN)?
 * PA8 = 1 -> Q4 ?? -> ??????;PA8 = 0 -> ??
 *
 * ??:??(?) + ??(?) + ??(?),?????
 *   ?:? 120ms,?? 180ms
 *   ?:? 360ms,?? 180ms
 *   ????:300ms,SOS ????? 800ms
 *
 * ??:??????,????????;SystemInit() ???????,
 *       ?? 8MHz ????? 72MHz?
 */

#include "stm32f10x.h"

/* ---------------- ??????? ---------------- */
#define BEEP_GPIO   GPIOA
#define BEEP_PIN    GPIO_Pin_8

static void BEEP_GPIO_Config(void)
{
    /* ?? GPIOA ?? */
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN;

    /* PA8:????,50MHz?CRH ? CNF8=00, MODE8=11 */
    BEEP_GPIO->CRH &= ~(GPIO_CRH_CNF8 | GPIO_CRH_MODE8);
    BEEP_GPIO->CRH |= GPIO_CRH_MODE8;

    /* ??????? */
    BEEP_GPIO->BSRR = GPIO_BSRR_BR8;
}

static void BEEP_ON(void)  { BEEP_GPIO->BSRR = GPIO_BSRR_BS8; }
static void BEEP_OFF(void) { BEEP_GPIO->BSRR = GPIO_BSRR_BR8; }

/**
 * @brief  ????:?? SysTick,?????
 */
static void Delay_ms(uint32_t ms)
{
    while (ms--)
    {
        SysTick->LOAD = (SystemCoreClock / 1000U) - 1U;
        SysTick->VAL  = 0U;
        SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;

        while ((SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) == 0U)
        {
        }

        SysTick->CTRL = 0U;
    }
}

/**
 * @brief  ????????
 */
static void Beep_OnFor(uint32_t ms)
{
    BEEP_ON();
    Delay_ms(ms);
    BEEP_OFF();
}

/* ??(?) */
static void Beep_Dot(void)
{
    Beep_OnFor(120);
    Delay_ms(180);
}

/* ??(?) */
static void Beep_Dash(void)
{
    Beep_OnFor(360);
    Delay_ms(180);
}

/**
 * @brief  ???? SOS:... --- ...
 */
static void SOS_Alarm(void)
{
    uint8_t i;

    while (1)
    {
        /* ?? */
        for (i = 0; i < 3; i++)
        {
            Beep_Dot();
        }
        Delay_ms(300);   /* ???? */

        /* ?? */
        for (i = 0; i < 3; i++)
        {
            Beep_Dash();
        }
        Delay_ms(300);   /* ???? */

        /* ?? */
        for (i = 0; i < 3; i++)
        {
            Beep_Dot();
        }
        Delay_ms(800);   /* ???????? */
    }
}

int main(void)
{
    /* SystemInit() ?????????:HSE 8MHz -> 72MHz */

    BEEP_GPIO_Config();
    SOS_Alarm();

    while (1)
    {
    }
}

