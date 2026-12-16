/**
 * 野火「指南者」STM32F103VET6 —— 串口命令控制 + DHT11 温湿度上报（main.c 模板）
 *
 * 本文件以 main-systick-cmd.c（SysTick 1ms 时基 + USART1 串口命令）为基础，
 * 叠加 DHT11 温湿度采集与上报功能。原 main-systick-cmd.hex 保持不变，本文件为新增。
 *
 * 功能：
 *   1) 串口命令（115200-8-N-1），收到后回显该字符：
 *        '1' 灯亮   '2' 灯灭   '3' 蜂鸣器响   '4' 蜂鸣器灭   '0' 全灭
 *   2) 每 2 秒通过 USART1 上报一次温湿度：
 *        DHT11 Humidity:52.1 %RH Temperature:24.12 C\r\n
 *      校验失败会打印 5 个原始字节：checksum error raw:XX XX XX XX XX\r\n
 *
 * 硬件连接（野火指南者）：
 *   USART1_TX -> PA9，USART1_RX -> PA10（板载 CH340G USB 转串口，115200-8-N-1）
 *   LED_R     -> PB5，共阳极，输出低电平点亮
 *   BEEP      -> PA8，输出高电平蜂鸣器响
 *   DHT11 SDA -> PE6（指南者板载 DHT11 接口固定引脚），VCC 3.3V/5V，GND 共地
 *
 * 依据与约定（与之前模板一致）：
 *   - DHT11 时序/数据结构依据《DHT11 说明书_奥松电子》2022-12 版：
 *     起始信号拉低 18~30ms；响应低 83us + 高 87us；40bit = 湿度整数/湿度小数/
 *     温度整数/温度符号+小数/校验；校验=前4字节和；温度 Bit7=1 表示负温。
 *   - 时钟：SystemInit() HSE 8MHz -> PLL 72MHz。
 *   - 时基：SysTick 1ms 中断，g_ms；Delay_ms 基于 g_ms，Delay_us 基于 SysTick->VAL 精确计数。
 *   - 中断服务函数写在本文件内（本工程 stm32f10x_it.c 未参与编译）。
 *
 * 使用：加入工程后，请将原 main.c / main-systick-cmd.c 等含 main 的文件从编译中移除，
 *       避免 main / SysTick_Handler / USART1_IRQHandler 重复定义。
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

/* 野火指南者板载 DHT11 数据线 = PE6；若外接模块接别处，改下面 3 个宏 */
#define DHT11_GPIO_PORT    GPIOE
#define DHT11_GPIO_PIN     GPIO_Pin_6
#define DHT11_GPIO_CLK     RCC_APB2Periph_GPIOE

#define DHT11_SAMPLE_MS    2000U               /* 通信间隔 >=2s（说明书 TS） */

#define USART1_BAUD        115200U
/* PA9=复用推挽(CNF=10,MODE=11)->0xB；PA10=浮空输入(CNF=01,MODE=00)->0x4 */
#define USART1_TX_CRH_MASK  (0xFU << 4)
#define USART1_TX_CRH_VALUE (0xBU << 4)
#define USART1_RX_CRH_MASK  (0xFU << 8)
#define USART1_RX_CRH_VALUE (0x4U << 8)

/*---------------------------- SysTick 1ms 时基 ---------------------------*/
static volatile uint32_t g_ms = 0U;

void SysTick_Handler(void)
{
    g_ms++;
}

static void SysTick_Init(void)
{
    if (SysTick_Config(SystemCoreClock / 1000U) != 0U)
    {
        while (1)
        {
        }
    }
}

/** 毫秒延时（基于 SysTick 时基） */
static void Delay_ms(uint32_t ms)
{
    uint32_t start = g_ms;
    while ((uint32_t)(g_ms - start) < ms)
    {
    }
}

/**
 * 微秒级精确延时：读 SysTick->VAL 递减计数值累计，精确到 1 个时钟周期。
 * 空循环在 -O0 下偏慢会导致 DHT11 采样点错位（读出乱码），故不用空循环。
 */
static void Delay_us(uint32_t us)
{
    uint32_t ticks = us * (SystemCoreClock / 1000000U);
    uint32_t last  = SysTick->VAL;
    uint32_t elapsed = 0U;

    while (elapsed < ticks)
    {
        uint32_t now = SysTick->VAL;
        if (now == last) { continue; }
        if (now < last)
        {
            elapsed += (last - now);
        }
        else
        {
            elapsed += (SysTick->LOAD - now + last);
        }
        last = now;
    }
}

/*---------------------------- USART1 ------------------------------------*/
static uint32_t USART1_GetPCLK2Freq(void)
{
    static const uint8_t div_tab[8] = { 1U, 1U, 1U, 1U, 2U, 4U, 8U, 16U };
    uint32_t ppre2 = (RCC->CFGR & RCC_CFGR_PPRE2) >> 11;
    return SystemCoreClock / div_tab[ppre2];
}

/** USART1 初始化：PA9(TX)/PA10(RX)，115200-8-N-1，使能接收中断 */
static void USART1_Init(void)
{
    uint32_t pclk2;

    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_USART1EN;

    GPIOA->CRH &= ~(USART1_TX_CRH_MASK | USART1_RX_CRH_MASK);
    GPIOA->CRH |=  (USART1_TX_CRH_VALUE | USART1_RX_CRH_VALUE);

    pclk2 = USART1_GetPCLK2Freq();
    USART1->BRR = (uint16_t)((pclk2 + USART1_BAUD / 2U) / USART1_BAUD);

    USART1->CR1 = 0U;
    USART1->CR2 = 0U;
    USART1->CR3 = 0U;
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;

    NVIC_SetPriority(USART1_IRQn, 1U);
    NVIC_EnableIRQ(USART1_IRQn);
}

static void USART1_SendByte(uint8_t byte)
{
    while ((USART1->SR & USART_SR_TXE) == 0U)
    {
    }
    USART1->DR = byte;
}

static void USART1_SendString(const char *str)
{
    while (*str != '\0')
    {
        USART1_SendByte((uint8_t)*str++);
    }
}

/** 发送放大 10 倍的无符号定点数（1 位小数），如 521 -> "52.1"（湿度） */
static void USART1_SendFixed1(uint16_t v10)
{
    if (v10 >= 1000U)
    {
        USART1_SendByte((uint8_t)('0' + (v10 / 1000U) % 10U));
    }
    USART1_SendByte((uint8_t)('0' + (v10 / 100U) % 10U));
    USART1_SendByte((uint8_t)('0' + (v10 / 10U) % 10U));
    USART1_SendByte('.');
    USART1_SendByte((uint8_t)('0' + (v10 % 10U)));
}

/** 发送放大 100 倍的无符号定点数（2 位小数），如 2412 -> "24.12"（温度） */
static void USART1_SendFixed2(uint16_t v100)
{
    USART1_SendByte((uint8_t)('0' + (v100 / 1000U) % 10U));
    USART1_SendByte((uint8_t)('0' + (v100 / 100U) % 10U));
    USART1_SendByte('.');
    USART1_SendByte((uint8_t)('0' + (v100 / 10U) % 10U));
    USART1_SendByte((uint8_t)('0' + (v100 % 10U)));
}

static void USART1_SendHex(uint8_t v)
{
    static const char hex[] = "0123456789ABCDEF";
    USART1_SendByte((uint8_t)hex[(v >> 4) & 0x0FU]);
    USART1_SendByte((uint8_t)hex[v & 0x0FU]);
}

/* 串口接收：暂存最近收到的命令字符 */
static volatile char    g_rx_char = 0;
static volatile uint8_t g_rx_flag = 0U;

void USART1_IRQHandler(void)
{
    if ((USART1->SR & USART_SR_RXNE) != 0U)
    {
        g_rx_char = (char)USART1->DR;   /* 读 DR 自动清 RXNE */
        g_rx_flag = 1U;
    }
    if ((USART1->SR & USART_SR_ORE) != 0U)
    {
        (void)USART1->DR;               /* 先读 SR 再读 DR 清溢出 */
    }
}

/*---------------------------- GPIO --------------------------------------*/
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
/** '1'灯亮 '2'灯灭 '3'响 '4'停 '0'全灭 */
static void Command_Execute(char cmd)
{
    switch (cmd)
    {
        case '1': LED_ON();   break;
        case '2': LED_OFF();  break;
        case '3': BEEP_ON();  break;
        case '4': BEEP_OFF(); break;
        case '0':
            LED_OFF();
            BEEP_OFF();
            break;
        default:
            break;
    }
}

/*---------------------------- DHT11 -------------------------------------*/
#define DHT11_LOW()          GPIO_ResetBits(DHT11_GPIO_PORT, DHT11_GPIO_PIN)
#define DHT11_HIGH()         GPIO_SetBits(DHT11_GPIO_PORT, DHT11_GPIO_PIN)
#define DHT11_READ()         (GPIO_ReadInputDataBit(DHT11_GPIO_PORT, DHT11_GPIO_PIN) == Bit_SET ? 1U : 0U)

/** 切换 DHT11 数据脚方向：output=1 推挽输出，output=0 上拉输入 */
static void DHT11_SetDir(uint8_t output)
{
    GPIO_InitTypeDef gpio;
    gpio.GPIO_Pin   = DHT11_GPIO_PIN;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Mode  = (output != 0U) ? GPIO_Mode_Out_PP : GPIO_Mode_IPU;
    GPIO_Init(DHT11_GPIO_PORT, &gpio);
}

static void DHT11_GPIO_Init(void)
{
    RCC_APB2PeriphClockCmd(DHT11_GPIO_CLK, ENABLE);
    DHT11_SetDir(1U);
    DHT11_HIGH();
}

/** 发送起始信号并检测应答：0=成功，1=无应答 */
static uint8_t DHT11_Start(void)
{
    uint16_t t;

    DHT11_SetDir(1U);
    DHT11_LOW();
    Delay_ms(20U);              /* 主机拉低 18~30ms */

    DHT11_HIGH();               /* 释放总线 */
    DHT11_SetDir(0U);           /* 切上拉输入 */

    t = 0U;                     /* 等待应答低电平（约 83us） */
    while (DHT11_READ() != 0U)
    {
        if (++t > 1000U) { return 1U; }
        Delay_us(1U);
    }
    t = 0U;                     /* 等待应答低结束、变高（应答高电平开始，约 87us） */
    while (DHT11_READ() == 0U)
    {
        if (++t > 1000U) { return 1U; }
        Delay_us(1U);
    }
    /* 关键修复：必须再等应答高电平结束（变低），否则 ReadByte 会把剩余应答高
       误当成第一个数据位，导致湿度整数最高位恒为 1（读出 128+% 的假湿度）。 */
    t = 0U;                     /* 等待应答高结束、变低（第一位数据低电平开始） */
    while (DHT11_READ() != 0U)
    {
        if (++t > 1000U) { return 1U; }
        Delay_us(1U);
    }
    return 0U;
}

/**
 * 读取一个字节（8bit，高位先到）—— 测量高电平宽度法。
 *   每位起始为约 54us 低电平，随后拉高：数据"0"高约 26us，数据"1"高约 70us。
 *   测量高电平持续时间，>=50us 判"1"，否则判"0"。相比单点采样更抗时序偏差。
 */
static uint16_t DHT11_MeasureHigh_us(void)
{
    uint32_t last = SysTick->VAL;
    uint32_t elapsed = 0U;
    const uint32_t ticks_per_us = SystemCoreClock / 1000000U;

    while (DHT11_READ() != 0U)          /* 高电平期间累计时钟周期 */
    {
        uint32_t now = SysTick->VAL;
        if (now != last)
        {
            elapsed += (now < last) ? (last - now) : (SysTick->LOAD - now + last);
            last = now;
        }
        if (elapsed > 200U * ticks_per_us) { break; }  /* 超时保护 200us */
    }
    return (uint16_t)(elapsed / ticks_per_us);
}

static uint8_t DHT11_ReadByte(void)
{
    uint8_t i;
    uint8_t byte = 0U;
    uint16_t t;
    uint16_t high_us;

    for (i = 0U; i < 8U; i++)
    {
        t = 0U;                 /* 等待本位低电平结束（变高） */
        while (DHT11_READ() == 0U)
        {
            if (++t > 1000U) { return byte; }
            Delay_us(1U);
        }
        high_us = DHT11_MeasureHigh_us();   /* 测高电平宽度：0≈26us, 1≈70us */
        byte <<= 1;
        if (high_us >= 50U)
        {
            byte |= 0x01U;
        }
    }
    return byte;
}

/** 完整读取一帧并校验：0=成功, 1=无应答, 2=校验失败 */
static uint8_t DHT11_ReadData(uint8_t buf[5])
{
    uint8_t i;
    uint8_t sum;

    if (DHT11_Start() != 0U) { return 1U; }
    for (i = 0U; i < 5U; i++)
    {
        buf[i] = DHT11_ReadByte();
    }
    sum = (uint8_t)(buf[0] + buf[1] + buf[2] + buf[3]);
    if (sum != buf[4]) { return 2U; }
    return 0U;
}

/** 上报一帧温湿度（成功打印数值，失败打印诊断） */
static void DHT11_Report(void)
{
    uint8_t buf[5];
    uint8_t ret;
    uint16_t hum_x10;
    uint16_t temp_x100;

    ret = DHT11_ReadData(buf);
    if (ret == 0U)
    {
        hum_x10 = (uint16_t)(buf[0] * 10U + buf[1]);
        USART1_SendString("DHT11 Humidity:");
        USART1_SendFixed1(hum_x10);
        USART1_SendString(" %RH Temperature:");

        /* 温度低字节 bit7=符号，低 7 位即两位小数（8CH->12 -> .12），按说明书 2 位小数显示 */
        temp_x100 = (uint16_t)(buf[2] * 100U + (buf[3] & 0x7FU));
        if ((buf[3] & 0x80U) != 0U)
        {
            USART1_SendByte('-');
        }
        USART1_SendFixed2(temp_x100);
        USART1_SendString(" C\r\n");
    }
    else if (ret == 1U)
    {
        USART1_SendString("DHT11 no response\r\n");
    }
    else
    {
        uint8_t i;
        USART1_SendString("DHT11 checksum error raw:");
        for (i = 0U; i < 5U; i++)
        {
            USART1_SendHex(buf[i]);
            USART1_SendByte(' ');
        }
        USART1_SendString("\r\n");
    }
}

/*---------------------------- main --------------------------------------*/
int main(void)
{
    uint32_t last_report;

    GPIO_Config();
    SysTick_Init();       /* SysTick 1ms 时基 */
    USART1_Init();        /* PA9/PA10, 115200-8-N-1, 接收中断 */
    DHT11_GPIO_Init();

    Delay_ms(DHT11_SAMPLE_MS);   /* 上电等待 DHT11 稳定 */

    USART1_SendString("CMD+DHT11 ready\r\n");

    last_report = g_ms;

    while (1)
    {
        /* 1) 串口命令：收到字符立即执行并回显 */
        if (g_rx_flag != 0U)
        {
            char cmd = g_rx_char;
            g_rx_flag = 0U;
            Command_Execute(cmd);
            USART1_SendByte((uint8_t)cmd);   /* 回显，便于确认 */
        }

        /* 2) 每 2 秒上报一次温湿度（非阻塞，不影响命令响应） */
        if ((uint32_t)(g_ms - last_report) >= DHT11_SAMPLE_MS)
        {
            last_report = g_ms;
            DHT11_Report();
        }
    }
}
