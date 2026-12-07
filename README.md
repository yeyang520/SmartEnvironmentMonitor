# SmartEnvironmentMonitor · STM32 无线环境监测

基于 STM32F103C8T6 和 FreeRTOS 的环境监测终端，采集温度、湿度、气压和光照，在 OLED 上显示读数。ESP8266 通过 Wi-Fi 将数据上传到电脑，网页仪表盘展示实时读数和历史趋势。

## 展示

* 元器件

![](F:\my_dream\data\SmartEnvironmentMonitor\images\device.jpg)

* 运行

![](F:\my_dream\data\SmartEnvironmentMonitor\images\run.jpg)

* 网页监控

![](F:\my_dream\data\SmartEnvironmentMonitor\images\monitor.png)

## 硬件

| 模块 | 型号 | 用途与接口 |
| --- | --- | --- |
| 主控开发板 | STM32F103C8T6 | 72 MHz，运行 FreeRTOS |
| 温湿度传感器 | AHT20 | 温度（°C）、相对湿度（%RH），I²C 地址 `0x38` |
| 气压传感器 | BMP280 | 气压（hPa），固件使用 I²C 地址 `0x77` |
| 光照传感器 | BH1750 | 照度（lx），固件尝试 I²C 地址 `0x23` 和 `0x5C` |
| 显示屏 | 1.3 英寸 SSD1315 OLED，128 × 64 | 显示环境读数和 Wi-Fi 状态，I²C 地址 `0x3C` |
| Wi-Fi 模块 | ESP8266 ESP-01S + ESP-01 Adapter V1.0（V1691） | 通过 USART 接收 AT 指令，连接 2.4 GHz 热点 |
| 烧录器 | ST-LINK V2 | 通过 SWD 烧录固件 |

AHT20 和 BMP280 使用同一块组合模块。表中 I²C 地址均为 7 位地址。

| 接口 | STM32 引脚 | 连接 |
| --- | --- | --- |
| I²C1 · 100 kHz | `PB6`（SCL）、`PB7`（SDA） | AHT20、BMP280、BH1750、OLED 并联 |
| USART1 · 115200 baud | `PA9`（TX）、`PA10`（RX） | `PA9 → ESP8266 RX`，`PA10 ← ESP8266 TX` |
| SWD | `PA13`（SWDIO）、`PA14`（SWCLK） | ST-LINK 对应信号同名连接 |
| 板载 LED | `PC13` | 低电平点亮 |

各外设和烧录器与 STM32 共地。

## 技术栈

- **固件** · C、STM32 HAL、FreeRTOS。采集、OLED 刷新和 Wi-Fi 上传分别在独立任务中执行，用消息队列传递读数，用互斥锁协调 I²C 总线访问。
- **通信** · USART DMA 接收、ESP8266 AT 指令、HTTP `POST /readings`。
- **电脑端** · Python 接收服务、SQLite 数据库、原生 HTML/CSS/JavaScript 仪表盘。
- **开发工具** · STM32CubeMX、VS Code、CMake、Ninja、Arm GNU Toolchain。

## 快速运行

1. 在 `Core/Src/freertos.c` 中填入热点名称与密码，把 `ENV_SERVER_IP` 改为接收电脑在该网络上的 IPv4 地址。
2. 在仓库根目录运行以下命令，再用 ST-LINK 将 `build/Debug/SmartEnvironmentMonitor.elf` 烧录到开发板。

   ```powershell
   cmake --preset Debug
   cmake --build --preset Debug
   ```

3. 在电脑上启动接收程序，浏览器打开 [http://127.0.0.1:8080/](http://127.0.0.1:8080/) 查看仪表盘。

   ```powershell
   py .\front\environment_dashboard\environment_receiver.py
   ```

