#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""把 mini-classroom 的 JS 知识数据转成智伴 1X 小学课程页的纯文本资料。

输出目录结构（可复制到 SD 卡 /mnt/card/courses/，或刷机包 defaults/udisk/courses/）：
  index.txt      学科名|统计|简介|文件名
  math.txt       # 章节 / @ 知识点 / 正文
  chinese.txt
  english.txt
  progress.txt   空文件，运行时写入「学科序号 知识点全局序号」

资料来源：JeetChan/mini-classroom（MIT License），人教版一年级下册。
用法：python gen_course_data.py <mini_ref_dir> <output_dir>
"""
import json
import os
import re
import sys


class JsLitParser:
    """解析 JS 对象/数组字面量（key 无引号、允许 // 注释与尾逗号）"""

    def __init__(self, s):
        self.s = s
        self.i = 0
        self.n = len(s)

    def skip(self):
        while self.i < self.n:
            c = self.s[self.i]
            if c in " \t\r\n":
                self.i += 1
            elif c == "/" and self.i + 1 < self.n and self.s[self.i + 1] == "/":
                while self.i < self.n and self.s[self.i] != "\n":
                    self.i += 1
            else:
                break

    def value(self):
        self.skip()
        c = self.s[self.i]
        if c == "{":
            return self.obj()
        if c == "[":
            return self.arr()
        if c in "\"'":
            return self.string()
        m = re.match(r"-?\d+(?:\.\d+)?|true|false|null", self.s[self.i:])
        if m:
            self.i += len(m.group(0))
            if m.group(0) == "true":
                return True
            if m.group(0) == "false":
                return False
            if m.group(0) == "null":
                return None
            return float(m.group(0)) if "." in m.group(0) else int(m.group(0))
        raise ValueError("unexpected char at %d: %r" % (self.i, c))

    def string(self):
        q = self.s[self.i]
        self.i += 1
        out = []
        while self.i < self.n:
            c = self.s[self.i]
            self.i += 1
            if c == q:
                break
            if c == "\\" and self.i < self.n:
                e = self.s[self.i]
                self.i += 1
                out.append({"n": "\n", "t": "\t", "r": "\r"}.get(e, e))
            else:
                out.append(c)
        return "".join(out)

    def ident(self):
        self.skip()
        m = re.match(r"[A-Za-z_$][A-Za-z0-9_$]*", self.s[self.i:])
        if not m:
            raise ValueError("expected ident at %d" % self.i)
        self.i += len(m.group(0))
        return m.group(0)

    def obj(self):
        self.i += 1
        d = {}
        while True:
            self.skip()
            if self.s[self.i] == "}":
                self.i += 1
                return d
            k = self.ident() if self.s[self.i] not in "\"'" else self.string()
            self.skip()
            assert self.s[self.i] == ":", "expected : at %d" % self.i
            self.i += 1
            d[k] = self.value()
            self.skip()
            if self.s[self.i] == ",":
                self.i += 1

    def arr(self):
        self.i += 1
        a = []
        while True:
            self.skip()
            if self.s[self.i] == "]":
                self.i += 1
                return a
            a.append(self.value())
            self.skip()
            if self.s[self.i] == ",":
                self.i += 1
                self.skip()
                if self.s[self.i] == "]":
                    self.i += 1
                    return a
            elif self.s[self.i] == "]":
                self.i += 1
                return a
            else:
                raise ValueError("expected , or ] at %d" % self.i)


def load_consts(path):
    text = open(path, "r", encoding="utf-8").read()
    out = {}
    for m in re.finditer(r"^const\s+(\w+)\s*=\s*\[", text, re.M):
        p = JsLitParser(text)
        p.i = m.end() - 1  # 指向 '['，由 value() 解析数组
        out[m.group(1)] = p.value()
    return out


def clean(s):
    return re.sub(r"\s+", " ", str(s or "")).strip()


def write_course(path, chapters, max_lessons=60):
    """chapters: [(title, [(title, body), ...]), ...]"""
    lines = []
    total = 0
    for ch_title, lessons in chapters:
        if not lessons or total >= max_lessons:
            continue
        lines.append("# " + clean(ch_title))
        for t, body in lessons:
            if total >= max_lessons:
                break
            title = clean(t)
            b = clean(body)
            if len(b) > 1100:
                b = b[:1100] + "……"
            lines.append("@ " + title)
            if b:
                lines.append(b)
            total += 1
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    return sum(1 for l in lines if l.startswith("# ")), total


def build_math(src, out_dir):
    items = src["WordRoots"]
    groups = {}
    for it in items:
        origin = clean(it.get("origin", "综合"))
        groups.setdefault(origin, []).append(it)
    chapters = []
    for ch_name, arr in groups.items():
        lessons = []
        for it in arr:
            body = [clean(it.get("meaning", ""))]
            desc = clean(it.get("description", ""))
            if desc:
                body.append(desc)
            ex = it.get("examples") or []
            if ex:
                body.append("举例：" + "；".join(
                    clean(e.get("word", "")) + "——" + clean(e.get("explanation", ""))
                    for e in ex[:2]))
            lessons.append((it.get("root", "知识点"), "。".join(x for x in body if x) + "。"))
        chapters.append((ch_name, lessons))
    cc, lc = write_course(os.path.join(out_dir, "math.txt"), chapters)
    return "%d章 %d个知识点" % (cc, lc), "认识图形/退位减法/人民币"


def build_chinese(src, out_dir):
    chapters = []
    poems = src.get("poemsData", [])
    if poems:
        lessons = []
        for p in poems:
            lines = p.get("lines") or []
            body = "".join(clean(x) for x in lines)
            meaning = clean(p.get("meaning", ""))
            if meaning:
                body += "。译文：" + meaning
            emotion = clean(p.get("emotion", ""))
            if emotion:
                body += "。情感：" + emotion
            lessons.append(("%s（%s·%s）" % (p.get("title", ""), p.get("dynasty", ""), p.get("author", "")), body))
        chapters.append(("古诗诵读", lessons))

    lessons_data = src.get("lessonsData", [])
    if lessons_data:
        lessons = []
        for p in lessons_data:
            body = clean(p.get("content", ""))
            for k in ("summary", "meaning", "keyPoints"):
                v = p.get(k)
                if isinstance(v, str) and v:
                    body += "。" + clean(v)
                elif isinstance(v, list) and v:
                    body += "。" + "；".join(clean(x) for x in v[:3])
            lessons.append((p.get("title", "课文"), body))
        chapters.append(("课文精读", lessons))

    vocab = src.get("vocabData", [])
    if vocab:
        lessons = []
        for g in vocab:
            items = g.get("items") or []
            words = []
            for it in items:
                if isinstance(it, dict):
                    words.append(clean(it.get("word") or it.get("front") or ""))
                elif isinstance(it, str):
                    words.append(clean(it))
            body = clean(g.get("description", "")) + "：" + "、".join(x for x in words if x) if words else clean(g.get("description", ""))
            lessons.append((g.get("category", "词语"), body))
        chapters.append(("词语积累", lessons))

    syno = src.get("synonymsData", [])
    if syno:
        lessons = []
        for g in syno:
            pairs = g.get("pairs") or []
            ps = []
            for it in pairs[:12]:
                if isinstance(it, dict):
                    a = it.get("word") or it.get("front") or ""
                    b = it.get("synonym") or it.get("antonym") or it.get("back") or ""
                    if a and b:
                        ps.append("%s—%s" % (clean(a), clean(b)))
            lessons.append((g.get("type", "近义词"), "、".join(ps)))
        chapters.append(("近反义词", lessons))

    sent = src.get("sentenceData", [])
    if sent:
        lessons = []
        for g in sent:
            body = clean(g.get("structure", "")) + "。" + clean(g.get("example", ""))
            lessons.append((g.get("pattern", "句式"), body))
        chapters.append(("句式训练", lessons))

    riji = src.get("rijiData", [])
    if riji:
        lessons = []
        for g in riji:
            items = g.get("items") or []
            ps = []
            for it in items[:8]:
                if isinstance(it, dict):
                    ps.append(clean(it.get("front") or it.get("text") or ""))
            lessons.append(("%s·%s" % (g.get("unit", ""), g.get("category", "日积月累")), "；".join(x for x in ps if x)))
        chapters.append(("日积月累", lessons))

    cc, lc = write_course(os.path.join(out_dir, "chinese.txt"), chapters)
    return "%d大模块 %d项" % (cc, lc), "古诗/课文/词语/句式"


def build_english(src, out_dir):
    items = src["WordRoots"]
    groups = {}
    for it in items:
        origin = clean(it.get("origin", "核心词汇"))
        groups.setdefault(origin, []).append(it)
    chapters = []
    for ch_name, arr in groups.items():
        lessons = []
        for it in arr:
            body = [clean(it.get("meaning", ""))]
            desc = clean(it.get("description", ""))
            if desc:
                body.append(desc)
            ex = it.get("examples") or []
            if ex:
                body.append("例：" + "；".join(
                    clean(e.get("word", "")) + " " + clean(e.get("meaning", ""))
                    for e in ex[:3]))
            lessons.append((it.get("root", "Word"), "。".join(x for x in body if x) + "。"))
        chapters.append((ch_name, lessons))
    cc, lc = write_course(os.path.join(out_dir, "english.txt"), chapters)
    return "%d单元 %d课" % (cc, lc), "Basic English 核心词"


def main():
    if len(sys.argv) < 3:
        print("usage: gen_course_data.py <mini_ref_dir> <output_dir>")
        return 1
    ref, out = sys.argv[1], sys.argv[2]
    os.makedirs(out, exist_ok=True)
    math = load_consts(os.path.join(ref, "math-grade1-2-workshop_js_wordData.js"))
    cn = load_consts(os.path.join(ref, "chinese-grade1-site_js_data.js"))
    en = load_consts(os.path.join(ref, "basic-english-workshop_js_wordData.js"))
    m_meta, m_brief = build_math(math, out)
    c_meta, c_brief = build_chinese(cn, out)
    e_meta, e_brief = build_english(en, out)
    index = [
        "数学|%s|%s|math.txt" % (m_meta, m_brief),
        "语文|%s|%s|chinese.txt" % (c_meta, c_brief),
        "英语|%s|%s|english.txt" % (e_meta, e_brief),
    ]
    with open(os.path.join(out, "index.txt"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(index) + "\n")
    open(os.path.join(out, "progress.txt"), "w", encoding="utf-8").close()
    print("generated:", " | ".join(index))
    return 0


if __name__ == "__main__":
    sys.exit(main())
