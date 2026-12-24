<div align="center">

# 🔥 旺仔暖手罐 Pro 🔥
### 伪装成未开封旺仔牛奶的赛博朋克智能暖手宝 ✨

**当前版本：PCB 3.0.0 · 固件 3.3.2**

> *外表是可可爱爱的童年回忆，内心是硬核极客的赛博浪漫。*

[![开源协议: 知识共享 署名-非商业性使用-相同方式共享 4.0](https://img.shields.io/badge/开源协议-CC%20BY--NC--SA%204.0-orange.svg?style=for-the-badge)](https://creativecommons.org/licenses/by-nc-sa/4.0/)
[![开发框架: 纯血 ESP-IDF](https://img.shields.io/badge/开发框架-ESP--IDF-blue.svg?style=for-the-badge)](https://idf.espressif.com/)
[![主控芯片: ESP32-C3](https://img.shields.io/badge/主控芯片-ESP32--C3-red.svg?style=for-the-badge)](https://www.espressif.com/)
[![打样平台: 嘉立创 EDA](https://img.shields.io/badge/打样平台-嘉立创EDA-green.svg?style=for-the-badge)](https://oshwhub.com/6e6e/project_sbduyujy)


<img src="./images/旺仔暖手罐开源项目封面.jpg" alt="旺仔暖手罐 Pro" width="600" style="border-radius: 15px; margin: 20px 0; box-shadow: 0 4px 8px rgba(0,0,0,0.2);">

</div>

---

## 📢 [固件 3.3.2 更新公告](https://github.com/ZongZiTongXue/ESP32-Cyber-Wangzai-Warmer/releases/tag/3.3.2)

**本版本合并了 3.3.1 的功能升级与 3.3.2 的界面修复。** 适用于 PCB 3.0.0，v3.2.6 可直接网页 OTA 升级。两份固件都已经发布到 [GitHub Release 3.3.2](https://github.com/ZongZiTongXue/ESP32-Cyber-Wangzai-Warmer/releases/tag/3.3.2)。

### 🌡️ 温控、电源与安全

- 默认目标温度为 40℃，默认最高温度为 45℃。高级设置可配置最高温度，范围为 30–55℃。
- 固件保留 53℃ 硬件温度保护，主控温度、电池温度、过流、漏电、加热失控和充电联锁继续生效。
- 默认输出功率限制为 18 W，温控页仍可选择关闭限制或设置 1–30 W。
- 2S 电池过压保护默认阈值为 8.50 V。低压分为停止加热、禁止重新加热和 6.00 V 自动关机三个档位。
- 低压暂停联网、低压预警期间不自动闪灯，恢复电压后按原配网状态恢复网络。
- Wi-Fi 发射功率默认使用最高档 20 dBm。高级设置支持电流采样方向反向、补偿、传感器采样等级和故障检测灵敏度。
- 支持电池温度上限、主控温度上限、充电时禁止加热、直驱模式、定时关机和预约加热。

### 🧩 模式与交互

- 新增简易模式，包含开机自启动和简易调温。开启后可在主界面使用 K1/K2 以 1℃ 步进调温，长按功能保持不变。
- 简易模式的风险提示重新整理，重要内容使用醒目的红色和加粗样式。
- 新增异常闪光灯警示开关，默认开启，并支持交替闪烁、同步闪烁和呼吸灯模式。
- 启动界面加入设备名称、初始化提示、进度条和最多两句自定义文本，最长约 2 秒完成。
- 网页后台名称与 OLED 标题分开保存，默认短名称为 **旺仔暖手罐 Pro**，长名称不会再挤压标题布局。
- 关于页面固定作者与冒号位置，右侧网址独立滚动，间距和滚动起点更稳定。
- 温度曲线叠加功率曲线，左右使用不同纵坐标，便于观察加热响应。

### 🌐 网页后台与日志

- 高级设置下拉框改为自绘菜单，支持触摸、键盘方向键和 Esc 操作。
- 日志导出支持故障日志、运行日志、错误日志和调试日志。取消下载后可以再次导出，文件名自动加入时间戳，避免浏览器缓存旧文件。
- 调试模式可记录更多传感器、功率、按键、网络和故障数据，方便排查问题。
- 网页 OTA 与完整刷入继续分开提供，固件内容一致，使用路径不同。

### 📦 下载方式

- 🌐 **网页 OTA 更新**。v3.2.6 或同板型旧版本请下载 [Wangzai_HandWarmer_3.0.0_3.3.2_OTA_ONLY.bin](https://github.com/ZongZiTongXue/ESP32-Cyber-Wangzai-Warmer/releases/download/3.3.2/Wangzai_HandWarmer_3.0.0_3.3.2_OTA_ONLY.bin)。
- 🛠️ **完整刷入**。全新芯片或需要重刷分区时请下载 [Wangzai_HandWarmer_3.0.0_3.3.2_FULL_0x0000.bin](https://github.com/ZongZiTongXue/ESP32-Cyber-Wangzai-Warmer/releases/download/3.3.2/Wangzai_HandWarmer_3.0.0_3.3.2_FULL_0x0000.bin)，从地址 0x0000 写入。

完整刷入会覆盖已有 NVS 配置。OTA 文件只能上传到网页升级页面，不能从地址 0 烧录。两个 ZIP 包内附带说明和 SHA-256 校验文件。

> 💖 这次把 3.3.1 的大功能升级和 3.3.2 的细节打磨放进同一个正式版本，感谢大家的测试和反馈！

---

## 🎯 一、项目简介：这个冬天，你必须拥有！

这不仅仅是一个普通的暖手宝，这是一场极致的“反差萌”与“硬核科技”的碰撞。外观上，它是一罐**未开封**的旺仔牛奶（完美保留了顶部的拉环，甚至能骗过你的同学）；而底部，则是一整块定制的红色沉金 PCB 充当交互面板。

本项目基于 **ESP32-C3** 与 **原生纯血 ESP-IDF** 开发，采用“定制控制 PCB + 外围功能模块”的架构。内置 2S 动力电池供电，搭配硅胶发热线实现全局均匀加热。自带 OLED 屏幕、Web 物联网后台、OTA 升级以及极其变态的六重安全冗余。

> 💡 **“当同学以为你要喝奶，你却悄悄连上 WiFi 开启了智控加热……”**
> 摆件、暖手、赛博玩具，这个寒冷的冬天，桌面上放一罐硬核的“未开封旺仔”，你就是整条街最靓的极客！

---

## ✨ 二、核心亮点：不只是暖手，更是艺术品

- 🥤 **极致伪装**：底部 PCB 完美嵌合，保留原厂顶盖，放在桌面上完美隐蔽，随时准备给不知情的同学一点小小的赛博震撼。
- 🔧 **硬核定制**：红色阻焊 + 沉金工艺面板；独创**垂直插槽式 Type-C**，严丝合缝且不凸出；隐藏式背光 LED 透光设计，正面看不到一颗灯珠。
- 🧠 **三种智控算法**：像变频空调一样聪明！提供 `实时`（粗暴开关）、`回差`（区间恒温）、`智控`（PID 连续调功）三种温控模式，告别死板温差。
- 🖥️ **豪华物联交互**：自带 OLED 屏幕菜单。支持局域网 Web 后台管理、实时功率采集、定时预约、故障日志查询与 Web OTA 一键升级。
- 🛠️ **极客模块化**：电源、充电、采集等功能采用标准模块，大幅降低复刻门槛，小白也能轻松组装，方便排查与维护。
- 🔋 **变态级安全冗余**：DS18B20 独立温控、MOS 下拉防死机、充电联锁保护、软件闭环异常检测……比微波炉还惜命。

### 🖥️ 局域网 Web 后台一览

无需安装 App，连接 Wi-Fi 后即可在浏览器中查看实时温度曲线、电压/电流/功率、电池状态与固件版本，并支持定时、温控参数与 OTA 升级。

<div align="center">
  <img src="./images/旺仔暖手罐网页后台图片.png" alt="旺仔暖手罐 Pro Web 后台面板" width="90%" style="border-radius: 12px; margin: 10px 0; box-shadow: 0 4px 10px rgba(0,0,0,0.2);">
</div>

---

## 📸 三、实物展示

<div align="center">
  <img src="./images/旺仔暖手罐 Pro_实物图-竖着摆放.jpg" alt="整机外观" width="46%" style="border-radius: 12px; margin: 6px;">
  <img src="./images/旺仔暖手罐 Pro-插着充电线.jpg" alt="充电与接口" width="46%" style="border-radius: 12px; margin: 6px;">
  <br>
  <img src="./images/旺仔暖手罐 Pro-双电芯图片.jpg" alt="内部双电芯结构" width="46%" style="border-radius: 12px; margin: 6px;">
  <img src="./images/3D_ESP32-C3 旺仔暖手罐 3.0 Pro_底面.png" alt="PCB 背面设计" width="46%" style="border-radius: 12px; margin: 6px;">
</div>

---

## 🧩 四、硬件架构与模块解析

为了让大家能清晰地了解这个“赛博小炸弹”的内部，项目采用了模块化设计，核心硬件如下：

- 🧠 **主控核心**：ESP32-C3 模组，负责所有逻辑、屏幕驱动与 Web 服务。
- 🔋 **动力源泉**：2S 串联的 21700 动力电池（亿纬 58E），总电压 8.4V，容量扎实不虚标。
- ⚡ **供电管理**：独立 2S Type-C 充电模块 + 稳压模块 + 自锁电源开关模块。
- 📊 **数据采集**：INA219 模块（负责电压电流功率采集），DS18B20 数字温度传感器（主加热区与电池表面独立测温）。
- 🔥 **发热组件**：约 5m 硅胶发热线（阻值约 3Ω），配合导热硅胶绕在内壁，全局均匀发热。
- 💡 **交互外设**：0.96 寸 OLED 屏幕，K1、K2、POWER 实体按键。

---

## 🛡️ 五、六重安全防线（极其重要）

> ⚠️ **涉及大功率发热与锂电池，安全绝不开玩笑！**

默认按电池放电总功率限制到 18 W，可在温控页调整。2S 满电参考值为 8.40 V，默认超过 8.50 V 立即停热。
1. **物理防线**：发热丝主回路可按结构串联机械式温控器，制作前请确认所用硬件是否包含并正确安装。
2. **硬件防线**：MOS 管栅极加入 10K 下拉电阻，即使单片机死机悬空，也能强制关断加热。
3. **测温防线**：采用数字温度传感器 DS18B20，拒绝 NTC 模拟量漂移，且带独立电池测温。
4. **软件防线**：稳定占空比下持续检测加热电流，先暂停 2 秒复测，再次确认无电流后记 E03 并停止加热；同时监测漏电、过流、过压与失控电流。
5. **逻辑防线**：默认充电时禁止加热，防止边充边放导致热失控；低电压自动停止加热并关机。
6. **物理绝缘**：内部模块与电池之间采用青稞纸绝缘隔离，外围包裹隔热棉。

---

## 📂 六、仓库目录结构

本项目采用标准的 ESP-IDF 工程结构，并整合了硬件开源资料：

```text
ESP32-Cyber-Wangzai-Warmer/
├── components/u8g2/       # OLED 图形库
├── docs/                  # 硬件、固件、构建、网页与云端文档
├── images/                # README 配图
├── main/                  # 固件源码（温控、Web、UI 等）
│   └── www/               # 网页后台前端
├── managed_components/    # cJSON、esp_websocket_client
├── tools/                 # 本地预览与云端模拟脚本
├── CMakeLists.txt         # 工程构建配置
├── partitions.csv         # 分区表
├── sdkconfig              # 当前工程配置
├── sdkconfig.defaults     # 默认配置
├── dependencies.lock      # 组件依赖锁定
├── THIRD_PARTY_NOTICES.md # 第三方组件许可说明
├── README.md
└── LICENSE
```
*(📌 硬件资料（原理图、Gerber、BOM、3D 模型）请见嘉立创开源工程；固件 bin 发布在 GitHub Releases)*

---

## 🚀 七、快速开始

### 1. 硬件打样与采购
> 🛒 **PCB 打样与元件采购请移步嘉立创开源广场！**
- 🔗 **[点击此处跳转嘉立创开源工程](https://oshwhub.com/6e6e/project_sbduyujy)**
- 请根据嘉立创开源工程附件中的 BOM 准备外围模块（Type-C 充电模块、稳压模块、INA219、2S 动力电池等）。

### 2. 固件编译与烧录
请确保本地已安装 **ESP-IDF 6.1** 环境，推荐使用 **VSCode + ESP-IDF 扩展**；详细步骤见 [docs/构建与烧录.md](./docs/构建与烧录.md)。

```bash
# 1. 克隆仓库
git clone https://github.com/ZongZiTongXue/ESP32-Cyber-Wangzai-Warmer.git
cd ESP32-Cyber-Wangzai-Warmer

# 2. 设置目标芯片
idf.py set-target esp32c3

# 3. 编译并烧录
idf.py build flash monitor
```

请先停止加热并保持供电稳定。从 [3.3.2 发布页](https://github.com/ZongZiTongXue/ESP32-Cyber-Wangzai-Warmer/releases/tag/3.3.2) 或下表下载适合的 `.bin`。GitHub 自动生成的 Source code 压缩包只含源码。

| 用途 | 固件直达下载 | 操作 |
| --- | --- | --- |
| 从 3.2.6 网页直升 3.3.2 | [`Wangzai_HandWarmer_3.0.0_3.3.2_OTA_ONLY.bin`](https://github.com/ZongZiTongXue/ESP32-Cyber-Wangzai-Warmer/releases/download/3.3.2/Wangzai_HandWarmer_3.0.0_3.3.2_OTA_ONLY.bin) | 设置 → 系统升级，上传后等待自动重启 |
| 空白芯片首次烧录或 USB 重刷 | [`Wangzai_HandWarmer_3.0.0_3.3.2_FULL_0x0000.bin`](https://github.com/ZongZiTongXue/ESP32-Cyber-Wangzai-Warmer/releases/download/3.3.2/Wangzai_HandWarmer_3.0.0_3.3.2_FULL_0x0000.bin) | 从 `0x0000` 写入，ESP32-C3 / 4 MB / DIO / 80 MHz |

3.2.6 的网页不能接收完整镜像。两条路径均可直接到 3.3.2，无需中间版本。升级完成后，后续相同板型、相同分区布局的通用固件可同时用于网页 OTA 和首次烧录。

**从地址 0 写入完整镜像会覆盖设备配置。** 已有设备要保留设置请走网页 OTA。旧版关闭限功率的设置会迁移到 18 W，原有 1–30 W 设置保留。详细步骤见[构建与烧录](./docs/构建与烧录.md)。

---

## 🔗 八、相关链接与交流群

- 🌐 **项目官网**：[Wznsg.DIY.zztxa.Top](https://wznsg.diy.zztxa.top/)
- 🛒 **嘉立创开源工程**：[https://oshwhub.com/6e6e/project_sbduyujy](https://oshwhub.com/6e6e/project_sbduyujy)
- 📖 **完整制作文档（飞书）**：[点击查看](https://kcn80f4hacgs.feishu.cn/docx/YdXhdNaEZo2YT7xtADtcGgSNnwo)
- 🎬 **抖音视频演示**：[点击查看](https://v.douyin.com/594FZgdzlII/)
- 🧱 **3D 打印保护盖模型**：[MakerWorld](https://makerworld.com.cn/zh/models/3467756-wang-zi-nuan-shou-guan-di-bu-bao-hu-gai#profileId-4115462)
- 📱 **作者抖音**：[[粽子同学]](https://v.douyin.com/sc-nSrERCwY/)
- 🏠 **作者主页**：[www.zztxa.top](https://www.zztxa.top)
- 📦 **固件下载**：[GitHub Releases](https://github.com/ZongZiTongXue/ESP32-Cyber-Wangzai-Warmer/releases)
- 💬 **极客交流群**：QQ群 `1132515998` | 抖音群 `963609075856`

### 🌐 项目官网预览

完整功能说明、制作教程、资料下载与最新动态都会在项目官网持续更新：

<div align="center">
  <img src="./images/旺仔暖手罐官网宣传图.png" alt="旺仔暖手罐 Pro 项目官网预览" width="90%" style="border-radius: 12px; margin: 10px 0; box-shadow: 0 4px 10px rgba(0,0,0,0.2);">
</div>

---

## 📜 九、开源许可与免责声明

- **📝 开源许可证**：本项目采用 **[CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/)** 协议。
  **⚠️ 严禁任何形式的商业用途（包括但不限于批量生产销售、打包售卖套件）。** 创作不易，请尊重 17 岁创作者的劳动成果。
- **🛡️ 免责声明**：本作品仅供电子技术交流与学习。请务必使用正规 3C 动力电芯，做好绝缘与保护。因复刻者操作不当、盲目改装导致的任何财产损失或人身伤害，原作者不承担任何连带责任。

---

## 📈 十、Star 趋势图

如果这个项目让你觉得有点意思，或者在这个冬天给了你一丝灵感，欢迎点个 ⭐ Star 支持一下！
<div align="center">
  <a href="https://star-history.com/#ZongZiTongXue/ESP32-Cyber-Wangzai-Warmer&Date">
    <img src="https://api.star-history.com/svg?repos=ZongZiTongXue/ESP32-Cyber-Wangzai-Warmer&type=Date" alt="Star History Chart" width="600">
  </a>
</div>

---
*❤️ 由 17 岁的 [粽子同学](https://github.com/ZongZiTongXue) 用热爱打造。* 
*如果你也喜欢硬核整活，欢迎点个 Star 或分享给你的朋友！*
