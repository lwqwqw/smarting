/**
 * Seven-color RGB running LED for STM32F103 (Keil MDK-ARM).
 *
 * Hardware (common-anode RGB LED, active low):
 *   PB5 -> Red
 *   PB0 -> Green
 *   PB1 -> Blue
 *
 * GPIO configuration (GPIOB_CRL):
 *   CNF[1:0]  = 00 : General purpose push-pull output
 *   MODE[1:0] = 11 : Output mode, max speed 50 MHz
 *
 * Seven colors: Red, Green, Blue, Yellow, Cyan, Magenta, White.
 */

#include "stm32f10x.h"

#define RGB_R_PIN          GPIO_Pin_5
#define RGB_G_PIN          GPIO_Pin_0
#define RGB_B_PIN          GPIO_Pin_1
#define RGB_ALL_PINS       (RGB_R_PIN | RGB_G_PIN | RGB_B_PIN)

#define RGB_ON_DELAY_MS    300U
#define RGB_OFF_DELAY_MS   80U

static const uint16_t rgb_color_table[7] =
{
    RGB_R_PIN,                         /* Red     */
    RGB_G_PIN,                         /* Green   */
    RGB_B_PIN,                         /* Blue    */
    RGB_R_PIN | RGB_G_PIN,             /* Yellow  */
    RGB_G_PIN | RGB_B_PIN,             /* Cyan    */
    RGB_R_PIN | RGB_B_PIN,             /* Magenta */
    RGB_R_PIN | RGB_G_PIN | RGB_B_PIN  /* White   */
};

/**
 * @brief  Enable GPIOB clock and configure PB0/PB1/PB5 as push-pull output.
 */
static void RGB_GPIO_Config(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_IOPBEN;

    GPIOB->CRL &= ~(GPIO_CRL_MODE0 | GPIO_CRL_CNF0 |
                    GPIO_CRL_MODE1 | GPIO_CRL_CNF1 |
                    GPIO_CRL_MODE5 | GPIO_CRL_CNF5);

    /* MODE = 11 (50 MHz), CNF = 00 (general push-pull). */
    GPIOB->CRL |= (GPIO_CRL_MODE0 | GPIO_CRL_MODE1 | GPIO_CRL_MODE5);

    /* Common-anode LED: high level turns a channel off. */
    GPIOB->BSRR = (uint32_t)RGB_ALL_PINS;
}

/**
 * @brief  Millisecond delay based on SysTick.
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
 * @brief  Light selected channels and turn the others off.
 * @param  on_pins  Bit mask of RGB pins to drive low.
 */
static void RGB_SetColor(uint16_t on_pins)
{
    GPIOB->BSRR = (uint32_t)RGB_ALL_PINS;
    GPIOB->BSRR = ((uint32_t)on_pins << 16);
}

int main(void)
{
    uint8_t i;

    RGB_GPIO_Config();

    while (1)
    {
        for (i = 0; i < 7U; i++)
        {
            RGB_SetColor(rgb_color_table[i]);
            Delay_ms(RGB_ON_DELAY_MS);

            GPIOB->BSRR = (uint32_t)RGB_ALL_PINS;
            Delay_ms(RGB_OFF_DELAY_MS);
        }
    }
}
