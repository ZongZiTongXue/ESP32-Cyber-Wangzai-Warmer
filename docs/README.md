# 旺仔暖手罐 Pro · 固件技术文档

- 硬件：PCB 3.0.0
- 固件：3.2.6
- 主控：ESP32-C3，4MB Flash
- 框架：ESP-IDF 6.1 + FreeRTOS
- 电池：2S 锂电，标称 5200mAh

本仓库是 3.0 硬件对应的 ESP-IDF 固件工程，网页后台前端已经内嵌在 `main/www/`，随固件一起编译。

## 仓库结构

```text
main/                 固件源码
main/www/             网页后台前端（内嵌进固件）
components/u8g2/      OLED 图形库
managed_components/   cJSON、esp_websocket_client
docs/                 技术文档
tools/                本地预览 / 云端模拟脚本
variants/             2.8.9 / 2.5.6 板型 board.h
CMakeLists.txt        工程入口、PROJECT_VER
partitions.csv        4MB Flash 分区表
sdkconfig*            ESP-IDF 配置
dependencies.lock     组件依赖锁定
THIRD_PARTY_NOTICES.md 第三方组件许可证
```

## 快速开始

推荐使用 **VSCode + ESP-IDF 扩展**：

1. 安装 VSCode 和 Espressif 的 **ESP-IDF** 扩展
2. 在扩展里选择 ESP-IDF 6.1 的安装路径，让扩展完成工具链配置
3. 用 VSCode 打开本工程根目录（不要打开它的上级目录）
4. 目标选择 `esp32c3`，执行 Build / Flash / Monitor

命令行等价方式：

```powershell
idf.py set-target esp32c3
idf.py build
idf.py -p COMx flash monitor
```

详细说明见 [构建与烧录](构建与烧录.md)。

> 路径提示：ESP-IDF 在 Windows 下对中文路径兼容不好，本地构建时工程所在完整路径尽量只用英文。

## 文档

| 文档 | 内容 |
|---|---|
| [硬件说明](硬件说明.md) | 引脚、供电、加热回路、传感器、3.0 PCB 安全设计、板型兼容 |
| [固件功能](固件功能.md) | 按键、控温、电量预测、充电联锁、直驱、定时预约、故障保护、OLED、WEB |
| [构建与烧录](构建与烧录.md) | 编译环境、目录、分区表、NVS、板型切换、OTA |
| [网页与云端](网页与云端.md) | 网页接口、云端 WebSocket 协议、天气与 OTA |

## 关键参数一览

| 项目 | 值 |
|---|---|
| 满电 / 低电 | 8.30V / 6.30V（2S） |
| 低压停止 / 禁止 / 关机 | 6300 / 6100 / 5800 mV（可配置） |
| 目标温度 | 默认目标 40℃；可设范围 0–上限；上限默认 46℃，高级设置可调 30–55℃ |
| 主温度 / 电池温度 | DS18B20，GPIO5 / GPIO2 |
| 过温断电 | 主温度或电池温度 >53℃ 持续 3 秒 |
| 电池加热上限 | 默认 45℃，高级设置可调 -15–50℃ |
| 主控温度上限 | 默认 65℃，高级设置可调 40–100℃，超限 1 秒提示、15 秒断电 |
| 加热 PWM | GPIO10，20kHz |
| 加热异常灵敏度 | 1–10，默认 3 |

## 硬件版本

| 板型 | 说明 | OTA 标记 |
|---|---|---|
| 3.0.0 | 当前版本，电池仓 DS18B20 | `WZ-HW-3.0.0` |
| 2.8.9 | 同一套引脚，无电池温度 | `WZ-HW-2.8.9` |
| 2.5.6 | 旧 PCB，加热 GPIO6 | `WZ-HW-2.5.6` |

板型切换方式见 [构建与烧录](构建与烧录.md) 的第 5 节。

## 说明

当前 `sdkconfig` 保留 3.0 调试固件默认设置：`CONFIG_WANGZAI_DEBUG_DEFAULT=y`（调试模式下故障只记录、不锁定）。正式使用前应在网页高级设置中关闭调试模式，或把该选项改为 `n` 后重新构建。
