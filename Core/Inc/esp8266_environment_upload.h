#ifndef ESP8266_ENVIRONMENT_UPLOAD_H
#define ESP8266_ENVIRONMENT_UPLOAD_H

#include <stdint.h>

/* Call from WiFi_Task to keep USART1 access serialized.
 * Returns 1 after an AT OK and an optional matching response prefix.
 */
uint8_t ESP8266_CommandOK(const char *command, const char *required_prefix,
                         uint32_t timeout_ms);

/* The readings use tenths of °C, %RH and hPa. INT32_MIN means missing.
 * Returns 1 when the receiver at server_ip:8080 replies with HTTP 200.
 */
uint8_t ESP8266_UploadEnvironment(const char *server_ip,
                                  int32_t temperature_x10, int32_t humidity_x10,
                                  int32_t pressure_x10);

/* Also sends illuminance in tenths of a lux when light_x10 is available. */
uint8_t ESP8266_UploadEnvironmentWithLight(const char *server_ip,
                                           int32_t temperature_x10, int32_t humidity_x10,
                                           int32_t pressure_x10, int32_t light_x10);

#endif
