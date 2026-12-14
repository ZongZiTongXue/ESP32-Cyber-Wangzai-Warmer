<div align="center">

# 🔥 旺仔暖手罐 Pro 🔥
### 伪装成未开封旺仔牛奶的赛博朋克智能暖手宝 ✨

> *外表是可可爱爱的童年回忆，内心是硬核极客的赛博浪漫。*

[![开源协议: 知识共享 署名-非商业性使用-相同方式共享 4.0](https://img.shields.io/badge/开源协议-CC%20BY--NC--SA%204.0-orange.svg?style=for-the-badge)](https://creativecommons.org/licenses/by-nc-sa/4.0/)
[![开发框架: 纯血 ESP-IDF](https://img.shields.io/badge/开发框架-ESP--IDF-blue.svg?style=for-the-badge)](https://idf.espressif.com/)
[![主控芯片: ESP32-C3](https://img.shields.io/badge/主控芯片-ESP32--C3-red.svg?style=for-the-badge)](https://www.espressif.com/)
[![打样平台: 嘉立创 EDA](https://img.shields.io/badge/打样平台-嘉立创EDA-green.svg?style=for-the-badge)](https://oshwhub.com/)


<img src="./images/旺仔暖手罐开源项目封面.jpg" alt="旺仔暖手罐 Pro" width="600" style="border-radius: 15px; margin: 20px 0; box-shadow: 0 4px 8px rgba(0,0,0,0.2);">

</div>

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
- 🧠 **三种智控算法**：像变频空调一样聪明！提供 `实时`（粗暴开关）、`回差`（区间恒温）、`智控`（非线性平滑逼近）三种温控模式，告别死板温差。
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

在 20W 的加热功率面前，我们给这颗电池上了极其严密的保护：
1. **物理防线**：发热丝主回路串联机械式温控器，一旦超温物理断电。
2. **硬件防线**：MOS 管栅极加入 10K 下拉电阻，即使单片机死机悬空，也能强制关断加热。
3. **测温防线**：采用数字温度传感器 DS18B20，拒绝 NTC 模拟量漂移，且带独立电池测温。
4. **软件防线**：6秒未检测到电流变化立即报警断电，防干烧与 MOS 击穿；电流突变立刻停机。
5. **逻辑防线**：默认充电时禁止加热，防止边充边放导致热失控；低电压自动停止加热并关机。
6. **物理绝缘**：内部模块与电池之间采用青稞纸绝缘隔离，外围包裹隔热棉。

---

## 📂 六、仓库目录结构

本项目采用标准的 ESP-IDF 工程结构，并整合了硬件开源资料：

```text
ESP32-Cyber-Wangzai-Warmer/
├── components/            # 自定义组件
├── docs/                  # 详细文档、BOM表、接线图、免责声明
├── firmware_bin/          # 编译好的可以直接烧录的 .bin 固件（小白福音）
├── hardware/              # 硬件资料（原理图、Gerber文件、3D模型）
├── images/                # README 配图目录
├── main/                  # 核心业务代码（温控算法、Web后台、UI界面）
├── managed_components/    # 依赖的第三方组件
├── tools/                 # 辅助脚本
├── CMakeLists.txt         # 工程构建配置
├── partitions.csv         # 分区表
└── sdkconfig.defaults     # 默认编译配置
```
*(📌 提示：上传仓库时请记得删除 `build/` 和 `.vscode/`，或在 `.gitignore` 中屏蔽它们)*

---

## 🚀 七、快速开始

### 1. 硬件打样与采购
> 🛒 **PCB 打样与元件采购请移步嘉立创开源广场！**
- 🔗 **[点击此处跳转嘉立创开源工程（待补充链接）]()**
- 请根据 `docs/BOM.xlsx` 准备外围模块（Type-C 充电模块、稳压模块、INA219、2S动力电池等）。

### 2. 固件编译与烧录
请确保本地已安装 ESP-IDF v5.x 环境。

```bash
# 1. 克隆仓库
git clone https://github.com/ZongZiTongXue/ESP32-Cyber-Wangzai-Warmer.git
cd ESP32-Cyber-Wangzai-Warmer

# 2. 设置目标芯片
idf.py set-target esp32c3

# 3. 编译并烧录
idf.py build flash monitor
```
*(💡 如果不熟悉环境配置，可直接使用 `firmware_bin/` 目录下的固件，通过乐鑫 Flash Download Tool 烧录)*

---

## 🔗 八、相关链接与交流群

- 🌐 **项目官网**：[https://wznsg.diy.zztxa.top/](https://wznsg.diy.zztxa.top/)
- 🛒 **嘉立创开源工程**：[在此补充链接]
- 🎬 **B站/抖音演示视频**：[在此补充链接]
- 📱 **作者抖音**：[粽子同学](https://v.douyin.com/sc-nSrERCwY/)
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
