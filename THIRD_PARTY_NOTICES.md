# 第三方组件与许可证

本固件使用以下第三方开源组件。它们各自的许可证优先于项目根目录的许可证，适当时请保留原始版权声明。

## u8g2

- 位置：`components/u8g2/`（u8g2 + U8g2 的 ESP-IDF HAL）
- 许可：BSD 2-Clause
- 版权：Copyright (c) 2016, olikraus@gmail.com
- 上游：https://github.com/olikraus/u8g2/
- 许可证声明见 `components/u8g2/clib/u8g2.h` 文件头

## cJSON

- 位置：`managed_components/espressif__cjson/`
- 版本：1.7.19~2
- 许可：MIT
- 版权：Copyright (c) 2009-2017 Dave Gamble and cJSON contributors
- 上游：https://github.com/DaveGamble/cJSON
- 许可证全文：`managed_components/espressif__cjson/LICENSE`

## esp_websocket_client

- 位置：`managed_components/espressif__esp_websocket_client/`
- 版本：1.8.0
- 许可：Apache License 2.0
- 版权：Copyright 2018-2023 Espressif Systems (Shanghai) CO LTD
- 上游：https://github.com/espressif/esp-protocols
- 许可证全文：`managed_components/espressif__esp_websocket_client/LICENSE`

## ESP-IDF

- 构建与运行时框架，ESP-IDF 6.1
- 许可：Apache License 2.0（ESP-IDF 及其组件）
- 上游：https://github.com/espressif/esp-idf

## 说明

`managed_components/` 是 ESP-IDF 组件管理器的下载结果，随源码一并保留以保证可离线构建。若更新 `idf_component.yml` 的版本，对应组件及其许可证以更新后的版本为准。
