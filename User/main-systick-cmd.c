/**
 * 野火「指南者」STM32F103VET6 —— 串口命令控制 LED / 蜂鸣器（SysTick 时基）
 *
 * 硬件连接（依据 野火_指南者原理图_2020-05-06.pdf）：
 *   USART1_TX -> PA9，USART1_RX -> PA10（板载 CH340G USB 转串口，115200-8-N-1）
 *   LED_R     -> PB5，共阳极，输出低电平点亮
 *   BEEP      -> PA8，输出高电平蜂鸣器响
 *
 * 功能（串口助手敲字符，波特率 115200）：
 *   '1' -> 灯亮       '2' -> 灯灭
 *   '3' -> 蜂鸣器响    '4' -> 蜂鸣器灭
 *   '0' -> 灯和蜂鸣器全灭
 *   每收到一个字符立即执行对应动作，并把该字符回显一次便于确认。
 *
 * 时钟/时基：
 *   SysTick 配置为 1ms 中断，作为系统精确时基（替代原来用空循环做的粗略节拍/延时）。
 *   g_ms 提供毫秒计数，Delay_ms() 基于它实现精确毫秒延时。
 *
 * 说明：本文件覆盖 User\main.c。中断服务函数写在本文件内
 *       （本工程 stm32f10x_it.c 未参与编译）。
 *       若想控制 RGB 三色灯整体亮灭，把 LED_ON/OFF 宏改为同时操作
 *       PB5/PB0/PB1 即可（PB0=绿、PB1=蓝，同为共阳极低电平点亮）。
 */
#include "stm32f10x.h"

/*---------------------------- 引脚与电平定义 ----------------------------*/
#define LED_PORT           GPIOB
#define LED_PIN            GPIO_Pin_5          /* PB5：共阳极红灯，低电平点亮 */
#define LED_CLK            RCC_APB2Periph_GPIOB
#define LED_ON()           GPIO_ResetBits(LED_PORT, LED_PIN)
#define LED_OFF()          GPIO_SetBits(LED_PORT, LED_PIN)

#define BEEP_PORT          GPIOA
#define BEEP_PIN           GPIO_Pin_8          /* PA8：高电平蜂鸣器响 */
#define BEEP_CLK           RCC_APB2Periph_GPIOA
#define BEEP_ON()          GPIO_SetBits(BEEP_PORT, BEEP_PIN)
#define BEEP_OFF()         GPIO_ResetBits(BEEP_PORT, BEEP_PIN)

#define ECHO_BAUD          115200U

/* PA9(TX)=复用推挽(CNF=10,MODE=11)->0xB；PA10(RX)=浮空输入(CNF=01,MODE=00)->0x4 */
#define USART1_TX_CRH_MASK  (0xFU << 4)
#define USART1_TX_CRH_VALUE (0xBU << 4)
#define USART1_RX_CRH_MASK  (0xFU << 8)
#define USART1_RX_CRH_VALUE (0x4U << 8)

/*---------------------------- SysTick 1ms 时基 --------------------------*/
static volatile uint32_t g_ms = 0U;

/**
 * @brief  SysTick 中断服务函数：每 1ms 自增一次
 */
void SysTick_Handler(void)
{
    g_ms++;
}

/**
 * @brief  用 SysTick 建立 1ms 系统时基
 */
static void SysTick_Init(void)
{
    /* SystemCoreClock/1000：72MHz -> 72000，即 1ms 一次中断；
     * SysTick_Config() 内部已使能 SysTick 中断并设为最低优先级，
     * 不会打断串口接收。 */
    if (SysTick_Config(SystemCoreClock / 1000U) != 0U)
    {
        while (1)   /* 装载值非法，停在这里以便调试 */
        {
        }
    }
}

/**
 * @brief  基于 SysTick 时基的毫秒延时（替代原空循环延时）
 */
static void Delay_ms(uint32_t ms)
{
    uint32_t start = g_ms;
    while ((uint32_t)(g_ms - start) < ms)
    {
    }
}

/*---------------------------- USART1 ------------------------------------*/
/**
 * @brief  取 APB2 实际时钟（USART1 挂在 APB2）
 */
static uint32_t USART1_GetPCLK2Freq(void)
{
    /* RCC_CFGR.PPRE2[2:0]：000~011 = /1，100=/2，101=/4，110=/8，111=/16 */
    static const uint8_t div_tab[8] = { 1U, 1U, 1U, 1U, 2U, 4U, 8U, 16U };
    uint32_t ppre2 = (RCC->CFGR & RCC_CFGR_PPRE2) >> 11;

    return SystemCoreClock / div_tab[ppre2];
}

/**
 * @brief  USART1 初始化：PA9(TX)/PA10(RX)，115200-8-N-1，接收中断
 */
static void USART1_Init(void)
{
    uint32_t pclk2;

    /* 1. 打开 GPIOA 与 USART1 时钟（均在 APB2） */
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_USART1EN;

    /* 2. PA9=复用推挽输出(TX)，PA10=浮空输入(RX)
     *    仅改 CRH 中 PA9/PA10 对应位，不影响 PA8(BEEP) */
    GPIOA->CRH &= ~(USART1_TX_CRH_MASK | USART1_RX_CRH_MASK);
    GPIOA->CRH |=  (USART1_TX_CRH_VALUE | USART1_RX_CRH_VALUE);

    /* 3. 波特率：BRR = round(PCLK2 / baud)，低 4 位为小数部分 */
    pclk2 = USART1_GetPCLK2Freq();
    USART1->BRR = (uint16_t)((pclk2 + ECHO_BAUD / 2U) / ECHO_BAUD);

    /* 4. 8 数据位 / 1 停止位 / 无校验 / 无流控 */
    USART1->CR1 = 0U;
    USART1->CR2 = 0U;
    USART1->CR3 = 0U;
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;

    /* 5. NVIC 使能 USART1 中断 */
    NVIC_SetPriority(USART1_IRQn, 1U);
    NVIC_EnableIRQ(USART1_IRQn);
}

/**
 * @brief  发送单字节（等待发送寄存器空）
 */
static void USART1_SendByte(uint8_t byte)
{
    while ((USART1->SR & USART_SR_TXE) == 0U)
    {
    }
    USART1->DR = byte;
}

/* 串口接收：暂存最近收到的字符 */
static volatile char    g_rx_char = 0;
static volatile uint8_t g_rx_flag = 0U;

/**
 * @brief  USART1 中断服务函数：接收字符并标记待处理
 */
void USART1_IRQHandler(void)
{
    if ((USART1->SR & USART_SR_RXNE) != 0U)
    {
        g_rx_char = (char)USART1->DR;   /* 读 DR 自动清 RXNE */
        g_rx_flag = 1U;
    }

    if ((USART1->SR & USART_SR_ORE) != 0U)
    {
        (void)USART1->DR;               /* 先读 SR 再读 DR 清除溢出标志 ORE */
    }
}

/*---------------------------- GPIO --------------------------------------*/
/**
 * @brief  初始化 LED(PB5) 与蜂鸣器(PA8) 为推挽输出，默认全关
 */
static void GPIO_Config(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(LED_CLK | BEEP_CLK, ENABLE);

    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;

    gpio.GPIO_Pin = LED_PIN;
    GPIO_Init(LED_PORT, &gpio);

    gpio.GPIO_Pin = BEEP_PIN;
    GPIO_Init(BEEP_PORT, &gpio);

    LED_OFF();
    BEEP_OFF();
}

/*---------------------------- 命令解析 ----------------------------------*/
/**
 * @brief  根据串口字符执行动作
 *         '1'灯亮 '2'灯灭 '3'蜂鸣器响 '4'蜂鸣器灭 '0'全灭
 */
static void Command_Execute(char cmd)
{
    switch (cmd)
    {
        case '1': LED_ON();   break;   /* 灯亮 */
        case '2': LED_OFF();  break;   /* 灯灭 */
        case '3': BEEP_ON();  break;   /* 蜂鸣器响 */
        case '4': BEEP_OFF(); break;   /* 蜂鸣器灭 */
        case '0':                      /* 全灭 */
            LED_OFF();
            BEEP_OFF();
            break;
        default:
            break;                     /* 其他字符忽略 */
    }
}

/*---------------------------- main --------------------------------------*/
int main(void)
{
    GPIO_Config();
    SysTick_Init();     /* SysTick 1ms 时基，替代原空循环时钟 */
    USART1_Init();

    /* 上电用 SysTick 精确延时闪一下灯，表明时基工作正常（不需要可删除） */
    LED_ON();
    Delay_ms(200U);
    LED_OFF();

    while (1)
    {
        if (g_rx_flag != 0U)
        {
            char cmd = g_rx_char;
            g_rx_flag = 0U;
            Command_Execute(cmd);
            USART1_SendByte((uint8_t)cmd);   /* 回显收到的命令，便于确认 */
        }
    }
}
