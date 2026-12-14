/**
 * 野火「指南者」STM32F103VET6 开发板 —— K1/K2 外部中断方式控制 LED 与蜂鸣器
 * 基于 STM32F10x 标准外设库（StdPeriph 3.5.0），适用于 Keil MDK 工程模板
 *
 * 原理图依据（野火_指南者原理图_2020-05-06.pdf）：
 *   K1 -> KEY1 -> PA0
 *        按键另一端接 3V3；R4=4.7K 下拉到 GND；R7=1K 串接到 PA0；C6=104 硬件消抖
 *        未按 = 低电平，按下 = 高电平  -> EXTI0，上升沿触发
 *   K2 -> KEY2 -> PC13
 *        按键另一端接 3V3；R5=4.7K 下拉到 GND；R11=1K 串接到 PC13；C14=104 硬件消抖
 *        未按 = 低电平，按下 = 高电平  -> EXTI13，上升沿触发（与 EXTI15_10 共用中断向量）
 *
 *   LED_R -> PB5  共阳极（阳极接 3V3），输出低电平点亮，限流电阻 R26=470R
 *   LED_G -> PB0  共阳极，输出低电平点亮，限流电阻 R24=330R
 *   LED_B -> PB1  共阳极，输出低电平点亮，限流电阻 R44=100R
 *   BEEP  -> PA8  经 R19=1K 驱动 NPN 三极管 Q4（S8050，发射极接地），
 *                 有源蜂鸣器接在 3V3 与 Q4 集电极之间；PA8 高电平 -> 蜂鸣器响
 *
 * 功能（中断方式）：
 *   K1 按一下 -> 红灯亮，再按一下 -> 红灯灭（在 EXTI0 中断中翻转）
 *   K2 按一下 -> 蜂鸣器响，再按一下 -> 蜂鸣器不响（在 EXTI15_10 中断中翻转）
 *   进入中断后延时 20ms 再次确认引脚为高电平，作为软件消抖。
 *
 * 工程要点：
 *   1. 需要把 stm32f10x_exti.c 加入工程编译（本副本工程已加入）。
 *   2. 中断服务函数直接写在 main.c 中（本工程的 stm32f10x_it.c 未参与编译）。
 *   3. 打开 AFIO 时钟并用 GPIO_EXTILineConfig 把 PA0/PC13 映射到 EXTI 线。
 *   4. SystemInit() 由启动文件自动调用，主频 72MHz（外部 8MHz 晶振）。
 */

#include "stm32f10x.h"

/* ---------------- 引脚定义 ---------------- */
#define KEY1_PORT          GPIOA
#define KEY1_PIN           GPIO_Pin_0
#define KEY1_CLK           RCC_APB2Periph_GPIOA
#define KEY1_PORT_SOURCE   GPIO_PortSourceGPIOA
#define KEY1_PIN_SOURCE    GPIO_PinSource0
#define KEY1_EXTI_LINE     EXTI_Line0
#define KEY1_EXTI_IRQN     EXTI0_IRQn

#define KEY2_PORT          GPIOC
#define KEY2_PIN           GPIO_Pin_13
#define KEY2_CLK           RCC_APB2Periph_GPIOC
#define KEY2_PORT_SOURCE   GPIO_PortSourceGPIOC
#define KEY2_PIN_SOURCE    GPIO_PinSource13
#define KEY2_EXTI_LINE     EXTI_Line13
#define KEY2_EXTI_IRQN     EXTI15_10_IRQn

#define LED_PORT           GPIOB
#define LED_R_PIN          GPIO_Pin_5
#define LED_G_PIN          GPIO_Pin_0
#define LED_B_PIN          GPIO_Pin_1
#define LED_CLK            RCC_APB2Periph_GPIOB

#define BEEP_PORT          GPIOA
#define BEEP_PIN           GPIO_Pin_8
#define BEEP_CLK           RCC_APB2Periph_GPIOA

/* RGB LED：共阳极，低电平点亮 */
#define LED_R_ON()         GPIO_ResetBits(LED_PORT, LED_R_PIN)
#define LED_R_OFF()        GPIO_SetBits(LED_PORT, LED_R_PIN)

/* 蜂鸣器：PA8 高电平响 */
#define BEEP_ON()          GPIO_SetBits(BEEP_PORT, BEEP_PIN)
#define BEEP_OFF()         GPIO_ResetBits(BEEP_PORT, BEEP_PIN)

/* 按键按下为高电平 */
#define KEY_DOWN(port, pin)  (GPIO_ReadInputDataBit(port, pin) == Bit_SET)

/* ---------------- 全局变量（中断与主程序共享） ---------------- */
static volatile uint8_t led_state = 0;    /* 0 = 灭, 1 = 亮 */
static volatile uint8_t beep_state = 0;   /* 0 = 不响, 1 = 响 */

/* ---------------- 粗略毫秒延时（仅用于中断消抖） ---------------- */
static void Delay_ms(uint32_t ms)
{
    uint32_t i;
    while (ms--) {
        i = SystemCoreClock / 5000;   /* 72MHz 下约 1ms */
        while (i--) {
            __NOP();
        }
    }
}

/* ---------------- GPIO / EXTI / NVIC 初始化 ---------------- */
static void KEY_EXTI_Config(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;
    EXTI_InitTypeDef EXTI_InitStructure;
    NVIC_InitTypeDef NVIC_InitStructure;

    /* 打开 GPIO、AFIO 时钟（外部中断必须开 AFIO） */
    RCC_APB2PeriphClockCmd(KEY1_CLK | KEY2_CLK | LED_CLK | BEEP_CLK | RCC_APB2Periph_AFIO, ENABLE);

    /* K1: PA0 浮空输入，外部 4.7K 下拉 */
    GPIO_InitStructure.GPIO_Pin = KEY1_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(KEY1_PORT, &GPIO_InitStructure);

    /* K2: PC13 浮空输入，外部 4.7K 下拉 */
    GPIO_InitStructure.GPIO_Pin = KEY2_PIN;
    GPIO_Init(KEY2_PORT, &GPIO_InitStructure);

    /* LED: PB0/PB1/PB5 推挽输出，初始高电平使灯全灭 */
    GPIO_InitStructure.GPIO_Pin = LED_R_PIN | LED_G_PIN | LED_B_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_Init(LED_PORT, &GPIO_InitStructure);
    GPIO_SetBits(LED_PORT, LED_R_PIN | LED_G_PIN | LED_B_PIN);

    /* BEEP: PA8 推挽输出，初始低电平使蜂鸣器不响 */
    GPIO_InitStructure.GPIO_Pin = BEEP_PIN;
    GPIO_Init(BEEP_PORT, &GPIO_InitStructure);
    GPIO_ResetBits(BEEP_PORT, BEEP_PIN);

    /* 把 PA0 -> EXTI0，PC13 -> EXTI13 */
    GPIO_EXTILineConfig(KEY1_PORT_SOURCE, KEY1_PIN_SOURCE);
    GPIO_EXTILineConfig(KEY2_PORT_SOURCE, KEY2_PIN_SOURCE);

    /* EXTI0：上升沿触发（按键按下由低变高） */
    EXTI_InitStructure.EXTI_Line = KEY1_EXTI_LINE;
    EXTI_InitStructure.EXTI_Mode = EXTI_Mode_Interrupt;
    EXTI_InitStructure.EXTI_Trigger = EXTI_Trigger_Rising;
    EXTI_InitStructure.EXTI_LineCmd = ENABLE;
    EXTI_Init(&EXTI_InitStructure);

    /* EXTI13：上升沿触发 */
    EXTI_InitStructure.EXTI_Line = KEY2_EXTI_LINE;
    EXTI_Init(&EXTI_InitStructure);

    /* NVIC：使能 EXTI0 与 EXTI15_10 中断通道 */
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_2);

    NVIC_InitStructure.NVIC_IRQChannel = KEY1_EXTI_IRQN;
    NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 0x02;
    NVIC_InitStructure.NVIC_IRQChannelSubPriority = 0x00;
    NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&NVIC_InitStructure);

    NVIC_InitStructure.NVIC_IRQChannel = KEY2_EXTI_IRQN;
    NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 0x02;
    NVIC_Init(&NVIC_InitStructure);
}

/* ---------------- 中断服务函数 ---------------- */

/* K1: PA0 -> EXTI0 */
void EXTI0_IRQHandler(void)
{
    if (EXTI_GetITStatus(KEY1_EXTI_LINE) != RESET) {
        Delay_ms(20);                                   /* 消抖 */
        if (KEY_DOWN(KEY1_PORT, KEY1_PIN)) {
            led_state = !led_state;
            if (led_state) {
                LED_R_ON();
            } else {
                LED_R_OFF();
            }
        }
        EXTI_ClearITPendingBit(KEY1_EXTI_LINE);         /* 清除中断标志 */
    }
}

/* K2: PC13 -> EXTI13，与 EXTI10~15 共用向量 */
void EXTI15_10_IRQHandler(void)
{
    if (EXTI_GetITStatus(KEY2_EXTI_LINE) != RESET) {
        Delay_ms(20);
        if (KEY_DOWN(KEY2_PORT, KEY2_PIN)) {
            beep_state = !beep_state;
            if (beep_state) {
                BEEP_ON();
            } else {
                BEEP_OFF();
            }
        }
        EXTI_ClearITPendingBit(KEY2_EXTI_LINE);
    }
}

/* ---------------- 主程序 ---------------- */
int main(void)
{
    KEY_EXTI_Config();

    /* 所有控制都在中断中完成，主循环空转 */
    while (1) {
    }
}
