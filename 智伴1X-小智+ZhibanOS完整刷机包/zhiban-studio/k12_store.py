#!/usr/bin/env python3
"""
K12 English (300+ words, 6 units/stage), Classical Chinese (36+ full lessons with KPs),
and Grade 1-3 Storybooks store & hot-reload sync helpers.
"""

import io
import os
import re
import urllib.request
from PIL import Image, ImageOps

BASE_DIR = os.path.dirname(os.path.abspath(__file__))
DATA_DIR = os.path.join(BASE_DIR, "data")
UI_SRC = os.path.abspath(os.path.join(BASE_DIR, "..", "zhiban-ui", "src"))


def _clean_pipe(s, keep_nl=False) -> str:
    txt = str(s or "").replace("|", " ").replace("\r", "")
    if keep_nl:
        txt = txt.replace("\n", "\\n")
    else:
        txt = txt.replace("\n", " ")
    return txt.strip()


def _unescape_nl(s: str) -> str:
    return (s or "").replace("\\n", "\n")


def parse_k12_english(raw: str):
    out = []
    for ln in (raw or "").splitlines():
        ln = ln.strip()
        if not ln or ln.startswith("#"):
            continue
        p = ln.split("|")
        if len(p) >= 10:
            out.append({
                "stage": max(1, min(3, int(p[0]) if p[0].isdigit() else 1)),
                "unit": max(1, min(6, int(p[1]) if p[1].isdigit() else 1)),
                "unit_name": p[2], "word": p[3], "phonetic": p[4], "meaning": p[5],
                "collocation": p[6], "example_en": p[7], "example_cn": p[8], "tip": p[9],
            })
        elif len(p) >= 5:
            u = max(1, min(6, int(p[1]) if p[1].isdigit() else 1))
            out.append({
                "stage": max(1, min(3, int(p[0]) if p[0].isdigit() else 1)),
                "unit": u, "unit_name": f"第{u}单元", "word": p[2], "phonetic": p[3],
                "meaning": p[4], "collocation": "", "example_en": p[5] if len(p) > 5 else "",
                "example_cn": "", "tip": p[6] if len(p) > 6 else "",
            })
    return out


def dump_k12_english(items) -> str:
    lines = ["# stage|unit|unit_name|word|phonetic|meaning|collocation|example_en|example_cn|tip"]
    for x in items:
        w, m = _clean_pipe(x.get("word")), _clean_pipe(x.get("meaning"))
        if not w or not m:
            continue
        st = max(1, min(3, int(x.get("stage", 1) or 1)))
        un = max(1, min(6, int(x.get("unit", 1) or 1)))
        uname = _clean_pipe(x.get("unit_name")) or f"第{un}单元"
        lines.append(
            f"{st}|{un}|{uname}|{w}|{_clean_pipe(x.get('phonetic'))}|{m}|"
            f"{_clean_pipe(x.get('collocation'))}|{_clean_pipe(x.get('example_en'))}|"
            f"{_clean_pipe(x.get('example_cn'))}|{_clean_pipe(x.get('tip'))}"
        )
    return "\n".join(lines) + "\n"


def default_k12_english():
    p = os.path.join(DATA_DIR, "k12_english_default.txt")
    if not os.path.isfile(p):
        return []
    with open(p, "r", encoding="utf-8") as f:
        return parse_k12_english(f.read())

def parse_k12_classical(raw: str):
    lessons = []
    cur = None
    for ln in (raw or "").splitlines():
        ln = ln.strip()
        if not ln or ln.startswith("#"):
            continue
        p = ln.split("|")
        if p[0] == "LESSON" and len(p) >= 8:
            cur = {
                "stage": max(1, min(3, int(p[1]) if p[1].isdigit() else 1)),
                "order": int(p[2]) if p[2].isdigit() else len(lessons) + 1,
                "title": p[3], "author": p[4], "bg": _unescape_nl(p[5]),
                "original": _unescape_nl(p[6]), "translation": _unescape_nl(p[7]),
                "kps": [],
            }
            lessons.append(cur)
        elif p[0] == "KP" and cur is not None and len(p) >= 6:
            cur["kps"].append({
                "kind": p[1], "term": p[2], "detail": _unescape_nl(p[3]),
                "quiz_q": p[4], "quiz_a": p[5],
            })
    return lessons


def dump_k12_classical(lessons) -> str:
    lines = ["# LESSON|stage|order|title|author|bg|original|translation", "# KP|kind|term|detail|quiz_q|quiz_a"]
    for idx, ls in enumerate(lessons, 1):
        title = _clean_pipe(ls.get("title"))
        orig = _clean_pipe(ls.get("original"), keep_nl=True)
        if not title or not orig:
            continue
        st = max(1, min(3, int(ls.get("stage", 1) or 1)))
        od = int(ls.get("order", idx) or idx)
        lines.append(
            f"LESSON|{st}|{od}|{title}|{_clean_pipe(ls.get('author'))}|"
            f"{_clean_pipe(ls.get('bg'), keep_nl=True)}|{orig}|"
            f"{_clean_pipe(ls.get('translation'), keep_nl=True)}"
        )
        for kp in (ls.get("kps") or [])[:10]:
            term = _clean_pipe(kp.get("term"))
            det = _clean_pipe(kp.get("detail"), keep_nl=True)
            if not term or not det:
                continue
            lines.append(
                f"KP|{_clean_pipe(kp.get('kind')) or '实词'}|{term}|{det}|"
                f"{_clean_pipe(kp.get('quiz_q'))}|{_clean_pipe(kp.get('quiz_a'))}"
            )
    return "\n".join(lines) + "\n"


def default_k12_classical():
    p = os.path.join(DATA_DIR, "k12_classical_full_default.txt")
    if not os.path.isfile(p):
        return []
    with open(p, "r", encoding="utf-8") as f:
        return parse_k12_classical(f.read())

def _parse_c_strings(text: str):
    return [m.replace('\\"', '"') for m in re.findall(r'"((?:[^"\\]|\\.)*)"', text)]


def default_storybooks():
    path = os.path.join(UI_SRC, "storybook_data.h")
    books = []
    if not os.path.isfile(path):
        return books
    with open(path, "r", encoding="utf-8") as f:
        src = f.read()
    cur = None
    for ln in src.splitlines():
        bm = re.match(r'\s*\{(\d+),\s*(\d+),\s*"([^"]+)",\s*"([^"]*)",\s*\d+,\s*\{', ln)
        if bm:
            cur = {"kind": "bedtime" if int(bm.group(1)) == 1 else "picture",
                   "grade": int(bm.group(2)), "title": bm.group(3), "cn_title": bm.group(4), "pages": []}
            books.append(cur)
            continue
        pm = re.match(r'\s*\{(\d+),\s*(.*)\},?\s*$', ln)
        if pm and cur is not None:
            strs = _parse_c_strings(pm.group(2))
            if len(strs) >= 4:
                cur["pages"].append({"scene_id": int(pm.group(1)), "en_text": strs[0],
                                     "cn_text": strs[1], "vocab": strs[2], "image_file": strs[3]})
    return books


def parse_storybooks(raw: str):
    books, cur = [], None
    for ln in (raw or "").splitlines():
        ln = ln.strip()
        if not ln or ln.startswith("#"):
            continue
        p = ln.split("|")
        if p[0] == "BOOK" and len(p) >= 4:
            cur = {"kind": "bedtime" if p[1] in ("bedtime", "1") else "picture",
                   "grade": max(1, min(3, int(p[2]) if p[2].isdigit() else 1)),
                   "title": p[3], "cn_title": p[4] if len(p) > 4 else "", "pages": []}
            books.append(cur)
        elif p[0] == "PAGE" and cur is not None and len(p) >= 3:
            cur["pages"].append({"scene_id": int(p[1]) % 10 if p[1].isdigit() else 0,
                                 "en_text": p[2], "cn_text": p[3] if len(p) > 3 else "",
                                 "vocab": p[4] if len(p) > 4 else "", "image_file": p[5] if len(p) > 5 else ""})
    return [b for b in books if b["pages"]]


def dump_storybooks(books) -> str:
    lines = ["# BOOK|kind(picture/bedtime)|grade(1-3)|title|cn_title", "# PAGE|scene_id(0-9)|en_text|cn_text|vocab|image_file"]
    for b in books:
        title, pages = _clean_pipe(b.get("title")), b.get("pages") or []
        if not title or not pages:
            continue
        kind = "bedtime" if b.get("kind") in ("bedtime", 1, "1") else "picture"
        grade = max(1, min(3, int(b.get("grade", 1) or 1)))
        lines.append(f"BOOK|{kind}|{grade}|{title}|{_clean_pipe(b.get('cn_title'))}")
        for pg in pages[:8]:
            en = _clean_pipe(pg.get("en_text"))
            if not en:
                continue
            sid = int(pg.get("scene_id", 0) or 0) % 10
            lines.append(f"PAGE|{sid}|{en}|{_clean_pipe(pg.get('cn_text'))}|{_clean_pipe(pg.get('vocab'))}|{_clean_pipe(pg.get('image_file'))}")
    return "\n".join(lines) + "\n"


def optimize_story_image(raw_bytes: bytes) -> bytes:
    img = Image.open(io.BytesIO(raw_bytes))
    img = ImageOps.exif_transpose(img).convert("RGB")
    img = ImageOps.fit(img, (332, 246), Image.Resampling.LANCZOS)
    out = io.BytesIO()
    img.save(out, format="JPEG", quality=86, optimize=True)
    return out.getvalue()


def push_config_hot(bridge, key: str, remote_path: str, text: str):
    raw = text.encode("utf-8")
    try:
        url = f"http://{bridge.robot_ip}:9002/api/config?key={key}"
        req = urllib.request.Request(url, data=raw, method="POST", headers={"Content-Type": "text/plain; charset=utf-8"})
        with urllib.request.urlopen(req, timeout=8) as r:
            if r.status == 200:
                return "hot"
    except Exception:
        pass
    bridge.write_remote_text(remote_path, text)
    return "telnet"
