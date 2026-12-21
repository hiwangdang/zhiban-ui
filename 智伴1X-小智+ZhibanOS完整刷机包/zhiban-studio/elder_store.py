#!/usr/bin/env python3
"""
ZhibanOS Elder Care Data Store & AI Helpers
Persistent JSON store + Robot sync + Morning brief + Anti-scam + Health/Memoir helpers.
"""

import datetime
import json
import os
import re
import subprocess
import threading
import time
import urllib.parse
import urllib.request
import xml.etree.ElementTree as ET

import voice_server

BASE_DIR = os.path.dirname(os.path.abspath(__file__))
DATA_PATH = os.path.join(BASE_DIR, "elder_data.json")
AUDIO_DIR = os.path.join(BASE_DIR, "elder_audio")
os.makedirs(AUDIO_DIR, exist_ok=True)

_LOCK = threading.Lock()
_BRIEF_CACHE = {"ts": 0.0, "data": None}


def _now_str():
    return datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S")


def _today_str():
    return datetime.datetime.now().strftime("%Y-%m-%d")


def _default_data():
    now_ts = time.time()
    return {
        "meds": [
            {
                "id": 1,
                "time": "08:00",
                "name": "降压药",
                "dosage": "1片(早饭后)",
                "enabled": True,
                "last_taken": "",
                "last_taken_time": "",
            },
            {
                "id": 2,
                "time": "12:30",
                "name": "钙片",
                "dosage": "1粒(午饭后)",
                "enabled": True,
                "last_taken": "",
                "last_taken_time": "",
            },
            {
                "id": 3,
                "time": "20:00",
                "name": "维生素",
                "dosage": "1粒(晚饭后)",
                "enabled": True,
                "last_taken": "",
                "last_taken_time": "",
            },
        ],
        "health_logs": [],
        "messages": [
            {
                "id": int(now_ts),
                "ts": _now_str(),
                "sender": "子女/家人",
                "direction": "to_robot",
                "text": "爸妈，记得按时吃药喝水，想聊聊天或者有需要就喊小班或按机顶键说话！",
                "audio_file": "",
                "read": False,
            }
        ],
        "memoirs": [],
        "safety": {
            "last_active_ts": now_ts,
            "last_active_str": _now_str(),
            "last_action": "后台初始化",
            "inactive_alert_hours": 24,
            "sos_active": False,
            "sos_time": "",
            "sos_history": [],
            "contacts": [
                {
                    "name": "子女/家人",
                    "phone": "请在后台填写电话",
                    "note": "血型/过敏史备注",
                }
            ],
        },
        "elder_persona": {
            "enabled": False,
            "elder_name": "叔叔/阿姨",
            "hobbies": "听戏曲、散步、看新闻",
            "family_note": "",
            "slow_tts": True,
        },
    }


def _load_unlocked():
    data = _default_data()
    if os.path.isfile(DATA_PATH):
        try:
            with open(DATA_PATH, "r", encoding="utf-8") as f:
                loaded = json.load(f)
            if isinstance(loaded, dict):
                for k in ("meds", "health_logs", "messages", "memoirs"):
                    if isinstance(loaded.get(k), list):
                        data[k] = loaded[k]
                if isinstance(loaded.get("safety"), dict):
                    data["safety"].update(loaded["safety"])
                if isinstance(loaded.get("elder_persona"), dict):
                    data["elder_persona"].update(loaded["elder_persona"])
        except Exception as e:
            voice_server.add_voice_log("ELDER_ERR", f"读取 elder_data.json 失败: {e}")
    return data


def _save_unlocked(data):
    tmp = DATA_PATH + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False, indent=2)
    os.replace(tmp, DATA_PATH)


def get_dashboard():
    with _LOCK:
        data = _load_unlocked()
    safety = data.get("safety", {})
    last_ts = float(safety.get("last_active_ts") or time.time())
    inactive_h = max(0.0, (time.time() - last_ts) / 3600.0)
    thresh = float(safety.get("inactive_alert_hours") or 24)
    alert_level = "normal"
    if safety.get("sos_active"):
        alert_level = "sos"
    elif inactive_h >= thresh:
        alert_level = "inactive"
    elif inactive_h >= max(1.0, thresh * 0.6):
        alert_level = "warn"

    safety_view = dict(safety)
    safety_view["inactive_hours"] = round(inactive_h, 1)
    safety_view["alert_level"] = alert_level
    data["safety"] = safety_view
    return data


def _clean_pipe(s):
    return str(s or "").replace("|", " ").replace("\r", " ").replace("\n", " ").strip()


def sync_meds_to_robot(bridge):
    with _LOCK:
        data = _load_unlocked()
        meds = data.get("meds", [])
    lines = []
    for m in meds[:12]:
        mid = int(m.get("id") or 0)
        tm = _clean_pipe(m.get("time") or "08:00")[:5]
        nm = _clean_pipe(m.get("name") or "药品")[:32]
        ds = _clean_pipe(m.get("dosage") or "1次")[:32]
        en = 1 if m.get("enabled", True) else 0
        lt = _clean_pipe(m.get("last_taken") or "")[:16]
        lines.append(f"{mid}|{tm}|{nm}|{ds}|{en}|{lt}")
    bridge.write_remote_text("/mnt/udisk/elder_meds.txt", "\n".join(lines) + ("\n" if lines else ""))


def sync_messages_to_robot(bridge):
    with _LOCK:
        data = _load_unlocked()
        msgs = data.get("messages", [])
    lines = []
    for msg in msgs[:30]:
        ts = _clean_pipe(msg.get("ts") or "")[:19]
        snd = _clean_pipe(msg.get("sender") or "家人")[:24]
        dr = _clean_pipe(msg.get("direction") or "to_robot")[:16]
        tx = _clean_pipe(msg.get("text") or "")[:200]
        if tx:
            lines.append(f"{ts}|{snd}|{dr}|{tx}")
    bridge.write_remote_text("/mnt/udisk/elder_messages.txt", "\n".join(lines) + ("\n" if lines else ""))


def sync_contacts_to_robot(bridge):
    with _LOCK:
        data = _load_unlocked()
        contacts = (data.get("safety") or {}).get("contacts") or []
    lines = []
    for c in contacts[:8]:
        nm = _clean_pipe(c.get("name") or "家人")[:24]
        ph = _clean_pipe(c.get("phone") or "")[:32]
        nt = _clean_pipe(c.get("note") or "")[:64]
        lines.append(f"{nm}|{ph}|{nt}")
    bridge.write_remote_text("/mnt/udisk/elder_contacts.txt", "\n".join(lines) + ("\n" if lines else ""))


def sync_health_to_robot(bridge):
    with _LOCK:
        data = _load_unlocked()
        logs = data.get("health_logs", [])
    lines = []
    for g in logs[:40]:
        ts = _clean_pipe(g.get("ts") or "")[:19]
        sy = int(g.get("sys") or 0)
        di = int(g.get("dia") or 0)
        pu = int(g.get("pulse") or 0)
        sg = float(g.get("sugar") or 0.0)
        st = _clean_pipe(g.get("status") or "")[:16]
        nt = _clean_pipe(g.get("note") or "")[:64]
        lines.append(f"{ts}|{sy}|{di}|{pu}|{sg:.1f}|{st}|{nt}")
    bridge.write_remote_text("/mnt/udisk/elder_health.txt", "\n".join(lines) + ("\n" if lines else ""))


def sync_all_to_robot(bridge):
    sync_meds_to_robot(bridge)
    sync_messages_to_robot(bridge)
    sync_contacts_to_robot(bridge)
    sync_health_to_robot(bridge)


def save_meds(meds, bridge=None):
    cleaned = []
    for i, m in enumerate(meds or [], 1):
        tm = str(m.get("time") or "08:00").strip()[:5]
        if not re.match(r"^\d{2}:\d{2}$", tm):
            tm = "08:00"
        cleaned.append({
            "id": int(m.get("id") or i),
            "time": tm,
            "name": str(m.get("name") or "药品").strip()[:32],
            "dosage": str(m.get("dosage") or "1次").strip()[:32],
            "enabled": bool(m.get("enabled", True)),
            "last_taken": str(m.get("last_taken") or "").strip(),
            "last_taken_time": str(m.get("last_taken_time") or "").strip(),
        })
    with _LOCK:
        data = _load_unlocked()
        data["meds"] = cleaned
        _save_unlocked(data)
    if bridge:
        try:
            sync_meds_to_robot(bridge)
        except Exception:
            pass
    return cleaned


def mark_med_taken(med_id=None, med_name=None, bridge=None):
    today = _today_str()
    now_hm = datetime.datetime.now().strftime("%H:%M")
    matched = None
    with _LOCK:
        data = _load_unlocked()
        for m in data["meds"]:
            if (med_id is not None and int(m.get("id") or -1) == int(med_id)) or (
                med_name and m.get("name") == med_name
            ):
                m["last_taken"] = today
                m["last_taken_time"] = now_hm
                matched = dict(m)
                break
        data["safety"]["last_active_ts"] = time.time()
        data["safety"]["last_active_str"] = _now_str()
        data["safety"]["last_action"] = f"已服药打卡: {(matched or {}).get('name', med_name or '用药')}"
        _save_unlocked(data)
    if bridge:
        try:
            sync_meds_to_robot(bridge)
        except Exception:
            pass
    return matched


def add_health_log(sys_val, dia_val, pulse_val=0, sugar_val=0.0, note="", bridge=None):
    sys_i = int(sys_val or 0)
    dia_i = int(dia_val or 0)
    pul_i = int(pulse_val or 0)
    sug_f = round(float(sugar_val or 0.0), 1)

    status = "正常"
    if (sys_i >= 160 or dia_i >= 100) or (sug_f >= 11.1):
        status = "偏高预警"
    elif (sys_i >= 140 or dia_i >= 90) or (0 < sys_i < 90) or (0 < dia_i < 60) or (sug_f >= 7.8):
        status = "注意观察"

    entry = {
        "id": int(time.time() * 1000),
        "ts": _now_str(),
        "sys": sys_i,
        "dia": dia_i,
        "pulse": pul_i,
        "sugar": sug_f,
        "status": status,
        "note": (note or "").strip()[:80],
    }
    with _LOCK:
        data = _load_unlocked()
        data["health_logs"].insert(0, entry)
        del data["health_logs"][100:]
        data["safety"]["last_active_ts"] = time.time()
        data["safety"]["last_active_str"] = _now_str()
        data["safety"]["last_action"] = "记录健康数据"
        _save_unlocked(data)
    if bridge:
        try:
            sync_health_to_robot(bridge)
        except Exception:
            pass
    return entry


def parse_health_text(text: str, cfg: dict):
    """Extract BP/pulse/sugar from spoken Chinese text."""
    t = (text or "").strip()
    sys_v, dia_v, pulse_v, sugar_v = 0, 0, 0, 0.0

    # Pattern like "135/85" or "135 85"
    m_pair = re.search(r"(\d{2,3})\s*[/\\／至到和与-]\s*(\d{2,3})", t)
    if m_pair:
        a, b = int(m_pair.group(1)), int(m_pair.group(2))
        sys_v, dia_v = max(a, b), min(a, b)

    m_sys = re.search(r"(?:高压|收缩压|上压)[^\d]{0,4}(\d{2,3})", t)
    if m_sys:
        sys_v = int(m_sys.group(1))
    m_dia = re.search(r"(?:低压|舒张压|下压)[^\d]{0,4}(\d{2,3})", t)
    if m_dia:
        dia_v = int(m_dia.group(1))
    m_pul = re.search(r"(?:心率|脉搏|心跳)[^\d]{0,4}(\d{2,3})", t)
    if m_pul:
        pulse_v = int(m_pul.group(1))
    m_sug = re.search(r"(?:血糖)[^\d]{0,4}(\d{1,2}(?:\.\d{1,2})?)", t)
    if m_sug:
        sugar_v = float(m_sug.group(1))

    # Optional LLM assist if regex didn't catch values and LLM key exists
    if sys_v == 0 and dia_v == 0 and sugar_v == 0.0 and (cfg.get("llm_api_key") or "").strip():
        try:
            prompt = (
                "请从下面口述健康记录中提取数字并返回严格JSON，键为 sys, dia, pulse, sugar。"
                "没有提到的填0。只输出JSON一行。\n口述：" + t
            )
            raw = voice_server.call_llm_with_tools(prompt, [], {**cfg, "enable_web_search": False})
            jm = re.search(r"\{.*\}", raw, re.S)
            if jm:
                jd = json.loads(jm.group(0))
                sys_v = int(jd.get("sys") or 0)
                dia_v = int(jd.get("dia") or 0)
                pulse_v = int(jd.get("pulse") or 0)
                sugar_v = float(jd.get("sugar") or 0.0)
        except Exception:
            pass

    if sys_v == 0 and dia_v == 0 and pulse_v == 0 and sugar_v == 0.0:
        return {
            "sys": 0,
            "dia": 0,
            "pulse": 0,
            "sugar": 0.0,
            "status": "未识别数值",
            "reply": "我没有听清血压或血糖数字，您可以说：今天高压130，低压80，或者用屏幕上的加减按钮记下来。",
        }

    parts = []
    if sys_v > 0 and dia_v > 0:
        parts.append(f"高压{sys_v}，低压{dia_v}")
    elif sys_v > 0:
        parts.append(f"高压{sys_v}")
    if pulse_v > 0:
        parts.append(f"心率{pulse_v}")
    if sugar_v > 0:
        parts.append(f"血糖{sugar_v}")

    if sys_v >= 160 or dia_v >= 100 or sugar_v >= 11.1:
        advice = "数值明显偏高，建议先坐下休息十分钟再测一次，必要时联系家人或医生。"
    elif sys_v >= 140 or dia_v >= 90 or sugar_v >= 7.8:
        advice = "稍微偏高一点，记得按时吃药、少盐清淡饮食，保持心情放松。"
    else:
        advice = "数值挺平稳的，继续保持好心情和规律作息。"

    reply = "已帮您记下：" + "，".join(parts) + "。" + advice
    return {
        "sys": sys_v,
        "dia": dia_v,
        "pulse": pulse_v,
        "sugar": sugar_v,
        "status": "偏高预警" if (sys_v >= 160 or dia_v >= 100 or sugar_v >= 11.1) else (
            "注意观察" if (sys_v >= 140 or dia_v >= 90 or sugar_v >= 7.8) else "正常"
        ),
        "reply": reply,
    }


def add_message(sender, text, direction="to_robot", audio_file="", bridge=None):
    entry = {
        "id": int(time.time() * 1000),
        "ts": _now_str(),
        "sender": (sender or "家人").strip()[:24],
        "direction": direction,
        "text": (text or "").strip()[:240],
        "audio_file": audio_file,
        "read": False,
    }
    with _LOCK:
        data = _load_unlocked()
        data["messages"].insert(0, entry)
        del data["messages"][50:]
        if direction == "from_robot":
            data["safety"]["last_active_ts"] = time.time()
            data["safety"]["last_active_str"] = _now_str()
            data["safety"]["last_action"] = "发送了语音留言"
        _save_unlocked(data)
    if bridge:
        try:
            sync_messages_to_robot(bridge)
        except Exception:
            pass
    return entry


def record_activity(action="按键或触摸互动"):
    now_s = _now_str()
    with _LOCK:
        data = _load_unlocked()
        data["safety"]["last_active_ts"] = time.time()
        data["safety"]["last_active_str"] = now_s
        data["safety"]["last_action"] = (action or "日常互动").strip()[:48]
        _save_unlocked(data)
    return data["safety"]


def trigger_sos(note="老人点击了紧急求助按钮"):
    now_s = _now_str()
    with _LOCK:
        data = _load_unlocked()
        data["safety"]["sos_active"] = True
        data["safety"]["sos_time"] = now_s
        data["safety"]["last_active_ts"] = time.time()
        data["safety"]["last_active_str"] = now_s
        data["safety"]["last_action"] = "触发紧急求助 SOS"
        hist = data["safety"].setdefault("sos_history", [])
        hist.insert(0, {"ts": now_s, "note": note})
        del hist[20:]
        _save_unlocked(data)
    try:
        subprocess.Popen(
            [
                "osascript",
                "-e",
                f'display notification "{note} ({now_s})" with title "智伴长辈紧急求助 SOS!" sound name "Glass"',
            ],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
    except Exception:
        pass
    voice_server.add_voice_log("ELDER_SOS", f"{now_s}: {note}")
    return data["safety"]


def clear_sos():
    with _LOCK:
        data = _load_unlocked()
        data["safety"]["sos_active"] = False
        _save_unlocked(data)
    return data["safety"]


def update_contacts(contacts, inactive_alert_hours=24, bridge=None):
    cleaned = []
    for c in (contacts or [])[:8]:
        cleaned.append({
            "name": str(c.get("name") or "家人").strip()[:24],
            "phone": str(c.get("phone") or "").strip()[:32],
            "note": str(c.get("note") or "").strip()[:64],
        })
    if not cleaned:
        cleaned = [{"name": "子女/家人", "phone": "请在后台填写电话", "note": "血型/过敏史备注"}]
    hours = max(2, min(168, int(inactive_alert_hours or 24)))
    with _LOCK:
        data = _load_unlocked()
        data["safety"]["contacts"] = cleaned
        data["safety"]["inactive_alert_hours"] = hours
        _save_unlocked(data)
    if bridge:
        try:
            sync_contacts_to_robot(bridge)
        except Exception:
            pass
    return data["safety"]


def analyze_scam_text(text: str, cfg: dict):
    t = (text or "").strip()
    if not t:
        return {
            "risk": "warn",
            "verdict": "未听清内容",
            "advice": "请把电话里说的话或微信消息再大声说一遍，我来帮您辨别。",
        }

    high_kw = [
        "公安局", "检察院", "法院", "安全账户", "社保卡冻结", "医保卡异常",
        "涉案", "洗钱", "转账", "汇款", "验证码", "银行卡密码", "刷单",
        "中奖", "手续费", "保证金", "冒充", "高息理财", "原始股", "免费领鸡蛋",
        "神药", "包治百病", "根治糖尿病", "根治高血压", "绝密配方",
    ]
    warn_kw = ["陌生电话", "保健品", "推销", "领礼品", "点赞赚钱", "会员退费", "快递理赔", "借钱"]

    # Prefer LLM analysis when API key is configured
    if (cfg.get("llm_api_key") or "").strip():
        try:
            prompt = (
                "你是一位耐心的老年人防诈骗和防谣言顾问。请分析老人遇到的以下情况，判断风险等级，"
                "返回严格JSON：{\"risk\":\"high|warn|safe\",\"verdict\":\"8字内结论\",\"advice\":\"2到3句大白话建议，清晰有力\"}。\n"
                "情况：" + t
            )
            raw = voice_server.call_llm_with_tools(prompt, [], {**cfg, "enable_web_search": False})
            jm = re.search(r"\{.*\}", raw, re.S)
            if jm:
                jd = json.loads(jm.group(0))
                risk = jd.get("risk", "warn")
                if risk not in ("high", "warn", "safe"):
                    risk = "warn"
                return {
                    "risk": risk,
                    "verdict": (jd.get("verdict") or "防骗分析完成")[:28],
                    "advice": voice_server.clean_speech_text(jd.get("advice") or ""),
                }
        except Exception:
            pass

    hits_hi = [k for k in high_kw if k in t]
    hits_wn = [k for k in warn_kw if k in t]
    if hits_hi:
        return {
            "risk": "high",
            "verdict": "高度疑似诈骗/谣言，切勿轻信！",
            "advice": (
                f"注意！对方提到「{hits_hi[0]}」，这是非常典型的电信诈骗或虚假宣传套路。"
                "公检法和社保部门绝不会通过电话让您转账或要验证码，请立刻挂断电话，先打给子女核实！"
            ),
        }
    if hits_wn:
        return {
            "risk": "warn",
            "verdict": "存在风险，建议先联系家人",
            "advice": (
                f"内容中提到「{hits_wn[0]}」，老年人遇到推销、退费或借钱信息一定要多留个心眼，"
                "千万不要轻易掏钱、扫码或点陌生链接，最好先问问家里年轻人。"
            ),
        }
    return {
        "risk": "safe",
        "verdict": "暂未发现典型高危诈骗套路",
        "advice": (
            "目前听起来没有发现明显的转账诈骗词汇，但平时凡是涉及钱财、银行卡密码或短信验证码的事情，"
            "都要坚持做到不轻信、不透露、不转账。"
        ),
    }


def polish_memoir_text(prompt_text: str, raw_text: str, cfg: dict):
    title = (prompt_text or "我的人生记忆")[:24]
    raw = (raw_text or "").strip()
    if not raw or raw.startswith("["):
        return title, raw or "（已保留您的原声口述录音，可在电脑/手机后台回听）"

    if (cfg.get("llm_api_key") or "").strip():
        try:
            q = (
                "请把下面老人的口述回忆整理成一小段温暖通顺、保留老人原本口吻的回忆录文字（120字以内），"
                "不要编造事实，不要用Markdown格式。\n"
                f"话题：{prompt_text}\n口述原话：{raw}"
            )
            polished = voice_server.call_llm_with_tools(q, [], {**cfg, "enable_web_search": False})
            if polished:
                return title, polished
        except Exception:
            pass
    return title, raw


def add_memoir(prompt_text, title, raw_text, story_text, audio_file=""):
    entry = {
        "id": int(time.time() * 1000),
        "ts": _now_str(),
        "prompt": (prompt_text or "").strip()[:80],
        "title": (title or "人生故事").strip()[:40],
        "raw_text": (raw_text or "").strip()[:300],
        "story_text": (story_text or "").strip()[:500],
        "audio_file": audio_file,
    }
    with _LOCK:
        data = _load_unlocked()
        data["memoirs"].insert(0, entry)
        del data["memoirs"][50:]
        data["safety"]["last_active_ts"] = time.time()
        data["safety"]["last_active_str"] = _now_str()
        data["safety"]["last_action"] = "录制口述回忆录"
        _save_unlocked(data)
    return entry


def export_memoirs_text():
    with _LOCK:
        data = _load_unlocked()
        memoirs = data.get("memoirs", [])
        persona = data.get("elder_persona", {})
    name = persona.get("elder_name") or "长辈"
    lines = [f"# {name}的口述人生回忆录", f"导出时间：{_now_str()}", ""]
    if not memoirs:
        lines.append("（暂无已录制的回忆故事，请先在机器人「口述回忆」页面录音保存。）")
    for idx, m in enumerate(reversed(memoirs), 1):
        lines.append(f"## {idx}. {m.get('title', '回忆片段')} ({m.get('ts', '')})")
        if m.get("prompt"):
            lines.append(f"引导话题：{m['prompt']}")
        lines.append(m.get("story_text") or m.get("raw_text") or "")
        lines.append("")
    return "\n".join(lines)


def update_persona(body: dict):
    with _LOCK:
        data = _load_unlocked()
        p = data.get("elder_persona", {})
        if "enabled" in body:
            p["enabled"] = bool(body["enabled"])
        if "elder_name" in body:
            p["elder_name"] = str(body["elder_name"] or "叔叔/阿姨").strip()[:24]
        if "hobbies" in body:
            p["hobbies"] = str(body["hobbies"] or "").strip()[:100]
        if "family_note" in body:
            p["family_note"] = str(body["family_note"] or "").strip()[:160]
        if "slow_tts" in body:
            p["slow_tts"] = bool(body["slow_tts"])
        data["elder_persona"] = p
        _save_unlocked(data)

    enabled = bool(p.get("enabled"))
    slow_tts = bool(p.get("slow_tts", True))
    if enabled:
        sys_prompt = voice_server.build_elder_system_prompt(
            p.get("elder_name", "叔叔/阿姨"),
            p.get("hobbies", ""),
            p.get("family_note", ""),
        )
    else:
        sys_prompt = voice_server.DEFAULT_VOICE_CONFIG["system_prompt"]

    voice_server.save_voice_config({
        "elder_persona": enabled and slow_tts,
        "system_prompt": sys_prompt,
    })
    return p


def fetch_morning_brief(force=False):
    now = time.time()
    if not force and _BRIEF_CACHE["data"] and (now - _BRIEF_CACHE["ts"] < 1800):
        return _BRIEF_CACHE["data"]

    weather_line = "今天天气晴朗温和，出门散步记得带好水杯，早晚注意添衣。"
    try:
        req = urllib.request.Request(
            "https://wttr.in/Shenzhen?format=%l:+%c+%t+%w&lang=zh-cn",
            headers={"User-Agent": "curl/8.0"},
        )
        with urllib.request.urlopen(req, timeout=4) as r:
            w = r.read().decode("utf-8", errors="ignore").strip()
            if w and len(w) < 80:
                weather_line = re.sub(r"\s+", " ", w)
    except Exception:
        pass

    headlines = []
    # 1. Try Baidu Hot Search / China News RSS
    try:
        req = urllib.request.Request(
            "https://www.chinanews.com.cn/rss/scroll-news.xml",
            headers={"User-Agent": "Mozilla/5.0"},
        )
        with urllib.request.urlopen(req, timeout=5) as r:
            xml_raw = r.read()
        root = ET.fromstring(xml_raw)
        for item in root.findall(".//item/title"):
            t = (item.text or "").strip()
            if t and 6 <= len(t) <= 36 and not any(x in t for x in ("推广", "广告", "股市", "彩票")):
                headlines.append(t)
            if len(headlines) >= 5:
                break
    except Exception:
        pass

    if not headlines:
        try:
            req = urllib.request.Request(
                "https://top.baidu.com/api/board?platform=wise&tab=realtime",
                headers={"User-Agent": "Mozilla/5.0"},
            )
            with urllib.request.urlopen(req, timeout=5) as r:
                d = json.loads(r.read().decode("utf-8", errors="ignore"))
            cards = (((d.get("data") or {}).get("cards") or [{}])[0].get("content")) or []
            for item in cards:
                t = (item.get("word") or item.get("desc") or "").strip()
                if t and 5 <= len(t) <= 32:
                    headlines.append(t)
                if len(headlines) >= 5:
                    break
        except Exception:
            pass

    if not headlines:
        headlines = [
            "银发生活提示：清晨起床先在床边坐一分钟再起身",
            "医保与社保部门提醒：绝不通过电话索要验证码和转账",
            "春季多喝温开水，适度晒太阳散步二十分钟有助睡眠",
            "如需查看今日实时新闻，可随时按机顶键直接问小智",
        ]

    now_dt = datetime.datetime.now()
    wd = ["一", "二", "三", "四", "五", "六", "日"][now_dt.weekday()]
    speech = (
        f"早上好！今天是{now_dt.month}月{now_dt.day}日星期{wd}。"
        f"天气参考：{weather_line}。"
        "为您播报几条今日关注："
        + "；".join(headlines[:3])
        + "。祝您今天心情愉快，身体健康！"
    )
    res = {
        "ok": True,
        "updated_at": now_dt.strftime("%H:%M"),
        "date_str": f"{now_dt.month}月{now_dt.day}日 周{wd}",
        "weather": weather_line,
        "headlines": headlines[:5],
        "speech_text": speech,
    }
    _BRIEF_CACHE["ts"] = now
    _BRIEF_CACHE["data"] = res
    return res
