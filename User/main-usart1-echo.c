/**
 * 野火「指南者」STM32F103VET6 —— USART1 串口 Echo（char 接收版）
 * PA9=TX, PA10=RX（经 CH340G 接 USB 转串口），115200-8-N-1，接收中断回环
 *
 * 依据原理图：USART1_TX->PA9，USART1_RX->PA10，无需重映射。
 * 接收变量使用 char 类型；发送仍按 uint8_t 字节处理。
 *
 * 回送规则：每收到 ECHO_GROUP_SIZE 个字符，只回送其中最后一个，
 *          其余丢弃；随后计数清零，开始下一组。
 */

#include "stm32f10x.h"

#define ECHO_BAUD           115200U
#define ECHO_SEND_BANNER    1
#define ECHO_GROUP_SIZE     3U       /* 每 3 个字符只回送最后一个 */

#define USART1_TX_CRH_MASK  (0xFU << 4)
#define USART1_TX_CRH_VALUE (0xBU << 4)
#define USART1_RX_CRH_MASK  (0xFU << 8)
#define USART1_RX_CRH_VALUE (0x4U << 8)

static uint32_t USART1_GetPCLK2Freq(void)
{
    static const uint8_t div_tab[8] = { 1U, 1U, 1U, 1U, 2U, 4U, 8U, 16U };
    uint32_t ppre2 = (RCC->CFGR & RCC_CFGR_PPRE2) >> 11;
    return SystemCoreClock / div_tab[ppre2];
}

static void USART1_Echo_Init(void)
{
    uint32_t pclk2;

    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_USART1EN;

    GPIOA->CRH &= ~(USART1_TX_CRH_MASK | USART1_RX_CRH_MASK);
    GPIOA->CRH |=  (USART1_TX_CRH_VALUE | USART1_RX_CRH_VALUE);

    pclk2 = USART1_GetPCLK2Freq();
    USART1->BRR = (uint16_t)((pclk2 + ECHO_BAUD / 2U) / ECHO_BAUD);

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

void USART1_IRQHandler(void)
{
    char rx_data;                              /* 接收变量为 char */
    static uint8_t rx_count = 0U;              /* 本组已收到的字符数 */

    if ((USART1->SR & USART_SR_RXNE) != 0U)
    {
        rx_data = (char)USART1->DR;            /* 按 char 读取 */

        rx_count++;
        if (rx_count >= ECHO_GROUP_SIZE)       /* 收满一组 */
        {
            USART1_SendByte((uint8_t)rx_data); /* 只回送最后一个字符 */
            rx_count = 0U;                     /* 清零，开始下一组 */
        }
    }

    if ((USART1->SR & USART_SR_ORE) != 0U)
    {
        (void)USART1->DR;                      /* 读 SR 后读 DR 清除 ORE */
    }
}

int main(void)
{
    USART1_Echo_Init();

#if ECHO_SEND_BANNER
    USART1_SendString("USART1 Echo ready (send 3 chars, get the last)\r\n");
#endif

    while (1)
    {
    }
}
