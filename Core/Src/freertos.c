/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * File Name          : freertos.c
  * Description        : Code for freertos applications
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */

/* Includes ------------------------------------------------------------------*/
#include "FreeRTOS.h"
#include "task.h"
#include "main.h"
#include "cmsis_os.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "usart.h"
#include <string.h>
#include "i2c.h"
#include "esp8266_environment_upload.h"
#include "bh1750.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

typedef struct
{
    int32_t temperature_x10;
    int32_t humidity_x10;
    int32_t pressure_x10;
    int32_t light_x10;
    uint32_t reserved;
} EnvironmentSample;

_Static_assert(sizeof(EnvironmentSample) == 20U, "Display queue item must be 20 bytes");

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define ENV_SERVER_IP "192.168.137.1"

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

#define WIFI_CONNECTED_FLAG (1U << 0)

/* PC13：低电平点亮，高电平熄灭 点亮几次 */
static void LED_Blink(uint8_t times)
{
    for (uint8_t i = 0; i < times; i++)
    {
        /* LED 亮 */
        HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_RESET);
        osDelay(200);

        /* LED 灭 */
        HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_SET);
        osDelay(250);
    }

    /* 组间间隔 */
    osDelay(1500);
}

// 把温湿度和压强整数转换成带一位小数的字形
static void OLED_DrawReadingPage(uint8_t *page_data, uint8_t half,
                                char label, int32_t value_x10, const char *unit)
{
    static const char symbols[] = "0123456789TH:.C%-PhaLlx";
    static const uint8_t font[][5] = {
        {0x3E, 0x51, 0x49, 0x45, 0x3E}, /* 0 */
        {0x00, 0x42, 0x7F, 0x40, 0x00}, /* 1 */
        {0x42, 0x61, 0x51, 0x49, 0x46}, /* 2 */
        {0x21, 0x41, 0x45, 0x4B, 0x31}, /* 3 */
        {0x18, 0x14, 0x12, 0x7F, 0x10}, /* 4 */
        {0x27, 0x45, 0x45, 0x45, 0x39}, /* 5 */
        {0x3C, 0x4A, 0x49, 0x49, 0x30}, /* 6 */
        {0x01, 0x71, 0x09, 0x05, 0x03}, /* 7 */
        {0x36, 0x49, 0x49, 0x49, 0x36}, /* 8 */
        {0x06, 0x49, 0x49, 0x29, 0x1E}, /* 9 */
        {0x01, 0x01, 0x7F, 0x01, 0x01}, /* T */
        {0x7F, 0x08, 0x08, 0x08, 0x7F}, /* H */
        {0x00, 0x36, 0x36, 0x00, 0x00}, /* : */
        {0x00, 0x60, 0x60, 0x00, 0x00}, /* . */
        {0x3E, 0x41, 0x41, 0x41, 0x22}, /* C */
        {0x23, 0x13, 0x08, 0x64, 0x62}, /* % */
        {0x08, 0x08, 0x08, 0x08, 0x08}, /* - */
        {0x7F, 0x09, 0x09, 0x09, 0x06}, /* P */
        {0x7F, 0x08, 0x04, 0x04, 0x78}, /* h */
        {0x20, 0x54, 0x54, 0x54, 0x78},  /* a */
        {0x7F, 0x40, 0x40, 0x40, 0x40}, /* L */
        {0x00, 0x41, 0x7F, 0x40, 0x00}, /* l */
        {0x44, 0x28, 0x10, 0x28, 0x44}, /* x */
    };

    char text[11] = {label, ':'};
    uint8_t length = 2U;

    if (value_x10 == INT32_MIN)
    {
        text[length++] = '-';
        text[length++] = '-';
    }
    else
    {
        if (value_x10 < 0)
        {
            text[length++] = '-';
            value_x10 = -value_x10;
        }

        uint32_t magnitude = (uint32_t)value_x10;
        uint32_t divisor = 10000U;
        while (divisor > 10U && magnitude < divisor)
        {
            divisor /= 10U;
        }
        for (; divisor >= 10U; divisor /= 10U)
        {
            text[length++] = (char)('0' + (magnitude / divisor) % 10U);
        }
        text[length++] = '.';
        text[length++] = (char)('0' + magnitude % 10U);
    }

    while (*unit != '\0' && length < sizeof(text))
    {
        text[length++] = *unit++;
    }

    for (uint8_t c = 0; c < length; ++c)
    {
        const char *symbol = strchr(symbols, text[c]);
        if (symbol == NULL)
        {
            continue;
        }

        const uint8_t *glyph = font[symbol - symbols];
        for (uint8_t x = 0; x < 5U; ++x)
        {
            uint16_t pixels = 0;
            for (uint8_t bit = 0; bit < 7U; ++bit)
            {
                if ((glyph[x] & (1U << bit)) != 0U)
                {
                    pixels |= (uint16_t)(3U << (2U * bit));
                }
            }

            uint8_t column = (uint8_t)(5U + 11U * c + 2U * x);
            page_data[column] = (uint8_t)(pixels >> (8U * half));
            page_data[column + 1U] = page_data[column];
        }
    }
}

// 气压
static int32_t BMP280_ReadPressureX10(uint8_t address)
{
    const uint16_t addr = (uint16_t)(address << 1);
    uint8_t calibration[24];
    uint8_t ctrl = 0x25;  /* 温度 ×1，气压 ×1，单次测量 */
    uint8_t state;
    uint8_t raw[6];

    if (HAL_I2C_Mem_Read(&hi2c1, addr, 0x88U, I2C_MEMADD_SIZE_8BIT,
                         calibration, sizeof(calibration), 50U) != HAL_OK ||
        HAL_I2C_Mem_Write(&hi2c1, addr, 0xF4U, I2C_MEMADD_SIZE_8BIT,
                          &ctrl, 1U, 50U) != HAL_OK)
    {
        return INT32_MIN;
    }

    osDelay(20);
    if (HAL_I2C_Mem_Read(&hi2c1, addr, 0xF3U, I2C_MEMADD_SIZE_8BIT,
                         &state, 1U, 50U) != HAL_OK ||
        (state & 0x09U) != 0U ||
        HAL_I2C_Mem_Read(&hi2c1, addr, 0xF7U, I2C_MEMADD_SIZE_8BIT,
                         raw, sizeof(raw), 50U) != HAL_OK)
    {
        return INT32_MIN;
    }

    /* 校准表依序存放 T1～T3、P1～P9。T1 和 P1 为无符号。 */
    int32_t trim[12];
    for (unsigned int i = 0; i < 12U; ++i)
    {
        int32_t word = (int32_t)calibration[2U * i] |
                       ((int32_t)calibration[2U * i + 1U] << 8);
        trim[i] = (i != 0U && i != 3U && word >= 32768) ? word - 65536 : word;
    }

    uint32_t adc_p = ((uint32_t)raw[0] << 12) |
                     ((uint32_t)raw[1] << 4) | (raw[2] >> 4);
    uint32_t adc_t = ((uint32_t)raw[3] << 12) |
                     ((uint32_t)raw[4] << 4) | (raw[5] >> 4);
    if (adc_p == 0x80000U || adc_t == 0x80000U)
    {
        return INT32_MIN;
    }

    double t = adc_t / 131072.0 - trim[0] / 8192.0;
    int32_t t_fine = (int32_t)(8.0 * t * trim[1] + t * t * trim[2]);
    double dt = t_fine * 0.5 - 64000.0;
    double offset = dt * dt * trim[8] / 131072.0 +
                    dt * trim[7] * 0.5 + 65536.0 * trim[6];
    double gain = trim[3] *
                  (1.0 + dt * (trim[4] + dt * trim[5] / 524288.0) / 17179869184.0);
    if (gain == 0.0)
    {
        return INT32_MIN;
    }

    double pa = (1048576.0 - adc_p - offset / 4096.0) * 6250.0 / gain;
    pa += (trim[11] * pa * pa / 2147483648.0 +
           trim[10] * pa / 32768.0 + trim[9]) / 16.0;

    /* 0.1 hPa 等于 10 Pa。 */
    return (pa > 0.0 && pa <= 999990.0) ? (int32_t)(pa / 10.0 + 0.5) : INT32_MIN;
}

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
/* USER CODE BEGIN Variables */

char wifi_rx_test[256] = {0};

volatile uint8_t wifi_test_done = 0;
volatile uint8_t wifi_test_ok = 0;
volatile uint8_t wifi_test_rx_count = 0;

volatile uint32_t wifi_test_tx_status = 0xFFFFFFFF;
volatile uint32_t wifi_test_rx_status = 0xFFFFFFFF;

/* USER CODE END Variables */
/* Definitions for SensorTask */
osThreadId_t SensorTaskHandle;
const osThreadAttr_t SensorTask_attributes = {
  .name = "SensorTask",
  .stack_size = 192 * 4,
  .priority = (osPriority_t) osPriorityNormal,
};
/* Definitions for DisplayTask */
osThreadId_t DisplayTaskHandle;
const osThreadAttr_t DisplayTask_attributes = {
  .name = "DisplayTask",
  .stack_size = 256 * 4,
  .priority = (osPriority_t) osPriorityBelowNormal,
};
/* Definitions for WiFiTask */
osThreadId_t WiFiTaskHandle;
const osThreadAttr_t WiFiTask_attributes = {
  .name = "WiFiTask",
  .stack_size = 320 * 4,
  .priority = (osPriority_t) osPriorityLow,
};
/* Definitions for MonitorTask */
osThreadId_t MonitorTaskHandle;
const osThreadAttr_t MonitorTask_attributes = {
  .name = "MonitorTask",
  .stack_size = 128 * 4,
  .priority = (osPriority_t) osPriorityLow,
};
/* Definitions for SensorToDisplayQueue */
osMessageQueueId_t SensorToDisplayQueueHandle;
const osMessageQueueAttr_t SensorToDisplayQueue_attributes = {
  .name = "SensorToDisplayQueue"
};
/* Definitions for SensorToWiFiQueue */
osMessageQueueId_t SensorToWiFiQueueHandle;
const osMessageQueueAttr_t SensorToWiFiQueue_attributes = {
  .name = "SensorToWiFiQueue"
};
/* Definitions for I2C1Mutex */
osMutexId_t I2C1MutexHandle;
const osMutexAttr_t I2C1Mutex_attributes = {
  .name = "I2C1Mutex"
};
/* Definitions for WiFiRxSemaphore */
osSemaphoreId_t WiFiRxSemaphoreHandle;
const osSemaphoreAttr_t WiFiRxSemaphore_attributes = {
  .name = "WiFiRxSemaphore"
};
/* Definitions for SystemEventFlags */
osEventFlagsId_t SystemEventFlagsHandle;
const osEventFlagsAttr_t SystemEventFlags_attributes = {
  .name = "SystemEventFlags"
};

/* Private function prototypes -----------------------------------------------*/
/* USER CODE BEGIN FunctionPrototypes */

/* USER CODE END FunctionPrototypes */

void Sensor_Task(void *argument);
void Display_Task(void *argument);
void WiFi_Task(void *argument);
void Monitor_Task(void *argument);

void MX_FREERTOS_Init(void); /* (MISRA C 2004 rule 8.1) */

/* Hook prototypes */
void vApplicationStackOverflowHook(xTaskHandle xTask, signed char *pcTaskName);
void vApplicationMallocFailedHook(void);

/* USER CODE BEGIN 4 */
void vApplicationStackOverflowHook(xTaskHandle xTask, signed char *pcTaskName)
{
   /* Run time stack overflow checking is performed if
   configCHECK_FOR_STACK_OVERFLOW is defined to 1 or 2. This hook function is
   called if a stack overflow is detected. */
}
/* USER CODE END 4 */

/* USER CODE BEGIN 5 */
void vApplicationMallocFailedHook(void)
{
   /* vApplicationMallocFailedHook() will only be called if
   configUSE_MALLOC_FAILED_HOOK is set to 1 in FreeRTOSConfig.h. It is a hook
   function that will get called if a call to pvPortMalloc() fails.
   pvPortMalloc() is called internally by the kernel whenever a task, queue,
   timer or semaphore is created. It is also called by various parts of the
   demo application. If heap_1.c or heap_2.c are used, then the size of the
   heap available to pvPortMalloc() is defined by configTOTAL_HEAP_SIZE in
   FreeRTOSConfig.h, and the xPortGetFreeHeapSize() API function can be used
   to query the size of free heap space that remains (although it does not
   provide information on how the remaining heap might be fragmented). */
}
/* USER CODE END 5 */

/**
  * @brief  FreeRTOS initialization
  * @param  None
  * @retval None
  */
void MX_FREERTOS_Init(void) {
  /* USER CODE BEGIN Init */

  /* USER CODE END Init */
  /* Create the mutex(es) */
  /* creation of I2C1Mutex */
  I2C1MutexHandle = osMutexNew(&I2C1Mutex_attributes);

  /* USER CODE BEGIN RTOS_MUTEX */
  /* add mutexes, ... */
  /* USER CODE END RTOS_MUTEX */

  /* Create the semaphores(s) */
  /* creation of WiFiRxSemaphore */
  WiFiRxSemaphoreHandle = osSemaphoreNew(1, 0, &WiFiRxSemaphore_attributes);

  /* USER CODE BEGIN RTOS_SEMAPHORES */
  /* add semaphores, ... */
  /* USER CODE END RTOS_SEMAPHORES */

  /* USER CODE BEGIN RTOS_TIMERS */
  /* start timers, add new ones, ... */
  /* USER CODE END RTOS_TIMERS */

  /* Create the queue(s) */
  /* creation of SensorToDisplayQueue */
  SensorToDisplayQueueHandle = osMessageQueueNew (2, 20, &SensorToDisplayQueue_attributes);

  /* creation of SensorToWiFiQueue */
  SensorToWiFiQueueHandle = osMessageQueueNew (2, 20, &SensorToWiFiQueue_attributes);

  /* USER CODE BEGIN RTOS_QUEUES */
  /* add queues, ... */
  /* USER CODE END RTOS_QUEUES */

  /* Create the thread(s) */
  /* creation of SensorTask */
  SensorTaskHandle = osThreadNew(Sensor_Task, NULL, &SensorTask_attributes);

  /* creation of DisplayTask */
  DisplayTaskHandle = osThreadNew(Display_Task, NULL, &DisplayTask_attributes);

  /* creation of WiFiTask */
  WiFiTaskHandle = osThreadNew(WiFi_Task, NULL, &WiFiTask_attributes);

  /* creation of MonitorTask */
  MonitorTaskHandle = osThreadNew(Monitor_Task, NULL, &MonitorTask_attributes);

  /* USER CODE BEGIN RTOS_THREADS */
  /* add threads, ... */
  /* USER CODE END RTOS_THREADS */

  /* creation of SystemEventFlags */
  SystemEventFlagsHandle = osEventFlagsNew(&SystemEventFlags_attributes);

  /* USER CODE BEGIN RTOS_EVENTS */
  /* add events, ... */
  /* USER CODE END RTOS_EVENTS */

}

/* USER CODE BEGIN Header_Sensor_Task */
/**
  * @brief  Function implementing the SensorTask thread.
  * @param  argument: Not used
  * @retval None
  */
/* USER CODE END Header_Sensor_Task */
void Sensor_Task(void *argument)
{
    /* USER CODE BEGIN Sensor_Task */
    (void)argument;
    osDelay(120U);

    const uint16_t aht_addr = 0x38U << 1;
    uint8_t trigger[] = {0xAC, 0x33, 0x00};
    uint8_t frame[6];

    for (;;)
    {
        EnvironmentSample sample = {
            .temperature_x10 = INT32_MIN,
            .humidity_x10 = INT32_MIN,
            .pressure_x10 = INT32_MIN,
            .pressure_x10 = INT32_MIN,
            .light_x10 = INT32_MIN
        };

        if (osMutexAcquire(I2C1MutexHandle, 500U) == osOK)
        {
            if (HAL_I2C_Master_Transmit(&hi2c1, aht_addr, trigger,
                                        sizeof(trigger), 100U) == HAL_OK)
            {
                osDelay(100U);
                if (HAL_I2C_Master_Receive(&hi2c1, aht_addr, frame,
                                           sizeof(frame), 100U) == HAL_OK &&
                    (frame[0] & 0x88U) == 0x08U)
                {
                    uint32_t rh = ((uint32_t)frame[1] << 12) |
                                  ((uint32_t)frame[2] << 4) | (frame[3] >> 4);
                    uint32_t t = ((uint32_t)(frame[3] & 0x0FU) << 16) |
                                 ((uint32_t)frame[4] << 8) | frame[5];

                    sample.humidity_x10 = (int32_t)((rh * 1000U + 524288U) >> 20);
                    sample.temperature_x10 =
                        (int32_t)((t * 2000U + 524288U) >> 20) - 500;
                }
            }

            sample.pressure_x10 = BMP280_ReadPressureX10(0x77U);
            sample.light_x10 = BH1750_SampleLuxX10();
            (void)osMutexRelease(I2C1MutexHandle);
        }

        // 同一组读数先发给 OLED，再发给 Wi‑Fi。上传队列满时，移除最旧的一组，再放入新读数
        (void)osMessageQueuePut(SensorToDisplayQueueHandle, &sample, 0U, 100U);

        if (osMessageQueuePut(SensorToWiFiQueueHandle, &sample, 0U, 0U) ==
            osErrorResource)
        {
            EnvironmentSample old_sample;
            (void)osMessageQueueGet(SensorToWiFiQueueHandle, &old_sample, NULL, 0U);
            (void)osMessageQueuePut(SensorToWiFiQueueHandle, &sample, 0U, 0U);
        }

        osDelay(2000U);
    }
    /* USER CODE END Sensor_Task */
}

/* USER CODE BEGIN Header_Display_Task */
/**
* @brief Function implementing the DisplayTask thread.
* @param argument: Not used
* @retval None
*/
/* USER CODE END Header_Display_Task */
void Display_Task(void *argument)
{
    /* USER CODE BEGIN Display_Task */
    (void)argument;

    const uint16_t oled_addr = 0x3CU << 1;
    uint8_t oled_init[] = {
        0x00,             /* I2C 命令控制字节 */
        0xAE,             /* 初始化期间关闭显示 */
        0xD5, 0x80,       /* 显示时钟 */
        0xA8, 0x3F,       /* 64 行 */
        0xD3, 0x00, 0x40,
        0x8D, 0x14,       /* SSD1315 内部电荷泵 */
        0xA1, 0xC8, 0xDA, 0x12,
        0x81, 0x30,       /* 对比度 */
        0x20, 0x02,       /* 页寻址 */
        0xA6, 0xA4        /* 按显存内容显示 */
    };
    uint8_t oled_on[] = {0x00, 0xAF};
    uint8_t initialized = 0U;

    static const uint8_t wifi_on[] = {
        0x04, 0x04, 0x02, 0x12, 0x09, 0x49, 0x25, 0xA5,
        0x25, 0x49, 0x09, 0x12, 0x02, 0x04, 0x04
    };
    static const uint8_t wifi_off[] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC0, 0xC0,
        0x00, 0x00, 0x22, 0x14, 0x08, 0x14, 0x22
    };

    for (;;)
    {
        EnvironmentSample sample;

        if (osMessageQueueGet(SensorToDisplayQueueHandle, &sample, NULL,
                              osWaitForever) != osOK)
        {
            osDelay(50U);
            continue;
        }

        if (osMutexAcquire(I2C1MutexHandle, 500U) != osOK)
        {
            continue;
        }

        HAL_StatusTypeDef status = HAL_OK;
        if (!initialized)
        {
            status = HAL_I2C_Master_Transmit(
                &hi2c1, oled_addr, oled_init, sizeof(oled_init), 100U);
        }

        for (uint8_t page = 0; page < 8U && status == HAL_OK; ++page)
        {
            uint8_t set_page[] = {
                0x00, (uint8_t)(0xB0U + page), 0x00, 0x10
            };
            status = HAL_I2C_Master_Transmit(
                &hi2c1, oled_addr, set_page, sizeof(set_page), 100U);

            if (status != HAL_OK)
            {
                break;
            }

            uint8_t page_data[129] = {0x40};

            /* 第 0 页右侧画 Wi-Fi 图标。 */
            if (page == 0U)
            {
                uint32_t flags = osEventFlagsGet(SystemEventFlagsHandle);
                const uint8_t *icon =
                    (flags & WIFI_CONNECTED_FLAG) != 0U ? wifi_on : wifi_off;

                memcpy(&page_data[1U + 110U], icon, sizeof(wifi_on));
            }

            /* 第 0、1 页左侧画完整的温度。 */
            if (page < 2U)
            {
                OLED_DrawReadingPage(page_data, page, 'T', sample.temperature_x10, "C");
            }
            else if (page < 4U)
            {
                OLED_DrawReadingPage(page_data, page - 2U, 'H', sample.humidity_x10, "%");
            }
            else if (page < 6U)
            {
                OLED_DrawReadingPage(page_data, page - 4U, 'P', sample.pressure_x10, "hPa");
            }
            else
            {
                OLED_DrawReadingPage(page_data, page - 6U, 'L', sample.light_x10, "lx");
            }
            status = HAL_I2C_Master_Transmit(
                &hi2c1, oled_addr, page_data, sizeof(page_data), 100U);
        }

        if (status == HAL_OK && !initialized)
        {
            status = HAL_I2C_Master_Transmit(
                &hi2c1, oled_addr, oled_on, sizeof(oled_on), 100U);
        }

        initialized = (status == HAL_OK);
        (void)osMutexRelease(I2C1MutexHandle);
    }
    /* USER CODE END Display_Task */
}

/* USER CODE BEGIN Header_WiFi_Task */
/**
* @brief Function implementing the WiFiTask thread.
* @param argument: Not used
* @retval None
*/
/* USER CODE END Header_WiFi_Task */
void WiFi_Task(void *argument)
{
    /* USER CODE BEGIN WiFi_Task */
    (void)argument;

    static const char join_cmd[] =
        "AT+CWJAP=\"dmdog\",\"123456789\"\r\n";
    static const char query_cmd[] = "AT+CWJAP?\r\n";
    uint8_t connected = 0U;

    osDelay(2000U);

    for (;;)
    {
        if (connected != 0U)
        {
            connected = ESP8266_CommandOK(query_cmd, "+CWJAP:", 2000U);
        }

        if (connected == 0U)
        {
            (void)osEventFlagsClear(SystemEventFlagsHandle, WIFI_CONNECTED_FLAG);

            if (ESP8266_CommandOK("AT+CWMODE=1\r\n", NULL, 3000U))
            {
                connected = ESP8266_CommandOK(join_cmd, NULL, 25000U);
            }
        }

        if (connected != 0U)
        {
            (void)osEventFlagsSet(SystemEventFlagsHandle, WIFI_CONNECTED_FLAG);

            EnvironmentSample latest;
            if (osMessageQueueGet(SensorToWiFiQueueHandle, &latest,
                                  NULL, 0U) == osOK)
            {
                while (osMessageQueueGet(SensorToWiFiQueueHandle, &latest,
                                         NULL, 0U) == osOK)
                {
                    /* 读到队列里最新的一组。 */
                }

                (void)ESP8266_UploadEnvironmentWithLight(
                    ENV_SERVER_IP,
                    latest.temperature_x10,
                    latest.humidity_x10,
                    latest.pressure_x10,
                    latest.light_x10);
            }
        }

        osDelay(3000U);
    }
    /* USER CODE END WiFi_Task */
}


/* USER CODE BEGIN Header_Monitor_Task */
/**
* @brief Function implementing the MonitorTask thread.
* @param argument: Not used
* @retval None
*/
/* USER CODE END Header_Monitor_Task */
void Monitor_Task(void *argument)
{
  /* USER CODE BEGIN Monitor_Task */
  /* Infinite loop */
  for(;;)
  {
    osDelay(1);
  }
  /* USER CODE END Monitor_Task */
}

/* Private application code --------------------------------------------------*/
/* USER CODE BEGIN Application */

/* USER CODE END Application */

