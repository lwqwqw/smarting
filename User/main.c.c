/**
 * ??“???”STM32F103VET6 ??? —— SOS ?????(main.c)
 * ????:STM32F10x ?????(StdPeriph Library)
 *
 * ??(? SOS_BEEP.hex ????,????):
 *   S:?? 200ms / ? 200ms × 3
 *   ?? 400ms
 *   O:?? 600ms / ? 200ms × 3
 *   ?? 400ms
 *   S:?? 200ms / ? 200ms × 3
 *   ?? 1000ms,????
 *
 * ?????(??_??????_2020-05-06.pdf ? 3 ?):
 *   BEEP ?? = PA8 -> R19(1K) -> Q4(S8050) ??,R12(10K) ??,
 *   ???? 3V3 ? Q4 ?????,D6(IN4148) ???
 *   ?? PA8 ????? -> ????;??? -> ??
 *
 * ??:??????? SystemInit(),HSE 8MHz -> PLL 72MHz?
 * ??:???? SysTick ? COUNTFLAG,?????,
 *       ????? stm32f10x_it.c ??? SysTick_Handler?
 */
#include "stm32f10x.h"

#define BEEP_PORT        GPIOA
#define BEEP_PIN         GPIO_Pin_8
#define BEEP_ON()        GPIO_SetBits(BEEP_PORT, BEEP_PIN)
#define BEEP_OFF()       GPIO_ResetBits(BEEP_PORT, BEEP_PIN)

/* SOS ????(??),?????? */
#define SOS_SHORT_ON_MS   200U
#define SOS_SHORT_OFF_MS  200U
#define SOS_LONG_ON_MS    600U
#define SOS_GAP_MS        400U    /* ??????? */
#define SOS_REPEAT_MS     1000U   /* ?? SOS ?????? */

/** ??? 1ms SysTick ??(????,?????) */
static void Delay_Init(void)
{
    SysTick->LOAD = (SystemCoreClock / 1000U) - 1U;  /* 72MHz -> 72000-1 */
    SysTick->VAL  = 0U;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;
}

/** ????:? VAL ?????,?? COUNTFLAG ?? */
static void Delay_ms(uint32_t ms)
{
    while (ms > 0U)
    {
        SysTick->VAL = 0U;
        while ((SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) == 0U)
        {
            /* ???? 1ms ???? */
        }
        ms--;
    }
}

/** ?????? GPIO:PA8 ???? */
static void BEEP_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);

    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin   = BEEP_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(BEEP_PORT, &gpio);

    BEEP_OFF();   /* ????? */
}

/**
 * ????“?”?
 * @param times  ????
 * @param on_ms  ??????
 * @param off_ms ????????
 */
static void SOS_Beep_Group(uint8_t times, uint16_t on_ms, uint16_t off_ms)
{
    uint8_t i;

    for (i = 0U; i < times; i++)
    {
        BEEP_ON();
        Delay_ms(on_ms);

        BEEP_OFF();
        Delay_ms(off_ms);
    }
}

int main(void)
{
    Delay_Init();
    BEEP_Init();

    Delay_ms(500U);   /* ???? */

    while (1)
    {
        /* S:?? */
        SOS_Beep_Group(3U, SOS_SHORT_ON_MS, SOS_SHORT_OFF_MS);
        Delay_ms(SOS_GAP_MS);

        /* O:?? */
        SOS_Beep_Group(3U, SOS_LONG_ON_MS, SOS_SHORT_OFF_MS);
        Delay_ms(SOS_GAP_MS);

        /* S:?? */
        SOS_Beep_Group(3U, SOS_SHORT_ON_MS, SOS_SHORT_OFF_MS);

        /* ????,????? */
        Delay_ms(SOS_REPEAT_MS);
    }
}
