# 旺仔暖手罐 Pro · 固件技术文档

- 硬件：PCB 3.0.0
- 固件：3.3.2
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
images/               README 使用的图片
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
| [硬件说明](硬件说明.md) | 引脚、供电、加热回路、传感器、3.0 PCB 安全设计 |
| [固件功能](固件功能.md) | 按键、控温、电量预测、充电联锁、直驱、定时预约、故障保护、OLED、WEB |
| [构建与烧录](构建与烧录.md) | 编译环境、目录、分区表、NVS、OTA |
| [网页与云端](网页与云端.md) | 网页接口、云端 WebSocket 协议、天气与 OTA |

## 关键参数一览

| 项目 | 值 |
|---|---|
| 满电 / 低电 | 8.40V / 6.30V（2S） |
| 过压保护 | 默认超过 8.50 V 立即停热，降至 8.40 V 或以下解除 |
| 功率限制 | 温控页默认 18 W，按放电总功率反馈调节 |
| Wi-Fi 发射上限 | 默认 20 dBm，热点与联网共用 |
| 低压停止 / 禁止 / 关机 | 6300 / 6100 / 6000 mV（可配置） |
| 目标温度 | 默认目标 40℃；可设范围 0–上限；上限默认 45℃，高级设置可调 30–55℃ |
| 主温度 / 电池温度 | DS18B20，GPIO5 / GPIO2 |
| 过温断电 | 主温度或电池温度 >53℃ 持续 3 秒 |
| 电池加热上限 | 默认 45℃，高级设置可调 -15–50℃ |
| 主控温度上限 | 默认 65℃，高级设置可调 40–100℃，超限 1 秒提示、15 秒断电 |
| 加热 PWM | GPIO10，20kHz |
| 加热异常灵敏度 | 1–10，默认 3 |

降至 6.30 V 时默认暂停联网和自动闪灯，回升至 6.40 V 持续 5 秒后允许联网。低于 6.00 V 时开机和运行中均直接请求断电。高级设置支持电流采样方向切换。完整镜像与网页升级的适用版本见[构建与烧录](构建与烧录.md)。

## 硬件版本

当前硬件：PCB 3.0.0，OTA 标记 `WZ-HW-3.0.0`。

## 说明

3.0 构建默认关闭调试模式（故障会正常锁定）。需要调试时可在“网页后台 → 高级设置”中手动开启 `debug_mode`。
