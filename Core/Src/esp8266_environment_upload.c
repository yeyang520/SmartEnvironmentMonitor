#include "esp8266_environment_upload.h"
#include "cmsis_os2.h"
#include "usart.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Shared by consecutive transactions in WiFi_Task. */
static uint8_t esp8266_rx[512];

uint8_t ESP8266_CommandOK(const char *cmd, const char *required,
                                uint32_t timeout_ms)
{
    char line[32];
    size_t line_len = 0;
    size_t read_pos = 0;
    uint8_t matched = (required == NULL);
    uint8_t ok = 0U;

    if (HAL_UART_Receive_DMA(&huart1, esp8266_rx, sizeof(esp8266_rx)) != HAL_OK)
    {
        return 0U;
    }
    if (HAL_UART_Transmit(&huart1, (const uint8_t *)cmd,
                          (uint16_t)strlen(cmd), 1000U) != HAL_OK)
    {
        goto finish;
    }

    const uint32_t start = HAL_GetTick();
    while (HAL_GetTick() - start < timeout_ms)
    {
        size_t write_pos = sizeof(esp8266_rx) - __HAL_DMA_GET_COUNTER(huart1.hdmarx);
        write_pos %= sizeof(esp8266_rx);

        while (read_pos != write_pos)
        {
            char ch = (char)esp8266_rx[read_pos];
            read_pos = (read_pos + 1U) % sizeof(esp8266_rx);

            if (ch == '\n')
            {
                line[line_len] = '\0';
                if (strcmp(line, "OK") == 0)
                {
                    ok = matched;
                    goto finish;
                }
                if (strcmp(line, "ERROR") == 0 || strcmp(line, "FAIL") == 0)
                {
                    goto finish;
                }
                if (required != NULL && strncmp(line, required, strlen(required)) == 0)
                {
                    matched = 1U;
                }
                line_len = 0U;
            }
            else if (ch != '\r' && line_len < sizeof(line) - 1U)
            {
                line[line_len++] = ch;
            }
        }

        osDelay(10U);
    }

finish:
    (void)HAL_UART_AbortReceive(&huart1);
    return ok;
}

static void ESP8266_FormatTenths(char text[16], int32_t value)
{
    if (value == INT32_MIN)
    {
        memcpy(text, "null", sizeof("null"));
        return;
    }

    uint32_t magnitude = (uint32_t)(value < 0 ? -value : value);
    (void)snprintf(text, 16, "%s%lu.%lu", value < 0 ? "-" : "",
                   (unsigned long)(magnitude / 10U),
                   (unsigned long)(magnitude % 10U));
}

/* Keep DMA running across the CIPSEND prompt, request and response. */
static uint8_t ESP8266_ExchangeHttp(const char *request, uint16_t request_len)
{
    char cmd[24];
    char line[64];
    char http_start[13];
    size_t read_pos = 0;
    size_t line_len = 0;
    size_t http_len = 0;
    unsigned long data_left = 0;
    uint8_t sent = 0U;
    uint8_t ok = 0U;
    uint32_t timeout = 3000U;

    int cmd_len = snprintf(cmd, sizeof(cmd), "AT+CIPSEND=%u\r\n",
                           (unsigned int)request_len);
    if (cmd_len <= 0 || (size_t)cmd_len >= sizeof(cmd) ||
        HAL_UART_Receive_DMA(&huart1, esp8266_rx, sizeof(esp8266_rx)) != HAL_OK)
    {
        return 0U;
    }
    if (HAL_UART_Transmit(&huart1, (const uint8_t *)cmd,
                          (uint16_t)cmd_len, 1000U) != HAL_OK)
    {
        goto finish;
    }

    uint32_t start = HAL_GetTick();
    while (HAL_GetTick() - start < timeout)
    {
        size_t write_pos = sizeof(esp8266_rx) - __HAL_DMA_GET_COUNTER(huart1.hdmarx);
        write_pos %= sizeof(esp8266_rx);
        while (read_pos != write_pos)
        {
            char ch = (char)esp8266_rx[read_pos];
            read_pos = (read_pos + 1U) % sizeof(esp8266_rx);

            if (data_left != 0U)
            {
                http_start[http_len++] = ch;
                --data_left;
                if (http_len == sizeof(http_start))
                {
                    ok = memcmp(http_start, "HTTP/1.0 200 ", sizeof(http_start)) == 0 ||
                         memcmp(http_start, "HTTP/1.1 200 ", sizeof(http_start)) == 0;
                    goto finish;
                }
                continue;
            }

            if (!sent && ch == '>')
            {
                if (HAL_UART_Transmit(&huart1, (const uint8_t *)request,
                                      request_len, 1000U) != HAL_OK)
                {
                    goto finish;
                }
                sent = 1U;
                line_len = 0U;
                start = HAL_GetTick();
                timeout = 6000U;
                continue;
            }

            if (sent && ch == ':' && line_len > 5U &&
                memcmp(line, "+IPD,", 5U) == 0)
            {
                line[line_len] = '\0';
                char *end;
                data_left = strtoul(line + 5, &end, 10);
                if (end == line + 5 || (*end != '\0' && *end != ',') ||
                    data_left == 0U)
                {
                    goto finish;
                }
                line_len = 0U;
                continue;
            }

            if (ch == '\n')
            {
                line[line_len] = '\0';
                if (strcmp(line, "ERROR") == 0 || strcmp(line, "FAIL") == 0 ||
                    strcmp(line, "SEND FAIL") == 0 || strcmp(line, "CLOSED") == 0)
                {
                    goto finish;
                }
                line_len = 0U;
            }
            else if (ch != '\r' && (ch != ' ' || line_len != 0U) &&
                     line_len < sizeof(line) - 1U)
            {
                line[line_len++] = ch;
            }
        }

        osDelay(10U);
    }

finish:
    (void)HAL_UART_AbortReceive(&huart1);
    return ok;
}

uint8_t ESP8266_UploadEnvironmentWithLight(const char *server_ip,
                                           int32_t temperature_x10, int32_t humidity_x10,
                                           int32_t pressure_x10, int32_t light_x10)
{
    static char request[320];
    char connect_cmd[64];
    char body[128];
    char temperature[16];
    char humidity[16];
    char pressure[16];
    char light[16] = "";
    const char *light_key = "";

    ESP8266_FormatTenths(temperature, temperature_x10);
    ESP8266_FormatTenths(humidity, humidity_x10);
    ESP8266_FormatTenths(pressure, pressure_x10);
    if (light_x10 != INT32_MIN)
    {
        ESP8266_FormatTenths(light, light_x10);
        light_key = ",\"light_lux\":";
    }

    int body_len = snprintf(body, sizeof(body),
        "{\"temperature_c\":%s,\"humidity_rh\":%s,\"pressure_hpa\":%s%s%s}",
        temperature, humidity, pressure, light_key, light);
    if (body_len <= 0 || (size_t)body_len >= sizeof(body))
    {
        return 0U;
    }

    int request_len = snprintf(request, sizeof(request),
        "POST /readings HTTP/1.0\r\n"
        "Host: %s:8080\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: %u\r\n"
        "Connection: close\r\n\r\n"
        "%s",
        server_ip, (unsigned int)body_len, body);
    int connect_len = snprintf(connect_cmd, sizeof(connect_cmd),
                               "AT+CIPSTART=\"TCP\",\"%s\",8080\r\n", server_ip);
    if (request_len <= 0 || (size_t)request_len >= sizeof(request) ||
        connect_len <= 0 || (size_t)connect_len >= sizeof(connect_cmd) ||
        !ESP8266_CommandOK("AT+CIPMUX=0\r\n", NULL, 1500U))
    {
        return 0U;
    }

    uint8_t ok = 0U;
    if (ESP8266_CommandOK(connect_cmd, NULL, 8000U))
    {
        ok = ESP8266_ExchangeHttp(request, (uint16_t)request_len);
    }
    (void)ESP8266_CommandOK("AT+CIPCLOSE\r\n", NULL, 1500U);
    return ok;
}

uint8_t ESP8266_UploadEnvironment(const char *server_ip,
                                  int32_t temperature_x10, int32_t humidity_x10,
                                  int32_t pressure_x10)
{
    return ESP8266_UploadEnvironmentWithLight(server_ip, temperature_x10,
                                              humidity_x10, pressure_x10, INT32_MIN);
}
