/**
 * 野火「指南者」STM32F103VET6 —— 综合例程（保留 task5 + 按键控制）
 *
 * 依据原理图 野火_指南者原理图_2020-05-06.pdf：
 *   USART1_TX -> PA9，USART1_RX -> PA10（经 CH340G 接 USB 转串口），无需重映射。
 *   KEY1 -> PA0（按键另一端接 3V3、4.7K 下拉，按下为高电平）-> EXTI0 上升沿
 *   KEY2 -> PC13（按键另一端接 3V3、4.7K 下拉，按下为高电平）-> EXTI13 上升沿
 *   LED_R -> PB5（共阳极，低电平点亮）
 *   BEEP  -> PA8（高电平响）
 *
 * 功能：
 *   task5（保留）：USART1 char 型接收，无论一次输入多少个字符，都只回送最后收到的那一个
 *                 （如输入 123 -> 回送 3，输入 123456 -> 回送 6），上电不发送任何提示字符串。
 *                 实现：中断里暂存最后字符，输入静默 30ms 后再回送，确保整串收完才显示最后一位。
 *   KEY1：按一下翻转红灯（亮/灭交替）。
 *   KEY2：按一下翻转蜂鸣器（响/不响交替）。
 *   进入按键中断后延时 20ms 再次确认引脚为高电平，作为软件消抖。
 *
 * 说明：本文件为新增文件，未改动 User 目录下其他已有文件。
 *       中断服务函数写在文件内（本工程 stm32f10x_it.c 未参与编译）。
 *       USART1 部分仅依赖 stm32f10x.h；按键部分使用标准外设库的 GPIO/EXTI/NVIC。
 *       加入工程后，请将原 main.c / main-k1k2.c 从编译中移除，避免 main 重复定义。
 */

#include "stm32f10x.h"

/*---------------------------- task5: USART1 echo ----------------------------*/
#define ECHO_BAUD           115200U
#define ECHO_SEND_BANNER    0   /* 关闭上电提示，串口只回送最后一位 */

/* 输入静默判定：连续这么多个 1ms 节拍没有新字符，就认为整串输入结束 */
#define ECHO_IDLE_MS        30U
/* 主循环里的粗略 1ms 节拍（与按键消抖复用 SystemCoreClock） */
#define TICK_1MS_LOOP       (SystemCoreClock / 5000U)

/* GPIOA->CRH 每引脚 4 位：PA9=复用推挽输出(CNF=10,MODE=11)->0xB0；
 *                       PA10=浮空输入(CNF=01,MODE=00)->0x400 */
#define USART1_TX_CRH_MASK  (0xFU << 4)
#define USART1_TX_CRH_VALUE (0xBU << 4)
#define USART1_RX_CRH_MASK  (0xFU << 8)
#define USART1_RX_CRH_VALUE (0x4U << 8)

/*---------------------------- KEY / LED / BEEP ------------------------------*/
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

static volatile uint8_t led_state = 0;    /* 0 = 灭, 1 = 亮 */
static volatile uint8_t beep_state = 0;   /* 0 = 不响, 1 = 响 */

/* 粗略毫秒延时（仅用于中断消抖） */
static void Delay_ms(uint32_t ms)
{
    uint32_t i;
    while (ms--)
    {
        i = SystemCoreClock / 5000;   /* 72MHz 下约 1ms */
        while (i--)
        {
            __NOP();
        }
    }
}

/* GPIO / EXTI / NVIC 初始化：KEY1 翻转 LED，KEY2 翻转 BEEP */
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

    /* LED_R: PB5 推挽输出，初始高电平使灯灭 */
    GPIO_InitStructure.GPIO_Pin = LED_R_PIN;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_Init(LED_PORT, &GPIO_InitStructure);
    LED_R_OFF();

    /* BEEP: PA8 推挽输出，初始低电平使蜂鸣器不响 */
    GPIO_InitStructure.GPIO_Pin = BEEP_PIN;
    GPIO_Init(BEEP_PORT, &GPIO_InitStructure);
    BEEP_OFF();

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

/*----------------------------------------------------------------------------*/
/* 取 APB2 实际时钟（USART1 挂在 APB2）                                        */
/*----------------------------------------------------------------------------*/
static uint32_t USART1_GetPCLK2Freq(void)
{
    /* RCC_CFGR.PPRE2[2:0]：000~011 = /1，100=/2，101=/4，110=/8，111=/16 */
    static const uint8_t div_tab[8] = { 1U, 1U, 1U, 1U, 2U, 4U, 8U, 16U };
    uint32_t ppre2 = (RCC->CFGR & RCC_CFGR_PPRE2) >> 11;

    return SystemCoreClock / div_tab[ppre2];
}

/*----------------------------------------------------------------------------*/
/* USART1 初始化：PA9(TX)/PA10(RX)，115200-8-N-1，使能接收中断                 */
/*----------------------------------------------------------------------------*/
static void USART1_Echo_Init(void)
{
    uint32_t pclk2;

    /* 1. 打开 GPIOA 与 USART1 时钟（均在 APB2） */
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_USART1EN;

    /* 2. PA9 = 复用推挽输出(TX)，PA10 = 浮空输入(RX)
     *    只改 CRH 中 PA9/PA10 对应的位，不影响 PA8(BEEP) */
    GPIOA->CRH &= ~(USART1_TX_CRH_MASK | USART1_RX_CRH_MASK);
    GPIOA->CRH |=  (USART1_TX_CRH_VALUE | USART1_RX_CRH_VALUE);

    /* 3. 波特率：BRR = round(PCLK2 / baud)，低 4 位为小数部分 */
    pclk2 = USART1_GetPCLK2Freq();
    USART1->BRR = (uint16_t)((pclk2 + ECHO_BAUD / 2U) / ECHO_BAUD);

    /* 4. 8 数据位 / 1 停止位 / 无校验 / 无流控：CR2、CR3 保持默认 0 */
    USART1->CR1 = 0U;
    USART1->CR2 = 0U;
    USART1->CR3 = 0U;
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;

    /* 5. NVIC 使能 USART1 中断 */
    NVIC_SetPriority(USART1_IRQn, 1U);
    NVIC_EnableIRQ(USART1_IRQn);
}

/*----------------------------------------------------------------------------*/
/* 发送单字节（等待发送寄存器空）                                              */
/*----------------------------------------------------------------------------*/
static void USART1_SendByte(uint8_t byte)
{
    while ((USART1->SR & USART_SR_TXE) == 0U)
    {
    }
    USART1->DR = byte;
}

#if ECHO_SEND_BANNER
/*----------------------------------------------------------------------------*/
/* 发送字符串（以 '\0' 结束）—— 仅在需要上电提示时编译                        */
/*----------------------------------------------------------------------------*/
static void USART1_SendString(const char *str)
{
    while (*str != '\0')
    {
        USART1_SendByte((uint8_t)*str++);
    }
}
#endif

/* 串口接收共享状态（中断写、主循环读）：暂存最后一个字符 + 静默计数 */
static volatile char    g_last_char  = 0;     /* 最近收到的一个字符 */
static volatile uint8_t g_rx_pending = 0U;    /* 1 = 有未回送的字符 */
static volatile uint16_t g_idle_ms   = 0U;    /* 距上次接收已静默的毫秒数 */

/*----------------------------------------------------------------------------*/
/* USART1 中断服务函数：按 char 接收，只暂存最后一个字符，不立即回送           */
/*----------------------------------------------------------------------------*/
void USART1_IRQHandler(void)
{
    if ((USART1->SR & USART_SR_RXNE) != 0U)
    {
        g_last_char  = (char)USART1->DR;       /* 按 char 读取，读 DR 自动清 RXNE */
        g_rx_pending = 1U;                     /* 标记有字符待回送 */
        g_idle_ms    = 0U;                     /* 重置静默计数：又来新字符了 */
    }

    if ((USART1->SR & USART_SR_ORE) != 0U)
    {
        (void)USART1->DR;                      /* 读 SR 后读 DR 清除溢出标志 ORE */
    }
}

/*----------------------------------------------------------------------------*/
/* K1: PA0 -> EXTI0：翻转 LED_R                                                */
/*----------------------------------------------------------------------------*/
void EXTI0_IRQHandler(void)
{
    if (EXTI_GetITStatus(KEY1_EXTI_LINE) != RESET)
    {
        Delay_ms(20);                                   /* 消抖 */
        if (KEY_DOWN(KEY1_PORT, KEY1_PIN))
        {
            led_state = !led_state;
            if (led_state)
            {
                LED_R_ON();                             /* 低电平点亮 */
            }
            else
            {
                LED_R_OFF();
            }
        }
        EXTI_ClearITPendingBit(KEY1_EXTI_LINE);         /* 清除中断标志 */
    }
}

/*----------------------------------------------------------------------------*/
/* K2: PC13 -> EXTI13（与 EXTI10~15 共用向量）：翻转 BEEP                      */
/*----------------------------------------------------------------------------*/
void EXTI15_10_IRQHandler(void)
{
    if (EXTI_GetITStatus(KEY2_EXTI_LINE) != RESET)
    {
        Delay_ms(20);
        if (KEY_DOWN(KEY2_PORT, KEY2_PIN))
        {
            beep_state = !beep_state;
            if (beep_state)
            {
                BEEP_ON();                              /* 高电平响 */
            }
            else
            {
                BEEP_OFF();
            }
        }
        EXTI_ClearITPendingBit(KEY2_EXTI_LINE);
    }
}

/*----------------------------------------------------------------------------*/
/* main                                                                       */
/*----------------------------------------------------------------------------*/
int main(void)
{
    KEY_EXTI_Config();      /* KEY1 -> LED，KEY2 -> BEEP */
    USART1_Echo_Init();     /* task5：USART1 char echo，只回送最后一个字符 */

#if ECHO_SEND_BANNER
    USART1_SendString("USART1 Echo: input chars -> get the last one\r\n");
#endif

    /* 按键控制在中断中完成；串口回送在主循环：整串输入静默后回送最后一位 */
    while (1)
    {
        if (g_rx_pending != 0U)
        {
            /* 用 1ms 节拍累加静默时间；期间若来了新字符，中断会把计数清零 */
            volatile uint32_t i;
            i = TICK_1MS_LOOP;
            while (i--)
            {
                __NOP();
            }
            g_idle_ms++;

            if (g_idle_ms >= ECHO_IDLE_MS)     /* 静默够久，视为整串输入结束 */
            {
                g_rx_pending = 0U;
                USART1_SendByte((uint8_t)g_last_char);  /* 只回送最后一个字符 */
                g_idle_ms = 0U;
            }
        }
        else
        {
            g_idle_ms = 0U;
        }
    }
}
