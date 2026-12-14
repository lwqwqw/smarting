/**
 * 野火「指南者」STM32F103VET6 开发板 —— K1/K2 按键控制 LED 与蜂鸣器
 * 基于 STM32F10x 标准外设库（StdPeriph 3.5.0），适用于 Keil MDK 工程模板
 *
 * 原理图依据（野火_指南者原理图_2020-05-06.pdf）：
 *   K1 -> KEY1 -> PA0
 *        按键另一端接 3V3；R4=4.7K 下拉到 GND；R7=1K 串接到 PA0；C6=104 硬件消抖
 *        未按 = 低电平，按下 = 高电平
 *   K2 -> KEY2 -> PC13
 *        按键另一端接 3V3；R5=4.7K 下拉到 GND；R11=1K 串接到 PC13；C14=104 硬件消抖
 *        未按 = 低电平，按下 = 高电平
 *
 *   LED_R -> PB5  共阳极（阳极接 3V3），输出低电平点亮，限流电阻 R26=470R
 *   LED_G -> PB0  共阳极，输出低电平点亮，限流电阻 R24=330R
 *   LED_B -> PB1  共阳极，输出低电平点亮，限流电阻 R44=100R
 *   BEEP  -> PA8  经 R19=1K 驱动 NPN 三极管 Q4（S8050，发射极接地），
 *                 有源蜂鸣器接在 3V3 与 Q4 集电极之间；PA8 高电平 -> 蜂鸣器响
 *
 * 功能：
 *   K1 按一下 -> 红灯亮，再按一下 -> 红灯灭（翻转）
 *   K2 按一下 -> 蜂鸣器响，再按一下 -> 蜂鸣器不响（翻转）
 *   按键均带 20ms 软件消抖，并等待松开，长按不会连续触发。
 *
 * 工程要点：
 *   1. 使用野火标准库工程模板（含 startup_stm32f10x_hd.s、system_stm32f10x.c），
 *      SystemInit() 由启动文件自动调用，主频配置为 72MHz（外部 8MHz 晶振）。
 *   2. stm32f10x_conf.h 中需包含 stm32f10x_gpio.h 与 stm32f10x_rcc.h。
 *   3. 本文件替换模板中的 main.c 即可编译下载。
 */

#include "stm32f10x.h"

/* ---------------- 引脚定义 ---------------- */
#define KEY1_PORT          GPIOA
#define KEY1_PIN           GPIO_Pin_0
#define KEY1_CLK           RCC_APB2Periph_GPIOA

#define KEY2_PORT          GPIOC
#define KEY2_PIN           GPIO_Pin_13
#define KEY2_CLK           RCC_APB2Periph_GPIOC

#define LED_PORT           GPIOB
#define LED_R_PIN          GPIO_Pin_5
#define LED_G_PIN          GPIO_Pin_0
#define LED_B_PIN          GPIO_Pin_1
#define LED_CLK            RCC_APB2Periph_GPIOB

#define BEEP_PORT          GPIOA
#define BEEP_PIN           GPIO_Pin_8
#define BEEP_CLK           RCC_APB2Periph_GPIOA

/* 按键：原理图按下为高电平 */
#define KEY1_DOWN()        (GPIO_ReadInputDataBit(KEY1_PORT, KEY1_PIN) == Bit_SET)
#define KEY2_DOWN()        (GPIO_ReadInputDataBit(KEY2_PORT, KEY2_PIN) == Bit_SET)

/* RGB  LED：共阳极，低电平点亮 */
#define LED_R_ON()         GPIO_ResetBits(LED_PORT, LED_R_PIN)
#define LED_R_OFF()        GPIO_SetBits(LED_PORT, LED_R_PIN)

/* 蜂鸣器：PA8 输出高电平，NPN 三极管导通，蜂鸣器响 */
#define BEEP_ON()          GPIO_SetBits(BEEP_PORT, BEEP_PIN)
#define BEEP_OFF()         GPIO_ResetBits(BEEP_PORT, BEEP_PIN)

/* ---------------- 粗略毫秒延时 ---------------- */
static void Delay_ms(uint32_t ms)
{
    uint32_t i;
    while (ms--) {
        i = SystemCoreClock / 5000;   /* 72MHz 下约 1ms，仅用于按键消抖 */
        while (i--) {
            __NOP();
        }
    }
}

/* ---------------- GPIO 初始化 ---------------- */
static void GPIO_Config(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;

    RCC_APB2PeriphClockCmd(KEY1_CLK | KEY2_CLK | LED_CLK | BEEP_CLK, ENABLE);

    /* K1: PA0 浮空输入，外部 4.7K 已下拉到 GND */
    GPIO_InitStructure.GPIO_Pin = KEY1_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(KEY1_PORT, &GPIO_InitStructure);

    /* K2: PC13 浮空输入，外部 4.7K 已下拉到 GND */
    GPIO_InitStructure.GPIO_Pin = KEY2_PIN;
    GPIO_Init(KEY2_PORT, &GPIO_InitStructure);

    /* LED: PB0/PB1/PB5 推挽输出，初始输出高电平使灯全灭 */
    GPIO_InitStructure.GPIO_Pin = LED_R_PIN | LED_G_PIN | LED_B_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(LED_PORT, &GPIO_InitStructure);
    GPIO_SetBits(LED_PORT, LED_R_PIN | LED_G_PIN | LED_B_PIN);

    /* BEEP: PA8 推挽输出，初始低电平使蜂鸣器不响 */
    GPIO_InitStructure.GPIO_Pin = BEEP_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(BEEP_PORT, &GPIO_InitStructure);
    GPIO_ResetBits(BEEP_PORT, BEEP_PIN);
}

/* 检测一次完整的“按下并松开”，返回 1 表示有效按键 */
static uint8_t KEY1_Scan(void)
{
    if (KEY1_DOWN()) {
        Delay_ms(20);                 /* 消抖 */
        if (KEY1_DOWN()) {
            while (KEY1_DOWN()) { }   /* 等待松开，避免长按连续触发 */
            return 1;
        }
    }
    return 0;
}

static uint8_t KEY2_Scan(void)
{
    if (KEY2_DOWN()) {
        Delay_ms(20);
        if (KEY2_DOWN()) {
            while (KEY2_DOWN()) { }
            return 1;
        }
    }
    return 0;
}

/* ---------------- 主程序 ---------------- */
int main(void)
{
    uint8_t led_state = 0;    /* 0 = 灭, 1 = 亮 */
    uint8_t beep_state = 0;   /* 0 = 不响, 1 = 响 */

    GPIO_Config();

    while (1) {
        if (KEY1_Scan()) {
            led_state = !led_state;
            if (led_state) {
                LED_R_ON();           /* 红灯亮（低电平点亮） */
            } else {
                LED_R_OFF();          /* 红灯灭 */
            }
        }

        if (KEY2_Scan()) {
            beep_state = !beep_state;
            if (beep_state) {
                BEEP_ON();            /* PA8 高电平，蜂鸣器响 */
            } else {
                BEEP_OFF();           /* PA8 低电平，蜂鸣器不响 */
            }
        }
    }
}
