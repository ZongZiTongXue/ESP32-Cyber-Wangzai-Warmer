"""本地预览网页：不接硬件，用假数据把四个页面跑起来。
用法：python tools/mock_web.py [port]
"""
import json
import os
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = os.path.join(os.path.dirname(__file__), "..", "main", "www")

STATUS = {
    "temp": 42.5, "temp_ok": True, "setpoint": 45, "mode": 1, "mode_name": "回差",
    "heater": True, "duty": 100, "battery": 78, "charging": False,
    "voltage": 7.62, "current": 1.84, "power": 14.0,
    "remaining": 200, "remaining_valid": True, "session_s": 1920,
    "timer_min": 120, "timer_active": True, "timer_left_s": 5400,
    "ssid": "ESP-ZY", "ip": "192.168.1.23", "rssi": -58, "wifi": True,
    "ap": False, "web_enabled": True, "fault": "", "uptime": 3720,
    "device_name": "旺仔智能暖手罐 Pro", "free_heap": 240000, "version": "3.3.1",
    "hardware_revision": "3.0.0", "chip": "ESP32-C3", "idf_version": "v6.1",
    "mac": "AC:A7:04:11:22:33", "build_date": "2026/12/13 00:20:00",
    "mem_min_free": 182000, "storage_used": 1572080, "storage_total": 1770000,
    "chip_temp": 46.2, "chip_temp_ok": True, "batt_temp": 33.4, "batt_temp_ok": True,
    "fault_count": 3, "reset_count": 2, "debug_mode": False,
    "model": "Wangzai Pro", "time_text": "2026-12-13 00:12:55",
    "total_output_s": 86400, "last_output_s": 1800,
    "weather": {"valid": True, "text": "多云 8°C", "status": 200},
    "flash": {"on": False, "brightness": 60, "sos": False},
    "cloud": {"state": 6, "text": "在线", "uuid": "NSG-1A2B", "protocol": 1,
              "has_key": True, "has_token": False, "message": "云端在线"},
}

CONFIG = {
    "device_name": "旺仔智能暖手罐 Pro", "setpoint": 45, "mode": 1, "hysteresis": 0.5,
    "timer_min": 120, "screen_off": 0, "rotate": False, "contrast": 128,
    "web_enabled": True, "wifi_enabled": True, "ssid": "ESP-ZY",
    "flash_on": False, "flash_bright": 60, "flash_sos": False,
    "cloud_protocol": 1, "has_api_key": True, "has_token": False,
    "report_s": 5, "min_temp": 0, "max_temp": 45, "step_temp": 5,
    "pin_enabled": False, "theme": 0,
    "allow_charge_heat": False, "direct_mode": 0, "direct_charge_w": 5,
    "low_stop_mv": 6300, "low_lock_mv": 6100, "shutdown_mv": 6000,
    "ds18b20_level": 6, "batt_capacity_mah": 5200, "timer_action": 1, "heater_sens": 3,
    "batt_max_c": 45, "chip_max_c": 65,
    "temp_offset": 0, "voltage_offset": 0, "current_offset_ma": 0, "current_reversed": False,
    "wifi_tx_dbm": 20, "overvoltage_mv": 8500, "power_limit_w": 18, "reserve_min": 30, "weather_city": "",
    "has_uapi_key": False,
    "screen_title": "", "boot_line1": "暖意正在路上", "boot_line2": "准备好暖和了吗",
    "auto_heat": False, "simple_temp": False,
}

FAULTS = [
    {"code": "E03", "title": "加热回路异常", "time": "2026-12-12 21:10:02", "detail": "占空比稳定时功率异常下降，连续两次检测到无充电电流。"},
    {"code": "E11", "title": "电池温度过高", "time": "2026-12-12 20:41:55", "detail": "电池温度 47.1℃，超过 45℃ 保护阈值。"},
    {"code": "E06", "title": "输出过流", "time": "2026-12-12 19:02:14", "detail": "放电电流 4.8A，超过 4.5A 限值。"},
]

RESETS = [
    {"code": 3, "name": "任务看门狗复位"},
    {"code": 7, "name": "掉电复位"},
]

HISTORY = [[i * 5, 40 + (i % 20) * 0.12 + (i // 20) * 0.03, 14.0 + ((i % 18) - 9) * 0.18] for i in range(359, -1, -1)]


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def _send(self, code, body, ctype="application/json"):
        data = body.encode("utf-8") if isinstance(body, str) else body
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        path = self.path.split("?")[0]
        if path.startswith("/a/"):
            path = "/" + path.split("/", 3)[3]
        if path == "/":
            path = "/index.html"
        if path.startswith("/api/v1/"):
            if path == "/api/v1/status":
                return self._send(200, json.dumps({"ok": True, "data": STATUS}))
            if path == "/api/v1/config":
                return self._send(200, json.dumps({"ok": True, "data": CONFIG}))
            if path == "/api/v1/history":
                return self._send(200, json.dumps({"ok": True, "data": HISTORY}))
            if path == "/api/v1/faults":
                return self._send(200, json.dumps({"ok": True, "data": {"items": FAULTS}}))
            if path == "/api/v1/resets":
                return self._send(200, json.dumps({"ok": True, "data": {"items": RESETS}}))
            if path == "/api/v1/wifi/profiles":
                return self._send(200, json.dumps({"ok": True, "data": {"items": [
                    {"ssid": "ESP-ZY", "current": True},
                    {"ssid": "MyHome", "current": False},
                ]}}))
            if path == "/api/v1/logs/export":
                kind = self.path.split("kind=", 1)[1] if "kind=" in self.path else "system"
                if kind == "runtime":
                    return self._send(200, "时间(ms),温度(℃),功率(W)\n0,42.50,14.00\n", "text/csv; charset=utf-8")
                if kind == "fault":
                    return self._send(200, "时间,故障代码,故障标题,详情,运行秒数\n2026-12-12 21:10,E03,加热回路异常,模拟记录,120\n", "text/csv; charset=utf-8")
                return self._send(200, "W (5210) 网络: 模拟告警\nE (9000) 主控: 模拟错误\n", "text/plain; charset=utf-8")
            if path == "/api/v1/logs":
                lines = "\n".join([
                    "I (3120) 主控: 阶段：加热已关闭",
                    "I (3122) 主控: 阶段：配置已加载（名称=旺仔智能暖手罐 Pro，设定=45.0）",
                    "I (3130) 总线: 发现设备 0x3C",
                    "I (3131) 总线: 发现设备 0x40",
                    "I (3140) 主控: 阶段：DS18B20 ESP_OK",
                    "I (3150) 主控: 阶段：INA219 ESP_OK",
                    "I (3160) 主控: 阶段：屏幕就绪",
                    "I (5200) 主控: 阶段：加载完成，BOOT 键 松开",
                    "W (5210) 网络: 配网热点已开启：旺仔暖手罐 Pro（开放）/ 192.168.4.1",
                    "I (8300) 网络: 已获取 IP：192.168.1.23",
                    "I (8310) 云端: UUID=NSG-1A2B",
                    "I (12000) 数据: 温度=42.5/45 占空比=100 加热=1 电量=78% 电压=7.62 电流=1.84 功率=14.02 剩余=200 网络=1 云端=6 内存=204300",
                    "I (15000) 云端: 上报 612 字节 温度=42.5 占空比=100 电量=78% 内存=203880",
                ])
                return self._send(200, lines, "text/plain; charset=utf-8")
            if path == "/api/v1/wifi/scan":
                return self._send(200, json.dumps({"ok": True, "data": [
                    {"ssid": "MyHome", "rssi": -42, "auth": 3},
                    {"ssid": "ESP-2.4G", "rssi": -61, "auth": 4},
                    {"ssid": "TP-LINK_5G", "rssi": -77, "auth": 3},
                ]}))
            return self._send(200, json.dumps({"ok": True}))
        name = path.lstrip("/")
        full = os.path.normpath(os.path.join(ROOT, name))
        if not full.startswith(os.path.normpath(ROOT)) or not os.path.isfile(full):
            return self._send(404, "not found", "text/plain")
        ctype = "text/html; charset=utf-8"
        if name.endswith(".css"):
            ctype = "text/css"
        elif name.endswith(".js"):
            ctype = "application/javascript"
        with open(full, "rb") as f:
            data = f.read()
        if name == "index.html":
            data = data.replace(b"__ASSET_VER__", b"dev")
        self._send(200, data, ctype)

    def do_POST(self):
        length = int(self.headers.get("Content-Length") or 0)
        self.rfile.read(length)
        self._send(200, json.dumps({"ok": True}))

    def do_PATCH(self):
        length = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(length)
        try:
            CONFIG.update(json.loads(body or b"{}"))
        except Exception:
            pass
        self._send(200, json.dumps({"ok": True}))


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8765
    ThreadingHTTPServer(("127.0.0.1", port), Handler).serve_forever()





