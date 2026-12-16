/**
 * 野火「指南者」STM32F103VET6 —— DHT11 温湿度采集 + USART1 上报上位机（main.c 模板）
 *
 * 功能：
 *   通过单总线读取 DHT11 的湿度、温度，校验通过后经 USART1 以文本形式
 *   发送到上位机串口助手，每 2 秒上报一次。
 *   上报格式：DHT11 Humidity:52.1 %RH Temperature:24.12 C\r\n
 *
 * 硬件连接（野火指南者板载 DHT11 接口，数据线固定为 PE6）：
 *   DHT11 VCC -> 板载 3.3V/5V
 *   DHT11 GND -> GND
 *   DHT11 SDA(数据) -> PE6（指南者板载接口固定引脚；若外接模块接别处，
 *                     只需改下面 DHT11_GPIO_PORT / DHT11_GPIO_PIN / DHT11_GPIO_CLK 三个宏）
 *   USART1_TX -> PA9，USART1_RX -> PA10（板载 CH340G USB 转串口，115200-8-N-1）
 *
 * 调试说明：若一直显示 "no response"，多为引脚不对 / 未接传感器 / 供电或地线问题；
 *           若显示 "checksum error" 并打印原始字节，多为时序或接触不良。
 *
 * 依据与约定（与之前模板保持一致）：
 *   - DHT11 通信时序/数据结构依据《DHT11 说明书_奥松电子》2022-12 版：
 *     起始信号拉低 18~30ms；响应低 83us + 高 87us；
 *     40bit = 湿度高8位 + 湿度低8位 + 温度高8位 + 温度低8位 + 校验字节；
 *     校验字节 = 前 4 字节之和；温度低 8 位 Bit7=1 表示负温。
 *   - 时钟：启动文件已调用 SystemInit()，HSE 8MHz -> PLL 72MHz。
 *   - 时基：SysTick 1ms 中断，Delay_ms 基于 g_ms；DHT11 位时序用 Delay_us 空循环。
 *   - 寄存器直操作风格（GPIO/USART 直接写 CRH/BRR/BSRR/BRR/BRR），仅依赖 stm32f10x.h。
 *   - 中断服务函数写在本文件内（本工程 stm32f10x_it.c 未参与编译）。
 *
 * 使用：加入工程后，请将原 main.c / main-k1k2.c 等含 main 的文件从编译中移除，
 *       避免 main / SysTick_Handler 重复定义；本文件为新增文件，未改动其他文件。
 */
#include "stm32f10x.h"

/*---------------------------- DHT11 引脚配置 -----------------------------*/
/* 野火指南者板载 DHT11 数据线 = PE6。若接别的引脚，只改下面 3 个宏。 */
#define DHT11_GPIO_PORT      GPIOE
#define DHT11_GPIO_PIN       GPIO_Pin_6
#define DHT11_GPIO_CLK       RCC_APB2Periph_GPIOE

/* 用标准库函数切换方向，避免手算 CRL/CRH 位（PE6 属 CRL）出错 */
#define DHT11_LOW()          GPIO_ResetBits(DHT11_GPIO_PORT, DHT11_GPIO_PIN)
#define DHT11_HIGH()         GPIO_SetBits(DHT11_GPIO_PORT, DHT11_GPIO_PIN)
#define DHT11_READ()         (GPIO_ReadInputDataBit(DHT11_GPIO_PORT, DHT11_GPIO_PIN) == Bit_SET ? 1U : 0U)

/* 通信最小间隔（说明书 TS=2s，上电后至少等 2s 再读） */
#define DHT11_SAMPLE_MS      2000U

/*---------------------------- USART1 配置 --------------------------------*/
#define USART1_BAUD          115200U
/* PA9=复用推挽(CNF=10,MODE=11)->0xB；PA10=浮空输入(CNF=01,MODE=00)->0x4 */
#define USART1_TX_CRH_MASK   (0xFU << 4)
#define USART1_TX_CRH_VALUE  (0xBU << 4)
#define USART1_RX_CRH_MASK   (0xFU << 8)
#define USART1_RX_CRH_VALUE  (0x4U << 8)

/*---------------------------- SysTick 1ms 时基 ---------------------------*/
static volatile uint32_t g_ms = 0U;

/** SysTick 中断服务函数：每 1ms 自增一次 */
void SysTick_Handler(void)
{
    g_ms++;
}

/** 建立 1ms 系统时基 */
static void SysTick_Init(void)
{
    if (SysTick_Config(SystemCoreClock / 1000U) != 0U)
    {
        while (1)   /* 装载值非法，停在此处便于调试 */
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
 * 微秒级精确延时：读 SysTick->VAL 的递减计数值累计时间，精确到 1 个时钟周期。
 * 空循环延时在 -O0 下会严重偏慢（标称 40us 实际可达 60us），导致 DHT11 采样点错位、
 * 读出乱码（checksum error raw 里出现 6F FB / 5F FE 这类随机值）。
 * SysTick 已配置为 1ms 重载中断，VAL 会周期性重载，下面用差值累加处理跨重载点的情况。
 */
static void Delay_us(uint32_t us)
{
    uint32_t ticks = us * (SystemCoreClock / 1000000U);  /* 72MHz -> 72 ticks/us */
    uint32_t last  = SysTick->VAL;
    uint32_t elapsed = 0U;

    while (elapsed < ticks)
    {
        uint32_t now = SysTick->VAL;
        if (now == last)
        {
            continue;                                         /* 两次读数相同：无时间流逝，跳过 */
        }
        if (now < last)
        {
            elapsed += (last - now);                          /* 未跨重载点 */
        }
        else
        {
            elapsed += (SysTick->LOAD - now + last);          /* 跨了重载点 */
        }
        last = now;
    }
}

/*---------------------------- USART1 ------------------------------------*/
/** 取 APB2 实际时钟（USART1 挂在 APB2） */
static uint32_t USART1_GetPCLK2Freq(void)
{
    static const uint8_t div_tab[8] = { 1U, 1U, 1U, 1U, 2U, 4U, 8U, 16U };
    uint32_t ppre2 = (RCC->CFGR & RCC_CFGR_PPRE2) >> 11;
    return SystemCoreClock / div_tab[ppre2];
}

/** USART1 初始化：PA9(TX)/PA10(RX)，115200-8-N-1，仅发送 */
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
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE;   /* 使能 USART、发送，不使能接收中断 */
}

/** 发送单字节（等待发送寄存器空） */
static void USART1_SendByte(uint8_t byte)
{
    while ((USART1->SR & USART_SR_TXE) == 0U)
    {
    }
    USART1->DR = byte;
}

/** 发送字符串（以 '\0' 结束） */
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
    if (v10 >= 1000U)                       /* 三位数整数部分（如 100.x） */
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

/** 发送 1 字节为两位十六进制（调试用） */
static void USART1_SendHex(uint8_t v)
{
    static const char hex[] = "0123456789ABCDEF";
    USART1_SendByte((uint8_t)hex[(v >> 4) & 0x0FU]);
    USART1_SendByte((uint8_t)hex[v & 0x0FU]);
}

/*---------------------------- DHT11 -------------------------------------*/
/** 切换 DHT11 数据脚方向：output=1 推挽输出，output=0 上拉输入 */
static void DHT11_SetDir(uint8_t output)
{
    GPIO_InitTypeDef gpio;

    gpio.GPIO_Pin  = DHT11_GPIO_PIN;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Mode = (output != 0U) ? GPIO_Mode_Out_PP : GPIO_Mode_IPU;
    GPIO_Init(DHT11_GPIO_PORT, &gpio);
}

/** DHT11 数据脚初始化：推挽输出高，空闲时由上拉保持高电平 */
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

    /* 1. 主机拉低总线 18~30ms */
    DHT11_SetDir(1U);
    DHT11_LOW();
    Delay_ms(20U);

    /* 2. 释放总线：切上拉输入，由上拉把总线拉高 */
    DHT11_HIGH();
    DHT11_SetDir(0U);

    /* 3. 等待 DHT11 应答低电平（约 83us）。纯轮询，不加固定延时，避免错过应答窗口 */
    t = 0U;
    while (DHT11_READ() != 0U)
    {
        if (++t > 1000U) { return 1U; }   /* 一直为高：传感器未应答/未接/引脚错 */
        Delay_us(1U);
    }
    /* 4. 等待应答低结束、变高（应答高电平开始，约 87us） */
    t = 0U;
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
        /* 每位先有约 54us 低电平：等待低电平结束（变高） */
        t = 0U;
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

/**
 * 完整读取一帧并校验
 * @param buf 输出 5 字节：湿度整数/湿度小数/温度整数/温度符号+小数/校验
 * @return 0=成功, 1=无应答, 2=校验失败
 */
static uint8_t DHT11_ReadData(uint8_t buf[5])
{
    uint8_t i;
    uint8_t sum;

    if (DHT11_Start() != 0U)
    {
        return 1U;
    }
    for (i = 0U; i < 5U; i++)
    {
        buf[i] = DHT11_ReadByte();
    }
    sum = (uint8_t)(buf[0] + buf[1] + buf[2] + buf[3]);
    if (sum != buf[4])
    {
        return 2U;
    }
    return 0U;
}

/*---------------------------- main --------------------------------------*/
int main(void)
{
    uint8_t buf[5];
    uint8_t ret;
    uint16_t hum_x10;    /* 湿度 x10：整数*10 + 小数 */
    uint16_t temp_x100;  /* 温度 x100：整数*100 + 小数(低7位) */

    SysTick_Init();       /* 1ms 时基 */
    DHT11_GPIO_Init();
    USART1_Init();        /* PA9/PA10, 115200-8-N-1 */

    Delay_ms(DHT11_SAMPLE_MS);   /* 上电后等待传感器稳定（说明书要求 >=2s） */

    USART1_SendString("DHT11 + USART1 ready\r\n");

    while (1)
    {
        ret = DHT11_ReadData(buf);
        if (ret == 0U)
        {
            /* 湿度 = 整数.小数（1位小数）：34H,01H -> 52.1 %RH */
            hum_x10 = (uint16_t)(buf[0] * 10U + buf[1]);

            USART1_SendString("DHT11 Humidity:");
            USART1_SendFixed1(hum_x10);
            USART1_SendString(" %RH Temperature:");

            /* 温度低 8 位 Bit7=1 表示负温，低 7 位为小数（2位）：18H,8CH -> -24.12 C */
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
            /* 校验失败：打印收到的 5 个原始字节，便于判断接触/时序问题 */
            uint8_t i;
            USART1_SendString("DHT11 checksum error raw:");
            for (i = 0U; i < 5U; i++)
            {
                USART1_SendHex(buf[i]);
                USART1_SendByte(' ');
            }
            USART1_SendString("\r\n");
        }

        Delay_ms(DHT11_SAMPLE_MS);   /* 两次通信间隔 >=2s */
    }
}
