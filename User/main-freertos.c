/***********************************************************************************
 * 野火“指南者” STM32F103VET6 —— FreeRTOS 多任务综合程序（单文件 main.c）
 * FreeRTOS Kernel 版本：V11.3.3（对应下载目录中的 FreeRTOS-KernelV11.3.3.zip）
 * 工程类型：STM32F10x 标准外设库（StdPeriph Library），Keil MDK + ARMCC v5(AC5)
 *
 * 本文件把以前生成的四个独立程序合并为一个 FreeRTOS 多任务版本，
 * 并增加一个串口命令行（USART1 115200）用于整机验证：
 *   1) DHT11 温湿度采集：单总线时序，2 秒读取一次，串口 1 打印结果
 *   2) 七色流水灯：板载 RGB 灯按 红→绿→蓝→黄→青→品红→白 循环“流动”
 *   3) 按键控制：KEY1(PA0)、KEY2(PC13)，10ms 周期扫描 + 软件消抖，松手触发
 *   4) 蜂鸣器(PA8)：KEY1 启动/停止 SOS 报警（时序与旧版 SOS main.c 一致），
 *                     KEY2 切换流水灯速度时给出 60ms 提示音
 *   5) 串口命令行任务：收发 USART1，敲命令即可逐项验证以上功能
 *
 * 按键功能分配（如需修改看 TaskKey）：
 *   KEY1 松手：启动/停止蜂鸣器 SOS 循环报警
 *   KEY2 松手：流水灯速度切换 快(200ms)→中(500ms)→慢(1000ms)→暂停 循环
 *
 * 串口命令（换行结束，串口助手需设 115200-8-N-1）：
 *   help              —— 列出全部命令
 *   dht               —— 立刻读一次 DHT11 并打印
 *   led <ms>          —— 设置流水灯步进时间，0=暂停，如 led 200
 *   beep <ms>         —— 蜂鸣器响一声，如 beep 100
 *   sos on / sos off  —— 启动 / 停止 SOS 报警（与 KEY1 等效）
 *   status            —— 打印当前状态（LED 速度 / SOS / 按键电平）
 *   selftest          —— 自动跑一遍：蜂鸣器→流水灯→DHT11
 *
 * 任务划分（优先级数字越大越高）：
 *   AppTaskCreate 优先级1  512字  启动任务：临界区内创建下面 5 个任务后自删
 *   TaskKey       优先级3  192字  按键扫描，把命令发往蜂鸣器队列、通知流水灯任务
 *   TaskDHT11     优先级2  256字  温湿度采集 + printf
 *   TaskSerial    优先级2  256字  串口命令行：收字节、解析命令、执行验证
 *   TaskLED       优先级1  128字  七色流水灯
 *   TaskBeep      优先级1  128字  处理蜂鸣命令队列（提示音 / SOS 循环）
 *
 * 启动方式（野火教程标准写法）：main 里只建 AppTaskCreate 一个任务，
 *   它在 taskENTER_CRITICAL() 临界区里创建其余 5 个任务，再 vTaskDelete 自删，
 *   从而保证所有任务同时开始调度。需在 FreeRTOSConfig.h 使能 INCLUDE_vTaskDelete。
 *
 * 任务间通信（FreeRTOS 对象）：
 *   xQueueBeepCmd —— 命令队列：按键任务/串口任务 → 蜂鸣器任务
 *   xQueueRxBytes —— 字节队列：USART1 接收中断 → 串口命令行任务
 *   任务通知      —— KEY2 / 串口命令 把新的流水灯步进时间直接通知 TaskLED
 *   xMutexPrintf  —— 互斥锁：保证多任务 printf 不互相穿插
 *   xMutexDHT11   —— 互斥锁：周期任务与串口 'dht' 命令不会同时占用单总线
 *
 * ──────────────────────── 工程中需要添加的 FreeRTOS 文件 ────────────────────────
 *   FreeRTOS-KernelV11.3.3/tasks.c
 *   FreeRTOS-KernelV11.3.3/queue.c
 *   FreeRTOS-KernelV11.3.3/list.c
 *   FreeRTOS-KernelV11.3.3/portable/MemMang/heap_4.c
 *   FreeRTOS-KernelV11.3.3/portable/RVDS/ARM_CM3/port.c        ← Keil AC5 用这个
 *   FreeRTOS-KernelV11.3.3/portable/RVDS/ARM_CM3/portmacro.h
 *   本目录的 FreeRTOSConfig.h（必须，内核编译入口）
 *   头文件包含路径加上：FreeRTOS-KernelV11.3.3/include
 *                      FreeRTOS-KernelV11.3.3/portable/RVDS/ARM_CM3
 *   （若用 AC6 编译器，请改用 portable/GCC/ARM_CM3 目录的移植文件）
 *
 * ──────────────────────────────── 注意事项 ────────────────────────────────
 *   1) stm32f10x_it.c 里若已有 SysTick_Handler / PendSV_Handler / SVC_Handler /
 *      USART1_IRQHandler，必须删除那边的同名函数（本文件已给出 FreeRTOS 版和串口中断）。
 *   2) printf 重定向串口 1，Keil 选项 Target 里勾选 “Use MicroLIB”。
 *   3) SysTick 已被 FreeRTOS 内核占用，应用中请勿再自行配置 SysTick。
 *   4) 延时全部使用 vTaskDelay / DWT 微秒忙等（仅 DHT11 时序用），
 *      不要再使用旧版的 SysTick 轮询 Delay_ms。
 *   5) 串口验证：用野火/普通串口助手连板载 USB 转串口，115200-8-N-1，
 *      敲 help 回车列出命令（dht / led / beep / sos / status / selftest）。
 ***********************************************************************************/

#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

/* ================================ 引脚定义 ================================ */
/* 如与实际接线不同，只改这里即可 */

/* 蜂鸣器：PA8，输出高电平响（原理图：PA8→R19(1K)→Q4(S8050)，低电平静音） */
#define BEEP_PORT           GPIOA
#define BEEP_PIN            GPIO_Pin_8
#define BEEP_GPIO_CLK       RCC_APB2Periph_GPIOA
#define BEEP_ON()           GPIO_SetBits(BEEP_PORT, BEEP_PIN)
#define BEEP_OFF()          GPIO_ResetBits(BEEP_PORT, BEEP_PIN)

/* 板载 RGB 七色流水灯：R=PB5 G=PB0 B=PB1，低电平点亮 */
#define LED_R_PORT           GPIOB
#define LED_R_PIN            GPIO_Pin_5
#define LED_G_PORT           GPIOB
#define LED_G_PIN            GPIO_Pin_0
#define LED_B_PORT           GPIOB
#define LED_B_PIN            GPIO_Pin_1
#define LED_GPIO_CLK         RCC_APB2Periph_GPIOB

/* 按键：KEY1=PA0，KEY2=PC13，按下为低电平（输入上拉） */
#define KEY1_PORT            GPIOA
#define KEY1_PIN             GPIO_Pin_0
#define KEY2_PORT            GPIOC
#define KEY2_PIN             GPIO_Pin_13
#define KEY_GPIO_CLK         (RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOC)
#define KEY1_PRESSED()       (GPIO_ReadInputDataBit(KEY1_PORT, KEY1_PIN) == Bit_RESET)
#define KEY2_PRESSED()       (GPIO_ReadInputDataBit(KEY2_PORT, KEY2_PIN) == Bit_RESET)

/* DHT11 单总线数据脚：默认 PB8（按你的实际接线改这三个宏）
 * DHT11 模块接线：VCC→3V3，GND→GND，DATA→PB8 */
#define DHT11_PORT           GPIOB
#define DHT11_PIN            GPIO_Pin_8
#define DHT11_GPIO_CLK       RCC_APB2Periph_GPIOB
#define DHT11_READ()         GPIO_ReadInputDataBit(DHT11_PORT, DHT11_PIN)
#define DHT11_LOW()          GPIO_ResetBits(DHT11_PORT, DHT11_PIN)
#define DHT11_HIGH()         GPIO_SetBits(DHT11_PORT, DHT11_PIN)

/* 串口 1 调试输出：PA9=TX PA10=RX，115200-8-N-1（经板载 CH340 USB 转串口） */

/* ================================ SOS 报警参数（与旧版一致） ================================ */
#define SOS_SHORT_ON_MS      200u   /* S：短响 200ms / 停 200ms × 3 */
#define SOS_SHORT_OFF_MS     200u
#define SOS_LONG_ON_MS       600u   /* O：长响 600ms / 停 200ms × 3 */
#define SOS_GAP_MS           400u   /* 字母之间的停顿 */
#define SOS_REPEAT_MS        1000u  /* 一轮 SOS 结束后的停顿 */

/* ================================ 蜂鸣器命令 ================================ */
#define BEEP_CMD_ONCE        0u     /* 响一声，时长 cmd.on_ms */
#define BEEP_CMD_SOS_ON      1u     /* 启动 SOS 循环报警 */
#define BEEP_CMD_SOS_OFF     2u     /* 停止 SOS 循环报警 */

typedef struct
{
    uint8_t  cmd;      /* BEEP_CMD_xxx */
    uint16_t on_ms;    /* BEEP_CMD_ONCE 时的响铃时长 */
    uint16_t off_ms;   /* 预留 */
} BeepCmd;

/* 流水灯速度档位：快 / 中 / 慢 / 暂停(0 表示停) */
static const uint16_t s_speed_tab[4] = { 200u, 500u, 1000u, 0u };

/* 七色表：{R,G,B}，1=亮。顺序：红 绿 蓝 黄 青 品红 白 */
static const uint8_t s_rgb7[7][3] =
{
    {1u, 0u, 0u},   /* 红 */
    {0u, 1u, 0u},   /* 绿 */
    {0u, 0u, 1u},   /* 蓝 */
    {1u, 1u, 0u},   /* 黄(红+绿) */
    {0u, 1u, 1u},   /* 青(绿+蓝) */
    {1u, 0u, 1u},   /* 品红(红+蓝) */
    {1u, 1u, 1u}    /* 白(红+绿+蓝) */
};

/* ================================ FreeRTOS 对象 ================================ */
static QueueHandle_t     xQueueBeepCmd = NULL;   /* 按键/串口 → 蜂鸣器命令队列 */
static QueueHandle_t     xQueueRxBytes = NULL;  /* USART1 RX 中断 → 串口任务字节队列 */
static SemaphoreHandle_t xMutexPrintf  = NULL;   /* printf 互斥锁 */
static SemaphoreHandle_t xMutexDHT11   = NULL;   /* DHT11 单总线互斥锁 */
static TaskHandle_t      xTaskLEDHandle = NULL;  /* 流水灯任务句柄 */
static TaskHandle_t      AppTaskCreate_Handle = NULL;  /* 启动任务句柄（创建完任务后自删） */

/* 共享状态（单字节/单字读写，原子安全） */
static volatile uint8_t  g_sos_on = 0u;          /* SOS 报警当前开关 */
static volatile uint32_t g_led_step_ms = 500u;    /* 流水灯当前步进时间 */

/* ================================ 微秒级延时（DWT 计数器） ================================ */

/* 使能 DWT 周期计数器，供 DHT11 微秒时序使用 */
static void DWT_Init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT      = 0u;
    DWT->CTRL      |= DWT_CTRL_CYCCNTENA_Msk;
}

/* 忙等微秒延时（只用于 DHT11 单总线时序，其它场合请用 vTaskDelay） */
static void Delay_us(uint32_t us)
{
    uint32_t start;
    uint32_t ticks;

    ticks = us * (SystemCoreClock / 1000000u);
    start = DWT->CYCCNT;
    while ((DWT->CYCCNT - start) < ticks)
    {
        /* 忙等 */
    }
}

/* ================================ 串口 1 / printf ================================ */

static void USART1_Init(void)
{
    GPIO_InitTypeDef gpio;
    USART_InitTypeDef usart;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_USART1, ENABLE);

    gpio.GPIO_Pin   = GPIO_Pin_9;             /* PA9 TX：复用推挽 */
    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio);

    gpio.GPIO_Pin  = GPIO_Pin_10;            /* PA10 RX：浮空输入 */
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOA, &gpio);

    USART_StructInit(&usart);
    usart.USART_BaudRate = 115200u;
    USART_Init(USART1, &usart);
    USART_Cmd(USART1, ENABLE);
}

/* 使能 USART1 接收中断（RXNE）。
 * 中断优先级设为 6：数值上必须 ≥ configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY(5)，
 * 即允许在该中断里调用 xxxFromISR() API（FreeRTOS 规定）。 */
static void USART1_RXIRQ_Init(void)
{
    NVIC_InitTypeDef nvic;

    nvic.NVIC_IRQChannel                   = USART1_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = 6u;
    nvic.NVIC_IRQChannelSubPriority        = 0u;
    nvic.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic);

    USART_ITConfig(USART1, USART_IT_RXNE, ENABLE);
}

/* USART1 接收中断：一个字节入队（ISR→任务的标准 FreeRTOS 模式） */
void USART1_IRQHandler(void)
{
    uint8_t  byte;
    BaseType_t xWoken = pdFALSE;

    if (USART_GetITStatus(USART1, USART_IT_RXNE) != RESET)
    {
        byte = (uint8_t)(USART1->DR & 0xFFu);
        if (xQueueRxBytes != NULL)
        {
            xQueueSendFromISR(xQueueRxBytes, &byte, &xWoken);
        }
    }
    portYIELD_FROM_ISR(xWoken);
}

/* printf 重定向到串口 1（需勾选 Use MicroLIB） */
int fputc(int ch, FILE *f)
{
    (void)f;
    while ((USART1->SR & USART_FLAG_TXE) == 0u)
    {
        /* 等待发送寄存器空 */
    }
    USART1->DR = (uint8_t)ch;
    return ch;
}

/* 多任务安全的 printf：用互斥锁包住，避免输出互相穿插 */
static void Printf(const char *fmt, ...)
{
    va_list ap;

    if (xMutexPrintf != NULL)
    {
        xSemaphoreTake(xMutexPrintf, portMAX_DELAY);
    }
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    if (xMutexPrintf != NULL)
    {
        xSemaphoreGive(xMutexPrintf);
    }
}

/* 多任务安全的单字节回显（串口命令行用） */
static void Uart_Putc(uint8_t c)
{
    if (xMutexPrintf != NULL)
    {
        xSemaphoreTake(xMutexPrintf, portMAX_DELAY);
    }
    fputc((int)c, (FILE *)0);
    if (xMutexPrintf != NULL)
    {
        xSemaphoreGive(xMutexPrintf);
    }
}

/* ================================ 蜂鸣器 GPIO ================================ */

static void Beep_GPIO_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(BEEP_GPIO_CLK, ENABLE);

    gpio.GPIO_Pin   = BEEP_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(BEEP_PORT, &gpio);

    BEEP_OFF();   /* 上电静音 */
}

/* ================================ RGB 七色流水灯 ================================ */

static void LED_GPIO_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(LED_GPIO_CLK, ENABLE);

    gpio.GPIO_Pin   = LED_R_PIN | LED_G_PIN | LED_B_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOB, &gpio);

    GPIO_SetBits(GPIOB, LED_R_PIN | LED_G_PIN | LED_B_PIN);  /* 低电平亮，先全灭 */
}

/* r/g/b 取 0 或 1：1=亮（输出低电平） */
static void LED_SetRGB(uint8_t r, uint8_t g, uint8_t b)
{
    if (r != 0u) { GPIO_ResetBits(LED_R_PORT, LED_R_PIN); } else { GPIO_SetBits(LED_R_PORT, LED_R_PIN); }
    if (g != 0u) { GPIO_ResetBits(LED_G_PORT, LED_G_PIN); } else { GPIO_SetBits(LED_G_PORT, LED_G_PIN); }
    if (b != 0u) { GPIO_ResetBits(LED_B_PORT, LED_B_PIN); } else { GPIO_SetBits(LED_B_PORT, LED_B_PIN); }
}

/* 流水灯任务：七色循环，KEY2 通过任务通知刷新 step_ms */
static void TaskLED(void *pvParameters)
{
    uint32_t notify;
    uint32_t step_ms = 500u;   /* 初始速度：中速（与 TaskKey 的 speed_idx=1 对应） */
    uint8_t  idx = 0u;

    (void)pvParameters;

    for (;;)
    {
        if (step_ms == 0u)
        {
            /* 暂停档：灯全灭，阻塞等待下一次速度通知 */
            LED_SetRGB(0u, 0u, 0u);
            xTaskNotifyWait(0u, 0u, &notify, portMAX_DELAY);
            step_ms = notify;
            idx = 0u;
        }
        else
        {
            /* 显示当前颜色，然后等待一个步进时间；期间收到通知则刷新速度 */
            LED_SetRGB(s_rgb7[idx][0], s_rgb7[idx][1], s_rgb7[idx][2]);
            idx = (uint8_t)((idx + 1u) % 7u);
            if (xTaskNotifyWait(0u, 0u, &notify, pdMS_TO_TICKS(step_ms)) == pdTRUE)
            {
                step_ms = notify;
                idx = 0u;
            }
        }
        g_led_step_ms = step_ms;   /* 供 status 命令查询 */
    }
}

/* ================================ 按键 ================================ */

static void Key_GPIO_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(KEY_GPIO_CLK, ENABLE);

    gpio.GPIO_Pin  = KEY1_PIN;
    gpio.GPIO_Mode = GPIO_Mode_IPU;      /* 输入上拉，按下为低 */
    GPIO_Init(KEY1_PORT, &gpio);

    gpio.GPIO_Pin  = KEY2_PIN;
    gpio.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(KEY2_PORT, &gpio);
}

/* 按键消抖状态机：10ms 调用一次，连续 2 次相同才认为状态变化，
 * 返回 1 表示发生“松手”事件（下降沿后的释放） */
typedef struct
{
    uint8_t stable;   /* 消抖后的电平：1=按下 0=松开 */
    uint8_t cnt;
} KeySm_t;

static uint8_t Key_Update(KeySm_t *sm, uint8_t pressed)
{
    if (pressed != sm->stable)
    {
        sm->cnt++;
        if (sm->cnt >= 2u)
        {
            sm->cnt = 0u;
            sm->stable = pressed;
            if (pressed == 0u)
            {
                return 1u;   /* 松手触发 */
            }
        }
    }
    else
    {
        sm->cnt = 0u;
    }
    return 0u;
}

/* 按键任务：10ms 周期扫描
 *   KEY1 松手 → 启动/停止 SOS 报警（向蜂鸣器任务发命令）
 *   KEY2 松手 → 切换流水灯速度档位（任务通知 TaskLED + 蜂鸣提示音） */
static void TaskKey(void *pvParameters)
{
    KeySm_t sm1 = { 0u, 0u };
    KeySm_t sm2 = { 0u, 0u };
    uint8_t speed_idx = 1u;   /* 初始：中速 500ms，与 TaskLED 初值一致 */
    BeepCmd cmd;

    (void)pvParameters;

    for (;;)
    {
        if (Key_Update(&sm1, KEY1_PRESSED() ? 1u : 0u) != 0u)
        {
            g_sos_on = (uint8_t)(g_sos_on ^ 1u);
            cmd.cmd    = (uint8_t)(g_sos_on != 0u ? BEEP_CMD_SOS_ON : BEEP_CMD_SOS_OFF);
            cmd.on_ms  = 0u;
            cmd.off_ms = 0u;
            xQueueSend(xQueueBeepCmd, &cmd, 0u);
            Printf("[KEY] KEY1: SOS alarm %s\r\n", (g_sos_on != 0u) ? "ON" : "OFF");
        }

        if (Key_Update(&sm2, KEY2_PRESSED() ? 1u : 0u) != 0u)
        {
            speed_idx = (uint8_t)((speed_idx + 1u) % 4u);
            xTaskNotify(xTaskLEDHandle, (uint32_t)s_speed_tab[speed_idx], eSetValueWithOverwrite);

            cmd.cmd    = BEEP_CMD_ONCE;
            cmd.on_ms  = 60u;   /* 换档提示音 */
            cmd.off_ms = 0u;
            xQueueSend(xQueueBeepCmd, &cmd, 0u);
            Printf("[KEY] KEY2: LED speed level %d (%d ms)\r\n",
                   (int)(speed_idx + 1u), (int)s_speed_tab[speed_idx]);
        }

        vTaskDelay(pdMS_TO_TICKS(10u));
    }
}

/* ================================ DHT11 驱动 ================================ */

/* 单总线引脚切换：推挽输出（主机驱动） */
static void DHT11_PinOutput(void)
{
    GPIO_InitTypeDef gpio;

    gpio.GPIO_Pin   = DHT11_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(DHT11_PORT, &gpio);
}

/* 单总线引脚切换：上拉输入（释放总线 / 读取） */
static void DHT11_PinInput(void)
{
    GPIO_InitTypeDef gpio;

    gpio.GPIO_Pin  = DHT11_PIN;
    gpio.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(DHT11_PORT, &gpio);
}

static void DHT11_GPIO_Init(void)
{
    RCC_APB2PeriphClockCmd(DHT11_GPIO_CLK, ENABLE);
    DHT11_PinOutput();
    DHT11_HIGH();   /* 总线空闲为高 */
}

/* 等待引脚变成 level；返回等待的微秒数，超时返回 -1 */
static int32_t DHT11_WaitLevel(uint8_t level, uint32_t timeout_us)
{
    uint32_t start;
    uint32_t ticks;

    start = DWT->CYCCNT;
    ticks = timeout_us * (SystemCoreClock / 1000000u);

    while (DHT11_READ() != level)
    {
        if ((DWT->CYCCNT - start) > ticks)
        {
            return -1;
        }
    }
    return (int32_t)((DWT->CYCCNT - start) / (SystemCoreClock / 1000000u));
}

/* 读取一次 DHT11 原始数据（5 字节），成功返回 0，超时返回 -1，校验错返回 -2 */
static int DHT11_ReadRaw(uint8_t data[5])
{
    uint8_t i;
    uint8_t j;
    uint8_t byte;
    int32_t t;

    /* —— 起始信号：主机拉低 ≥18ms，再释放并延时 30us —— */
    DHT11_PinOutput();
    DHT11_LOW();
    vTaskDelay(pdMS_TO_TICKS(20u));   /* 20ms，期间让出 CPU 给其它任务 */
    DHT11_HIGH();
    Delay_us(30u);
    DHT11_PinInput();

    /* —— 响应信号：DHT11 拉低 ~80us 再拉高 ~80us —— */
    if (DHT11_WaitLevel(0u, 80u) < 0)  { return -1; }
    if (DHT11_WaitLevel(1u, 100u) < 0) { return -1; }
    if (DHT11_WaitLevel(0u, 100u) < 0) { return -1; }

    /* —— 连续读 40 bit：每 bit 先 ~50us 低电平，再 26~28us(0) / 70us(1) 高电平 —— */
    for (i = 0u; i < 5u; i++)
    {
        byte = 0u;
        for (j = 0u; j < 8u; j++)
        {
            if (DHT11_WaitLevel(1u, 70u) < 0) { return -1; }  /* 低电平结束 */
            t = DHT11_WaitLevel(0u, 100u);                     /* 高电平宽度 */
            if (t < 0) { return -1; }
            byte = (uint8_t)(byte << 1);
            if (t > 40) { byte |= 1u; }                        /* >40us 判为 1 */
        }
        data[i] = byte;
    }

    /* —— 恢复总线空闲 —— */
    DHT11_PinOutput();
    DHT11_HIGH();

    /* —— 校验：湿度 + 湿度小数 + 温度 + 温度小数 的低 8 位和 —— */
    if ((uint8_t)(data[0] + data[1] + data[2] + data[3]) != data[4])
    {
        return -2;
    }
    return 0;
}

/* 带总线互斥的一次读取：周期任务与串口 'dht' 命令都要走这里 */
static int DHT11_ReadSync(uint8_t data[5])
{
    int ret;

    if (xMutexDHT11 != NULL)
    {
        xSemaphoreTake(xMutexDHT11, portMAX_DELAY);
    }
    ret = DHT11_ReadRaw(data);
    if (xMutexDHT11 != NULL)
    {
        xSemaphoreGive(xMutexDHT11);
    }
    return ret;
}

/* DHT11 任务：上电稳定 1.5s 后，每 2s 读一次并打印 */
static void TaskDHT11(void *pvParameters)
{
    uint8_t d[5];
    int ret;

    (void)pvParameters;

    vTaskDelay(pdMS_TO_TICKS(1500u));

    for (;;)
    {
        ret = DHT11_ReadSync(d);
        if (ret == 0)
        {
            Printf("[DHT11] Temp=%d.%d C  Humi=%d.%d %%RH\r\n",
                   (int)d[2], (int)d[3], (int)d[0], (int)d[1]);
        }
        else
        {
            Printf("[DHT11] read fail (%d)\r\n", ret);
        }
        vTaskDelay(pdMS_TO_TICKS(2000u));
    }
}

/* ================================ 蜂鸣器任务 ================================ */

/* 响一个音符；期间若收到 SOS_OFF 命令返回 1（停止报警） */
static BaseType_t Beep_Note(uint16_t on_ms, uint16_t off_ms)
{
    BeepCmd cmd;

    BEEP_ON();
    vTaskDelay(pdMS_TO_TICKS(on_ms));
    BEEP_OFF();
    if (off_ms != 0u)
    {
        vTaskDelay(pdMS_TO_TICKS(off_ms));
    }
    if (xQueueReceive(xQueueBeepCmd, &cmd, 0u) == pdTRUE)
    {
        if (cmd.cmd == BEEP_CMD_SOS_OFF)
        {
            return 1;
        }
        /* SOS 期间收到其它命令（提示音等）直接忽略，避免打断节奏 */
    }
    return 0;
}

/* 音符间停顿；期间收到 SOS_OFF 返回 1 */
static BaseType_t Beep_Gap(uint16_t ms)
{
    BeepCmd cmd;

    vTaskDelay(pdMS_TO_TICKS(ms));
    if (xQueueReceive(xQueueBeepCmd, &cmd, 0u) == pdTRUE)
    {
        if (cmd.cmd == BEEP_CMD_SOS_OFF)
        {
            return 1;
        }
    }
    return 0;
}

/* 一组“滴”：times 次，每次 on/off */
static BaseType_t Beep_Group(uint8_t times, uint16_t on_ms, uint16_t off_ms)
{
    uint8_t i;

    for (i = 0u; i < times; i++)
    {
        if (Beep_Note(on_ms, off_ms) != 0)
        {
            return 1;
        }
    }
    return 0;
}

/* 蜂鸣器任务：等命令队列；SOS 时序与旧版裸机程序完全一致 */
static void TaskBeep(void *pvParameters)
{
    BeepCmd cmd;

    (void)pvParameters;

    for (;;)
    {
        xQueueReceive(xQueueBeepCmd, &cmd, portMAX_DELAY);

        if (cmd.cmd == BEEP_CMD_ONCE)
        {
            BEEP_ON();
            vTaskDelay(pdMS_TO_TICKS(cmd.on_ms));
            BEEP_OFF();
        }
        else if (cmd.cmd == BEEP_CMD_SOS_ON)
        {
            /* SOS 循环播放，直到收到 SOS_OFF */
            for (;;)
            {
                if (Beep_Group(3u, SOS_SHORT_ON_MS, SOS_SHORT_OFF_MS) != 0) { break; }  /* S 三短 */
                if (Beep_Gap(SOS_GAP_MS) != 0)                                       { break; }
                if (Beep_Group(3u, SOS_LONG_ON_MS, SOS_SHORT_OFF_MS) != 0)  { break; }  /* O 三长 */
                if (Beep_Gap(SOS_GAP_MS) != 0)                                       { break; }
                if (Beep_Group(3u, SOS_SHORT_ON_MS, SOS_SHORT_OFF_MS) != 0) { break; }  /* S 三短 */
                if (Beep_Gap(SOS_REPEAT_MS) != 0)                                    { break; }
            }
            BEEP_OFF();
        }
        else
        {
            /* BEEP_CMD_SOS_OFF：真正停下的处理在这里（队列消费掉了命令） */
            BEEP_OFF();
        }
    }
}

/* ================================ 串口命令行任务 ================================ */

static void Serial_PrintHelp(void)
{
    Printf("commands:\r\n");
    Printf("  help              list commands\r\n");
    Printf("  dht               read DHT11 once\r\n");
    Printf("  led <ms>          LED step time, 0=stop (e.g. led 200)\r\n");
    Printf("  beep <ms>         beep once (e.g. beep 100)\r\n");
    Printf("  sos on|off        SOS alarm on/off (same as KEY1)\r\n");
    Printf("  status            LED speed / SOS / key levels\r\n");
    Printf("  selftest          beep -> LED fast -> DHT11\r\n");
}

static void Serial_DoDHT(void)
{
    uint8_t d[5];
    int ret;

    ret = DHT11_ReadSync(d);
    if (ret == 0)
    {
        Printf("[DHT11] Temp=%d.%d C  Humi=%d.%d %%RH\r\n",
               (int)d[2], (int)d[3], (int)d[0], (int)d[1]);
    }
    else
    {
        Printf("[DHT11] read fail (%d)\r\n", ret);
    }
}

static void Serial_DoBeep(int ms)
{
    BeepCmd cmd;

    if (ms <= 0 || ms > 5000)
    {
        Printf("usage: beep <1..5000>\r\n");
        return;
    }
    cmd.cmd    = BEEP_CMD_ONCE;
    cmd.on_ms  = (uint16_t)ms;
    cmd.off_ms = 0u;
    xQueueSend(xQueueBeepCmd, &cmd, 0u);
    Printf("BEEP: %d ms tone sent\r\n", ms);
}

static void Serial_DoLed(const char *arg)
{
    int ms;

    if (arg == NULL)
    {
        Printf("usage: led <ms>   (0=stop, e.g. led 200)\r\n");
        return;
    }
    ms = atoi(arg);
    if (ms < 0 || ms > 10000)
    {
        Printf("led: value out of range (0..10000)\r\n");
        return;
    }
    xTaskNotify(xTaskLEDHandle, (uint32_t)ms, eSetValueWithOverwrite);
    Printf("LED: step time set to %d ms%s\r\n", ms, (ms == 0) ? " (paused)" : "");
}

static void Serial_DoSos(const char *arg)
{
    BeepCmd cmd;

    if ((arg != NULL) && (strcmp(arg, "on") == 0))
    {
        g_sos_on = 1u;
    }
    else if ((arg != NULL) && (strcmp(arg, "off") == 0))
    {
        g_sos_on = 0u;
    }
    else
    {
        Printf("usage: sos on|off\r\n");
        return;
    }
    cmd.cmd    = (uint8_t)((g_sos_on != 0u) ? BEEP_CMD_SOS_ON : BEEP_CMD_SOS_OFF);
    cmd.on_ms  = 0u;
    cmd.off_ms = 0u;
    xQueueSend(xQueueBeepCmd, &cmd, 0u);
    Printf("SOS alarm %s\r\n", (g_sos_on != 0u) ? "ON" : "OFF");
}

static void Serial_DoStatus(void)
{
    Printf("status: LED step=%d ms, SOS=%s, KEY1=%s, KEY2=%s\r\n",
           (int)g_led_step_ms,
           (g_sos_on != 0u) ? "ON" : "OFF",
           (KEY1_PRESSED() != 0u) ? "down" : "up",
           (KEY2_PRESSED() != 0u) ? "down" : "up");
}

static void Serial_DoSelftest(void)
{
    Printf("--- selftest start ---\r\n");
    Serial_DoBeep(150);
    Serial_DoLed("200");
    Printf("LED: watch 7-color cycle...\r\n");
    Serial_DoDHT();
    Printf("--- selftest done ---\r\n");
}

static void Serial_HandleLine(char *line)
{
    char *cmd;
    char *arg;

    cmd = strtok(line, " \t\r\n");
    if (cmd == NULL)
    {
        return;
    }
    arg = strtok(NULL, " \t\r\n");

    if ((strcmp(cmd, "help") == 0) || (strcmp(cmd, "?") == 0))
    {
        Serial_PrintHelp();
    }
    else if (strcmp(cmd, "dht") == 0)
    {
        Serial_DoDHT();
    }
    else if (strcmp(cmd, "led") == 0)
    {
        Serial_DoLed(arg);
    }
    else if (strcmp(cmd, "beep") == 0)
    {
        if (arg == NULL)
        {
            Printf("usage: beep <1..5000>\r\n");
        }
        else
        {
            Serial_DoBeep(atoi(arg));
        }
    }
    else if (strcmp(cmd, "sos") == 0)
    {
        Serial_DoSos(arg);
    }
    else if (strcmp(cmd, "status") == 0)
    {
        Serial_DoStatus();
    }
    else if (strcmp(cmd, "selftest") == 0)
    {
        Serial_DoSelftest();
    }
    else
    {
        Printf("unknown cmd '%s' (try 'help')\r\n", cmd);
    }
}

/* 串口命令行任务：阻塞收字节 → 行缓冲（支持退格）→ 回车即解析执行 */
static void TaskSerial(void *pvParameters)
{
    uint8_t byte;
    char    line[33];
    uint8_t len = 0u;

    (void)pvParameters;

    Printf("[UART] console ready, type 'help'\r\n");

    for (;;)
    {
        xQueueReceive(xQueueRxBytes, &byte, portMAX_DELAY);

        if ((byte == '\r') || (byte == '\n'))
        {
            Uart_Putc('\r');
            Uart_Putc('\n');
            line[len] = '\0';
            if (len > 0u)
            {
                Serial_HandleLine(line);
            }
            len = 0u;
        }
        else if ((byte == 0x08u) || (byte == 0x7Fu))   /* 退格 / DEL */
        {
            if (len > 0u)
            {
                len--;
                Uart_Putc(0x08u);
                Uart_Putc(' ');
                Uart_Putc(0x08u);
            }
        }
        else if ((byte >= 0x20u) && (byte < 0x7Fu))     /* 可见字符 */
        {
            if (len < 32u)
            {
                line[len] = (char)byte;
                len++;
                Uart_Putc(byte);
            }
        }
        else
        {
            /* 其它控制字符忽略 */
        }
    }
}

/* ================================ 启动任务 ================================ */

/* AppTaskCreate：野火教程标准写法——
 * 在临界区里一次性创建其余 5 个应用任务，然后删除自身。
 * 这样所有任务在同一时刻开始调度，避免先创建的任务先运行。 */
static void AppTaskCreate(void *pvParameters)
{
    BaseType_t xReturn;

    (void)pvParameters;

    taskENTER_CRITICAL();   /* 进入临界区：关闭调度，创建过程不被打断 */

    /* 创建 DHT11 温湿度采集任务 */
    xReturn = xTaskCreate((TaskFunction_t)TaskDHT11,
                          (const char *)"TaskDHT11",
                          (uint16_t)256,
                          (void *)NULL,
                          (UBaseType_t)2,
                          (TaskHandle_t *)NULL);
    configASSERT(xReturn == pdPASS);

    /* 创建串口命令行任务 */
    xReturn = xTaskCreate((TaskFunction_t)TaskSerial,
                          (const char *)"TaskSerial",
                          (uint16_t)256,
                          (void *)NULL,
                          (UBaseType_t)2,
                          (TaskHandle_t *)NULL);
    configASSERT(xReturn == pdPASS);

    /* 创建七色流水灯任务（保存句柄，供速度通知用） */
    xReturn = xTaskCreate((TaskFunction_t)TaskLED,
                          (const char *)"TaskLED",
                          (uint16_t)128,
                          (void *)NULL,
                          (UBaseType_t)1,
                          (TaskHandle_t *)&xTaskLEDHandle);
    configASSERT(xReturn == pdPASS);

    /* 创建按键扫描任务 */
    xReturn = xTaskCreate((TaskFunction_t)TaskKey,
                          (const char *)"TaskKey",
                          (uint16_t)192,
                          (void *)NULL,
                          (UBaseType_t)3,
                          (TaskHandle_t *)NULL);
    configASSERT(xReturn == pdPASS);

    /* 创建蜂鸣器任务 */
    xReturn = xTaskCreate((TaskFunction_t)TaskBeep,
                          (const char *)"TaskBeep",
                          (uint16_t)128,
                          (void *)NULL,
                          (UBaseType_t)1,
                          (TaskHandle_t *)NULL);
    configASSERT(xReturn == pdPASS);

    /* 5 个任务创建完成，删除启动任务自身 */
    vTaskDelete(AppTaskCreate_Handle);

    taskEXIT_CRITICAL();    /* 退出临界区：所有任务同时开始运行 */
}

/* ================================ main ================================ */

int main(void)
{
    BaseType_t xReturn;

    /* 启动文件已调用 SystemInit()：HSE 8MHz → PLL 72MHz */

    /* FreeRTOS 要求中断优先级分组为组 4（全部为抢占优先级） */
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);

    /* 硬件初始化 */
    DWT_Init();          /* DWT 微秒计数器，DHT11 时序用 */
    Beep_GPIO_Init();    /* 蜂鸣器 PA8 */
    LED_GPIO_Init();     /* RGB 七色灯 PB5/PB0/PB1 */
    Key_GPIO_Init();     /* 按键 PA0 / PC13 */
    DHT11_GPIO_Init();   /* DHT11 数据脚 PB8 */
    USART1_Init();       /* 调试串口 115200 */

    /* FreeRTOS 对象（通信/同步对象在启动任务之前建好） */
    xQueueBeepCmd = xQueueCreate(4u, sizeof(BeepCmd));
    xQueueRxBytes = xQueueCreate(64u, sizeof(uint8_t));
    xMutexPrintf  = xSemaphoreCreateMutex();
    xMutexDHT11   = xSemaphoreCreateMutex();
    if ((xQueueBeepCmd == NULL) || (xMutexPrintf == NULL) ||
        (xQueueRxBytes == NULL) || (xMutexDHT11 == NULL))
    {
        for (;;) { }     /* 创建失败，停机 */
    }

    /* 队列就绪后再开接收中断（中断里会用到字节队列） */
    USART1_RXIRQ_Init();

    /* 调度器尚未启动，单上下文直接 printf（互斥锁版留给任务用） */
    printf("\r\n=== Fire-LED 'ZhinanZhe' STM32F103VET6 + FreeRTOS V11.3.3 ===\r\n");
    printf("Tasks: DHT11 / 7-color LED / KEY / BEEP / UART-console\r\n");
    printf("KEY1: SOS alarm ON/OFF   KEY2: LED speed level\r\n");
    printf("UART console: type 'help' to verify each function\r\n\r\n");

    /* 只创建一个启动任务：由它在临界区里创建其余 5 个任务后自删 */
    xReturn = xTaskCreate((TaskFunction_t)AppTaskCreate,
                          (const char *)"AppTaskCreate",
                          (uint16_t)512,
                          (void *)NULL,
                          (UBaseType_t)1,
                          (TaskHandle_t *)&AppTaskCreate_Handle);
    if (pdPASS == xReturn)
    {
        vTaskStartScheduler();   /* 启动调度器，不会返回 */
    }

    /* 启动任务创建失败，或堆内存不足导致调度器启动失败 */
    for (;;)
    {
    }
}

/* ================================ FreeRTOS 内核/外设中断入口 ================================
 * SysTick/PendSV/SVC 覆盖启动文件 startup_stm32f10x_hd.s 中的 weak 定义，
 * USART1_IRQHandler 覆盖其 weak 定义。
 * 重要：如果工程模板 stm32f10x_it.c 中已有这些同名函数，必须删除那边的！
 * ================================================================================ */
void SysTick_Handler(void)
{
    xPortSysTickHandler();
}

void PendSV_Handler(void)
{
    xPortPendSVHandler();
}

void SVC_Handler(void)
{
    vPortSVCHandler();
}

/* ================================ 内核钩子函数 ================================ */

void vApplicationMallocFailedHook(void)
{
    taskDISABLE_INTERRUPTS();
    for (;;)
    {
    }
}

void vApplicationStackOverflowHook(TaskHandle_t pxTask, char *pcTaskName)
{
    (void)pxTask;
    (void)pcTaskName;
    taskDISABLE_INTERRUPTS();
    for (;;)
    {
    }
}
