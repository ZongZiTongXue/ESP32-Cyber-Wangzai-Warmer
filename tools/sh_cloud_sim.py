#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
旺仔智能暖手罐 Pro · SH 云平台硬件模拟器

用法：
    python tools/sh_cloud_sim.py

所有配置都写在本文件顶部，不需要命令行参数。
使用开源协议 API Key 报名，然后用 device_secret 签名注册并建立 WebSocket。

日志：
    控制台 + sh_cloud_sim.log
状态：
    sh_cloud_sim_state.json 保存 uuid/device_secret，删除即可重新报名
"""

import hashlib
import hmac
import json
import logging
import os
import random
import secrets
import ssl
import sys
import time
from copy import deepcopy
from logging.handlers import RotatingFileHandler

import requests
import websocket
from websocket import WebSocketTimeoutException

try:
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    sys.stderr.reconfigure(encoding="utf-8", errors="replace")
except Exception:
    pass

# ============================================================================
# 配置区：只改这里
# ============================================================================

API_KEY = os.environ.get("WANGZAI_API_KEY", "")   # 开源版本不内置 Key，运行时用环境变量传入

BASE_URL = "https://shwssp.xiaozhimcp.top"
WS_URL = "wss://shwssp.xiaozhimcp.top/xiaozhi/shwssp/device"

# UUID 前缀固定 NSG-，后面 4 位大写十六进制
DEVICE_UUID = "NSG-C0DE"
DEVICE_NAME = "旺仔智能暖手罐 Pro·模拟器"
MODEL = "Mini旺仔智能暖手罐子-C3"
HARDWARE_REVISION = "C3-Mini-4M"
FIRMWARE_VERSION = "3.3.1"
BUILD_DATE = "Nov 17 2026"
CATEGORY = "暖手宝"

# 可选：如果不想用状态文件，可以直接把 secret 填这里
DEVICE_SECRET = ""

REPORT_INTERVAL_S = 5.0
HTTP_TIMEOUT_S = 20
WS_RECV_TIMEOUT_S = 1.0
RECONNECT_DELAY_S = 5
MAX_ENROLL_ATTEMPTS = 5

# 本地 HTTPS 证书校验，正式使用保持 True
TLS_VERIFY = True

# 模拟初始状态
SIM_TEMP_C = 36.5
SIM_TARGET_C = 40.0
SIM_BATTERY_PCT = 78
SIM_VOLTAGE_V = 7.90
SIM_REMAINING_MIN = 320
SIM_CHIP_TEMP_C = 42.0
SIM_STORAGE_USED = 1_500_000
SIM_STORAGE_TOTAL = 1_769_472

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
LOG_FILE = os.path.join(SCRIPT_DIR, "sh_cloud_sim.log")
STATE_FILE = os.path.join(SCRIPT_DIR, "sh_cloud_sim_state.json")

# ============================================================================
# 日志
# ============================================================================

logger = logging.getLogger("sh_sim")
logger.setLevel(logging.DEBUG)
logger.propagate = False

_fmt = logging.Formatter(
    "%(asctime)s.%(msecs)03d %(levelname)-5s %(message)s",
    datefmt="%Y-%m-%d %H:%M:%S",
)

_fh = RotatingFileHandler(LOG_FILE, maxBytes=5 * 1024 * 1024, backupCount=3, encoding="utf-8")
_fh.setLevel(logging.DEBUG)
_fh.setFormatter(_fmt)
logger.addHandler(_fh)

_ch = logging.StreamHandler(sys.stdout)
_ch.setLevel(logging.DEBUG)
_ch.setFormatter(_fmt)
logger.addHandler(_ch)

MASK_KEYS = {"api_key", "device_secret", "ws_ticket", "password", "secret", "pin"}


def mask_value(obj):
    if isinstance(obj, dict):
        return {k: ("***" if k.lower() in MASK_KEYS else mask_value(v)) for k, v in obj.items()}
    if isinstance(obj, list):
        return [mask_value(v) for v in obj]
    return obj


def log_json(prefix, obj):
    try:
        text = json.dumps(mask_value(obj), ensure_ascii=False, separators=(",", ":"))
    except Exception:
        text = repr(obj)
    logger.info("%s %s", prefix, text)


def http_json(method, path, payload=None):
    url = BASE_URL + path
    logger.info("HTTP >> %s %s", method, url)
    if payload is not None:
        log_json("HTTP >> body", payload)
    try:
        r = requests.request(
            method,
            url,
            json=payload,
            timeout=HTTP_TIMEOUT_S,
            verify=TLS_VERIFY,
            headers={"User-Agent": "wangzai-sh-sim/2.5.16"},
        )
    except Exception as e:
        logger.error("HTTP !! %s %s: %s", method, url, e)
        return None, None

    logger.info("HTTP << %s %s status=%s", method, url, r.status_code)
    try:
        body = r.json()
        log_json("HTTP << body", body)
    except Exception:
        body = r.text
        logger.info("HTTP << text %s", body[:2000])
    return r.status_code, body


# ============================================================================
# 状态文件
# ============================================================================

def load_state():
    state = {"uuid": DEVICE_UUID, "secret": DEVICE_SECRET}
    if os.path.exists(STATE_FILE):
        try:
            with open(STATE_FILE, "r", encoding="utf-8") as f:
                saved = json.load(f)
            state["uuid"] = saved.get("uuid", DEVICE_UUID)
            state["secret"] = saved.get("secret", DEVICE_SECRET)
        except Exception as e:
            logger.warning("状态文件读取失败，忽略：%s", e)

    # 文件里的 UUID 改了，就按文件重新来
    if DEVICE_UUID and state.get("uuid") != DEVICE_UUID:
        logger.warning("状态文件 UUID=%s 与配置 UUID=%s 不一致，使用配置值", state.get("uuid"), DEVICE_UUID)
        state = {"uuid": DEVICE_UUID, "secret": ""}

    if DEVICE_SECRET:
        state["secret"] = DEVICE_SECRET
    return state


def save_state(state):
    try:
        with open(STATE_FILE, "w", encoding="utf-8") as f:
            json.dump(state, f, ensure_ascii=False, indent=2)
        logger.info("状态已保存：%s", STATE_FILE)
    except Exception as e:
        logger.error("状态保存失败：%s", e)


def new_uuid(old):
    for _ in range(10):
        s = "NSG-%04X" % random.randint(0, 0xFFFF)
        if s != old:
            return s
    return "NSG-0001"


# ============================================================================
# 签名 / 报名 / 注册
# ============================================================================

def signed_body(uuid, secret):
    ts = int(time.time())
    nonce = secrets.token_hex(16)
    msg = "v1\n%s\n%d\n%s" % (uuid, ts, nonce)
    sig = hmac.new(secret.encode("utf-8"), msg.encode("utf-8"), hashlib.sha256).hexdigest()
    return {
        "uuid": uuid,
        "timestamp": ts,
        "nonce": nonce,
        "signature": sig,
        "name": DEVICE_NAME,
        "model": MODEL,
        "hardware_revision": HARDWARE_REVISION,
        "version": FIRMWARE_VERSION,
        "build_date": BUILD_DATE,
        "category": CATEGORY,
    }


def enroll_open(state):
    payload = {
        "uuid": state["uuid"],
        "api_key": API_KEY,
        "name": DEVICE_NAME,
        "model": MODEL,
        "category": CATEGORY,
    }
    status, body = http_json("POST", "/api/device/enroll-with-key", payload)
    if status == 409:
        logger.warning("UUID 已被占用，换一个 UUID 重试")
        state["uuid"] = new_uuid(state["uuid"])
        state["secret"] = ""
        save_state(state)
        return False
    if status is None or status < 200 or status >= 300:
        logger.error("报名失败 HTTP=%s body=%s", status, body)
        return False

    try:
        secret = body["data"]["device_secret"]
    except Exception:
        logger.error("报名响应缺少 data.device_secret：%s", body)
        return False
    if not secret:
        logger.error("device_secret 为空")
        return False

    state["secret"] = secret
    save_state(state)
    logger.info("开源协议报名成功，uuid=%s，secret 已保存", state["uuid"])
    return True


def ensure_secret(state):
    if state.get("secret"):
        logger.info("已有 device_secret，跳过报名")
        return True
    for i in range(MAX_ENROLL_ATTEMPTS):
        logger.info("报名尝试 %d/%d", i + 1, MAX_ENROLL_ATTEMPTS)
        if enroll_open(state):
            return True
        time.sleep(1.5)
    return False


def register(state):
    payload = signed_body(state["uuid"], state["secret"])
    status, body = http_json("POST", "/api/device/register", payload)
    if status is None:
        return None
    if status < 200 or status >= 300:
        logger.error("注册失败 HTTP=%s body=%s", status, body)
        return None
    code = body.get("code") if isinstance(body, dict) else None
    logger.info("注册 code=%s", code)
    if code == 1003:
        ticket = body.get("data", {}).get("ws_ticket")
        if ticket:
            logger.info("获取 ws_ticket 成功")
            return ticket
        logger.error("1003 但没有 ws_ticket：%s", body)
    elif code == 1001:
        logger.warning("device_secret 失效，清除后重新报名")
        state["secret"] = ""
        save_state(state)
    elif code == 1002:
        logger.warning("设备尚未绑定：请到云平台把 UUID=%s 绑定到当前账号；绑定后本脚本会自动继续", state["uuid"])
    return None


def get_ticket(state):
    for i in range(MAX_ENROLL_ATTEMPTS):
        if not ensure_secret(state):
            return None
        ticket = register(state)
        if ticket:
            return ticket
        if not state.get("secret"):
            continue
        time.sleep(5)
    return None


# ============================================================================
# 模拟设备
# ============================================================================

MODE_NAME = {0: "realtime", 1: "hysteresis", 2: "pid"}

DEFAULT_CONFIG = {
    "device_name": DEVICE_NAME,
    "setpoint": SIM_TARGET_C,
    "mode": 1,
    "hysteresis": 0.5,
    "temp_offset": 0.0,
    "voltage_offset": 0,
    "timer_min": 120,
    "screen_off_s": 0,
    "rotate180": False,
    "contrast": 128,
    "web_enabled": False,
    "wifi_enabled": True,
    "ssid": "SIM-WiFi",
    "cloud_protocol": 1,
    "report_s": int(REPORT_INTERVAL_S),
    "min_temp": 0,
    "max_temp": 45,
    "current_reversed": False,
    "wifi_tx_dbm": 20, "overvoltage_mv": 8500, "power_limit_w": 18, "batt_max_c": 45,
    "step_temp": 5,
    "pin_enabled": False,
    "theme": 0,
    "flash_on": False,
    "flash_bright": 100,
    "flash_sos": False,
    "has_api_key": True,
    "has_enroll_token": False,
}


class SimDevice:
    def __init__(self, uuid):
        self.uuid = uuid
        self.config = deepcopy(DEFAULT_CONFIG)
        self.temp_c = SIM_TEMP_C
        self.chip_temp_c = SIM_CHIP_TEMP_C
        self.battery = SIM_BATTERY_PCT
        self.voltage = SIM_VOLTAGE_V
        self.current = 0.0
        self.power_w = 0.0
        self.remaining_min = SIM_REMAINING_MIN
        self.session_s = 0
        self.heater_on = False
        self.duty = 0
        self.timer_active = False
        self.timer_end = 0.0
        self.fault = None
        self.faults = [
            {
                "code": "E 06",
                "title": "过流",
                "detail": "可能加热丝短路或MOS击穿，超过3.1A",
                "timestamp": int(time.time()) - 3600,
                "uptime_s": 320,
            }
        ]
        self.resets = [{"code": 9, "name": "欠压"}]
        self.report_interval = REPORT_INTERVAL_S
        self.started = time.time()
        self.last_tick = time.monotonic()
        self.seq = 0

    def _tick(self):
        now = time.monotonic()
        dt = max(0.05, now - self.last_tick)
        self.last_tick = now

        if self.timer_active and time.time() >= self.timer_end:
            logger.info("模拟定时到，停止加热")
            self.timer_active = False
            self.heater_on = False

        target = float(self.config["setpoint"])
        if self.heater_on:
            if self.temp_c < target - 0.2:
                self.duty = 100
            elif self.temp_c > target + 0.5:
                self.duty = 0
            else:
                self.duty = 100 if self.temp_c < target else 0
        else:
            self.duty = 0

        if self.duty > 0:
            self.current = 1.9 + random.uniform(-0.05, 0.05)
            self.voltage = 7.75 + random.uniform(-0.03, 0.03)
            self.temp_c += 0.10 * dt
            self.session_s += int(dt)
            self.battery = max(0, self.battery - 0.002 * dt)
        else:
            self.current = 0.0
            self.voltage = 7.90 + random.uniform(-0.02, 0.02)
            self.temp_c -= 0.015 * dt

        self.temp_c = max(15.0, min(60.0, self.temp_c))
        self.power_w = self.voltage * self.current
        self.remaining_min = max(0, int(self.remaining_min - (0.1 if self.duty else 0.005)))
        self.chip_temp_c = 42.0 + random.uniform(-0.8, 0.8)

    def config_payload(self):
        c = deepcopy(self.config)
        c["mode_name"] = MODE_NAME.get(int(c["mode"]), "hysteresis")
        c["has_api_key"] = bool(API_KEY)
        c["has_enroll_token"] = False
        return c

    def state_name(self):
        if self.fault:
            return "fault"
        if self.timer_active and self.heater_on and self.duty == 0:
            return "holding"
        if self.duty > 0:
            return "heating" if self.temp_c < float(self.config["setpoint"]) else "holding"
        if self.heater_on:
            return "ready"
        return "idle"

    def report(self):
        self._tick()
        cfg = self.config_payload()
        mode_name = cfg["mode_name"]
        timer_left = int(max(0, self.timer_end - time.time())) if self.timer_active else 0
        state = self.state_name()
        fault_info = {"code": None}
        if self.fault:
            fault_info = {
                "code": "E 06",
                "title": self.fault,
                "detail": "可能加热丝短路或MOS击穿，超过3.1A",
                "uptime_s": int(time.time() - self.started),
            }
        last_reset = self.resets[0] if self.resets else {"code": None}

        data = {
            "power": "on",
            "power_on": True,
            "state": state,
            "firmware_version": FIRMWARE_VERSION,
            "build_date": BUILD_DATE,
            "model": MODEL,
            "hardware_revision": HARDWARE_REVISION,
            "category": CATEGORY,
            "protocol": "open",
            "cloud_protocol": 1,
            "device_name": self.config["device_name"],
            "uptime_ms": int((time.time() - self.started) * 1000),
            "mem_total": 320000,
            "mem_free": 180000 + random.randint(-2000, 2000),
            "mem_min_free": 150000,
            "chip_temp_c": round(self.chip_temp_c, 2),
            "chip_temp_ok": True,
            "battery": int(self.battery),
            "charging": False,
            "battery_low": False,
            "battery_critical": False,
            "battery_shutdown": False,
            "temperature": round(self.temp_c, 2),
            "temperature_valid": True,
            "target_temperature": float(self.config["setpoint"]),
            "heater": "on" if self.duty > 0 else "off",
            "heater_on": self.heater_on,
            "heater_duty": self.duty,
            "heater_current_seen": self.duty > 0,
            "heater_interrupted": False,
            "heater_ignored": False,
            "current_limited": False,
            "voltage": round(self.voltage, 2),
            "current": round(self.current, 3),
            "power_w": round(self.power_w, 2),
            "remaining_min": self.remaining_min,
            "remaining_valid": True,
            "session_s": self.session_s,
            "session_min": self.session_s // 60,
            "timer_min": int(self.config["timer_min"]),
            "timer_active": self.timer_active,
            "timer_left_s": timer_left,
            "fault_count": len(self.faults),
            "reset_count": len(self.resets),
            "fault": self.fault,
            "fault_info": fault_info,
            "settings": {"config": cfg},
            "limits": {
                "heater_current_limit_a": 3.1,
                "heater_current_target_a": 2.8,
                "battery_full_mv": 8400,
                "battery_empty_mv": 6300,
                "battery_shutdown_mv": 6000,
                "overvoltage_v": self.config["overvoltage_mv"] / 1000,
                "max_temp": int(self.config["max_temp"]),
                "min_temp": int(self.config["min_temp"]),
                "temp_offset_max": 10.0,
                "voltage_offset_max_mv": 1000,
                "timer_max_min": 600,
                "report_interval_min_s": 5,
                "report_interval_max_s": 15,
            },
            "capabilities": [
                "heater", "timer", "realtime", "hysteresis", "pid",
                "flashlight", "sos", "calibration", "fault_history",
                "reset_history", "web", "wifi", "cloud", "ota",
                "screen_off", "rotate_screen",
            ],
            "storage": {
                "used_bytes": SIM_STORAGE_USED,
                "total_bytes": SIM_STORAGE_TOTAL,
                "free_bytes": SIM_STORAGE_TOTAL - SIM_STORAGE_USED,
                "used_percent": round(SIM_STORAGE_USED * 100.0 / SIM_STORAGE_TOTAL, 1),
                "partition": "ota_0",
            },
            "system": {
                "uptime_s": int(time.time() - self.started),
                "mem_total": 320000,
                "free_heap": 180000,
                "min_free_heap": 150000,
                "chip_temp_ok": True,
                "chip_temp_c": round(self.chip_temp_c, 2),
                "storage_used_bytes": SIM_STORAGE_USED,
                "storage_total_bytes": SIM_STORAGE_TOTAL,
                "idf_version": "v6.1",
                "chip": "ESP32-C3",
                "mac": "A1B2C3D4E5F6",
                "reset_reason": 1,
                "reset_reason_name": "上电",
                "last_reset": last_reset,
            },
            "status": {
                "thermal": {
                    "current": round(self.temp_c, 2),
                    "valid": True,
                    "target": float(self.config["setpoint"]),
                    "hysteresis": float(self.config["hysteresis"]),
                    "duty": self.duty,
                    "mode_code": int(self.config["mode"]),
                    "mode": mode_name,
                },
                "battery": {
                    "level": int(self.battery),
                    "charging": False,
                    "low": False,
                    "critical": False,
                    "shutdown": False,
                    "voltage": round(self.voltage, 2),
                    "current": round(self.current, 3),
                    "power_w": round(self.power_w, 2),
                    "remaining_min": self.remaining_min,
                },
                "network": {
                    "type": "wifi",
                    "wifi": True,
                    "ap": False,
                    "web_enabled": bool(self.config["web_enabled"]),
                    "ssid": self.config["ssid"],
                    "ip": "192.168.1.88",
                    "rssi": -55,
                    "signal": "strong",
                    "cloud_state": 6,
                    "cloud_text": "在线",
                    "cloud_message": "模拟器已连接",
                },
            },
        }

        self.seq += 1
        return {
            "type": "report",
            "msg_id": "sim-%d-%d" % (int(time.time() * 1000), self.seq),
            "device_id": self.uuid,
            "ts": int(time.time() * 1000),
            "schema_version": 2,
            "data": data,
        }

    def ack(self, msg_id, command, result, detail, payload=None):
        d = {
            "type": "ack",
            "msg_id": msg_id,
            "device_id": self.uuid,
            "ts": int(time.time() * 1000),
            "schema_version": 2,
            "data": {
                "command": command,
                "result": result,
                "detail": detail,
            },
        }
        if payload is not None:
            d["data"]["payload"] = payload
        return d

    def apply_command(self, msg):
        msg_id = msg.get("msg_id", "")
        data = msg.get("data") or {}
        command = str(data.get("command", ""))
        params = data.get("params") or {}
        logger.info("收到命令 msg_id=%s command=%s params=%s", msg_id, command, params)

        def cfg_num(name, default=0):
            v = params.get(name, default)
            try:
                return float(v)
            except (TypeError, ValueError):
                return default

        def cfg_int(name, default=0):
            return int(cfg_num(name, default))

        if command in ("query", "get_status"):
            logger.info("命令 %s -> 立即上报", command)
            return [self.ack(msg_id, command, "ok", self.state_name()), self.report()]

        if command == "on":
            self.heater_on = True
            self.timer_active = int(self.config["timer_min"]) > 0
            if self.timer_active:
                self.timer_end = time.time() + int(self.config["timer_min"]) * 60
            return [self.ack(msg_id, command, "ok", "heating")]

        if command == "off":
            self.heater_on = False
            self.timer_active = False
            return [self.ack(msg_id, command, "ok", "stopped")]

        if command == "set_temperature":
            v = cfg_num("celsius", self.config["setpoint"])
            v = max(float(self.config["min_temp"]), min(float(self.config["max_temp"]), v))
            self.config["setpoint"] = v
            return [self.ack(msg_id, command, "ok", "target=%.0f" % v)]

        if command == "set_mode":
            m = params.get("mode", "hysteresis")
            if isinstance(m, str):
                m = {"realtime": 0, "hysteresis": 1, "pid": 2}.get(m, 1)
            try:
                m = int(m)
            except (TypeError, ValueError):
                m = 1
            self.config["mode"] = max(0, min(2, m))
            return [self.ack(msg_id, command, "ok", MODE_NAME[self.config["mode"]])]

        if command == "set_hysteresis":
            v = max(0.1, min(5.0, cfg_num("hysteresis", self.config["hysteresis"])))
            self.config["hysteresis"] = v
            return [self.ack(msg_id, command, "ok", "hysteresis updated")]

        if command == "set_timer":
            minutes = max(0, min(600, cfg_int("minutes", 0)))
            self.config["timer_min"] = minutes
            if self.timer_active:
                if minutes == 0:
                    self.timer_active = False
                else:
                    self.timer_end = time.time() + minutes * 60
            return [self.ack(msg_id, command, "ok", "timer updated")]

        if command == "start_session":
            minutes = max(1, min(600, cfg_int("minutes", 30)))
            self.heater_on = True
            self.timer_active = True
            self.timer_end = time.time() + minutes * 60
            return [self.ack(msg_id, command, "ok", "session started")]

        if command == "stop_session":
            self.heater_on = False
            self.timer_active = False
            return [self.ack(msg_id, command, "ok", "session stopped")]

        if command == "cancel_timer":
            self.timer_active = False
            return [self.ack(msg_id, command, "ok", "timer canceled")]

        if command == "set_report_interval":
            v = max(5, min(15, cfg_int("interval_seconds", int(self.report_interval))))
            self.report_interval = float(v)
            self.config["report_s"] = v
            return [self.ack(msg_id, command, "ok", "interval updated")]

        if command == "set_screen":
            if "off_s" in params:
                self.config["screen_off_s"] = max(0, min(300, cfg_int("off_s", 0)))
            if "rotate" in params:
                self.config["rotate180"] = bool(params["rotate"])
            if "contrast" in params:
                self.config["contrast"] = max(0, min(255, cfg_int("contrast", 128)))
            return [self.ack(msg_id, command, "ok", "screen updated")]

        if command == "set_flashlight":
            if "on" in params:
                self.config["flash_on"] = bool(params["on"])
            if "brightness" in params:
                self.config["flash_bright"] = max(0, min(150, cfg_int("brightness", 100)))
            if "sos" in params:
                self.config["flash_sos"] = bool(params["sos"])
            return [self.ack(msg_id, command, "ok", "flashlight updated")]

        if command == "set_calibration":
            if "temp_offset" in params:
                self.config["temp_offset"] = max(-10.0, min(10.0, cfg_num("temp_offset", 0)))
            if "voltage_offset" in params:
                self.config["voltage_offset"] = max(-1000, min(1000, cfg_int("voltage_offset", 0)))
            return [self.ack(msg_id, command, "ok", "calibration updated")]

        if command == "reset_calibration":
            self.config["temp_offset"] = 0.0
            self.config["voltage_offset"] = 0
            return [self.ack(msg_id, command, "ok", "calibration reset")]

        if command == "set_device_name":
            name = params.get("name")
            if isinstance(name, str) and name:
                self.config["device_name"] = name[:32]
                return [self.ack(msg_id, command, "ok", "name updated")]
            return [self.ack(msg_id, command, "error", "bad name")]

        if command == "set_theme":
            self.config["theme"] = 1 if cfg_int("theme", 0) else 0
            return [self.ack(msg_id, command, "ok", "theme updated")]

        if command == "set_web":
            if "enabled" in params:
                self.config["web_enabled"] = bool(params["enabled"])
            return [self.ack(msg_id, command, "ok", "web updated")]

        if command == "set_wifi":
            ssid = params.get("ssid")
            if isinstance(ssid, str) and ssid:
                self.config["ssid"] = ssid
                self.config["wifi_enabled"] = True
                return [self.ack(msg_id, command, "ok", "wifi connecting")]
            return [self.ack(msg_id, command, "error", "bad ssid")]

        if command == "reset_wifi":
            self.config["ssid"] = ""
            self.config["wifi_enabled"] = False
            return [self.ack(msg_id, command, "ok", "wifi cleared")]

        if command == "get_config":
            return [self.ack(msg_id, command, "ok", "config", self.config_payload())]

        if command == "get_faults":
            return [self.ack(msg_id, command, "ok", "fault history",
                             {"count": len(self.faults), "items": self.faults})]

        if command == "get_reset_log":
            return [self.ack(msg_id, command, "ok", "reset history",
                             {"count": len(self.resets), "items": self.resets})]

        if command == "clear_faults":
            self.faults = []
            return [self.ack(msg_id, command, "ok", "fault history cleared")]

        if command == "clear_reset_log":
            self.resets = []
            return [self.ack(msg_id, command, "ok", "reset history cleared")]

        if command == "reboot":
            self.started = time.time()
            self.session_s = 0
            logger.warning("模拟重启：已重置运行时间")
            return [self.ack(msg_id, command, "ok", "rebooting"), self.report()]

        if command == "factory_reset":
            self.config = deepcopy(DEFAULT_CONFIG)
            self.heater_on = False
            self.timer_active = False
            self.session_s = 0
            self.faults = []
            self.resets = []
            logger.warning("模拟恢复出厂：配置已重置")
            return [self.ack(msg_id, command, "ok", "factory reset"), self.report()]

        logger.warning("不支持的命令：%s", command)
        return [self.ack(msg_id, command, "ignored", "unsupported")]


# ============================================================================
# WebSocket
# ============================================================================

def ws_send(ws, obj):
    text = json.dumps(obj, ensure_ascii=False, separators=(",", ":"))
    log_json("WS >>", obj)
    ws.send(text)


def run_ws(ticket, device):
    logger.info("WebSocket 连接中：%s", WS_URL)
    sslopt = {"cert_reqs": ssl.CERT_REQUIRED} if TLS_VERIFY else {"cert_reqs": ssl.CERT_NONE}
    ws = websocket.create_connection(
        WS_URL,
        header=["Authorization: Bearer " + ticket],
        timeout=HTTP_TIMEOUT_S,
        sslopt=sslopt,
    )
    ws.settimeout(WS_RECV_TIMEOUT_S)
    logger.info("WebSocket 已连接")

    last_report = 0.0
    while True:
        try:
            frame = ws.recv()
        except WebSocketTimeoutException:
            frame = None
        except Exception as e:
            logger.error("WebSocket 接收失败：%s", e)
            break

        if frame:
            if isinstance(frame, bytes):
                frame = frame.decode("utf-8", errors="replace")
            logger.info("WS << %s", frame)
            try:
                msg = json.loads(frame)
                if isinstance(msg, dict):
                    if msg.get("type") == "command":
                        for out in device.apply_command(msg):
                            ws_send(ws, out)
                    elif msg.get("type") == "ping":
                        ws_send(ws, device.report())
                    else:
                        logger.info("忽略 WS 消息类型：%s", msg.get("type"))
            except Exception as e:
                logger.error("WS 消息处理失败：%s raw=%s", e, frame)

        now = time.monotonic()
        if now - last_report >= device.report_interval:
            ws_send(ws, device.report())
            last_report = now

    try:
        ws.close()
    except Exception:
        pass


# ============================================================================
# 主流程
# ============================================================================

def main():
    logger.info("=" * 72)
    logger.info("旺仔智能暖手罐 Pro · SH 云平台模拟器启动")
    logger.info("API_KEY=%s", ("***" if API_KEY else "(空)"))
    logger.info("UUID=%s name=%s", DEVICE_UUID, DEVICE_NAME)
    logger.info("日志文件：%s", LOG_FILE)

    if not API_KEY or not API_KEY.startswith("sh-"):
        logger.error("请在文件顶部填写有效的 API_KEY（sh- 开头）")
        return 2

    state = load_state()
    logger.info("使用 UUID=%s", state["uuid"])
    logger.info("状态文件：%s", STATE_FILE)

    while True:
        ticket = get_ticket(state)
        if not ticket:
            logger.error("无法获取 ws_ticket，%d 秒后重试", RECONNECT_DELAY_S)
            time.sleep(RECONNECT_DELAY_S)
            continue

        device = SimDevice(state["uuid"])
        try:
            run_ws(ticket, device)
        except KeyboardInterrupt:
            logger.info("用户中断")
            return 0
        except Exception as e:
            logger.error("WebSocket 连接异常：%s", e)

        logger.warning("连接已断开，%d 秒后重连", RECONNECT_DELAY_S)
        time.sleep(RECONNECT_DELAY_S)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        logger.info("已退出")
        sys.exit(0)
