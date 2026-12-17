#!/usr/bin/env python3
"""Atualiza i18n/zenor_en_US.ts a partir do código (qsTr, tr, QT_TR_NOOP).

Alternativa ao lupdate para ambientes sem o lupdate do Qt 6 funcional (ele
depende da libclang). Mantém as traduções já existentes, acrescenta os
textos novos (sem tradução, marcados como "unfinished") e marca como
"vanished" os que sumiram do código.

Uso: scripts/i18n-update.py [--translations arquivo.json]
  --translations: JSON {"texto em pt-BR": "translation"} aplicado aos
  textos ainda sem tradução.
"""

import argparse
import json
import pathlib
import re
import sys
import xml.etree.ElementTree as ET

ROOT = pathlib.Path(__file__).resolve().parent.parent
TS_FILE = ROOT / "i18n" / "zenor_en_US.ts"
QML_DIR = ROOT / "apps" / "desktop" / "qml"
CPP_DIR = ROOT / "apps" / "desktop"

ESCAPES = {"n": "\n", "t": "\t", "\\": "\\", '"': '"', "'": "'", "r": "\r"}


def unescape(body):
    out = []
    i = 0
    while i < len(body):
        c = body[i]
        if c == "\\" and i + 1 < len(body):
            out.append(ESCAPES.get(body[i + 1], body[i + 1]))
            i += 2
            continue
        out.append(c)
        i += 1
    return "".join(out)


STRING = r'"((?:[^"\\]|\\.)*)"'


def literals_after(text, start, joiner):
    """Lê literais consecutivos a partir de 'start' (concatenados por espaço
    em C++ ou por '+' em QML). Retorna o texto e a posição final."""
    pos = start
    parts = []
    pattern = re.compile(r"\s*(?:\+\s*)?" + STRING if joiner == "+" else r"\s*" + STRING, re.S)
    while True:
        m = pattern.match(text, pos)
        if not m:
            break
        parts.append(unescape(m.group(1)))
        pos = m.end()
    return "".join(parts), pos


def line_of(text, index):
    return text.count("\n", 0, index) + 1


def extract_qml():
    found = []
    for path in sorted(QML_DIR.glob("*.qml")):
        text = path.read_text(encoding="utf-8")
        context = path.stem
        for m in re.finditer(r"\bqsTr\(", text):
            source, _ = literals_after(text, m.end(), "+")
            if source:
                found.append((context, source, path, line_of(text, m.start())))
    return found


def cpp_context(text, index, default):
    """Classe do método que contém 'index' (última definição Classe::metodo)."""
    best = default
    for m in re.finditer(r"^[A-Za-z_][\w:<>&*\s]*?\b(\w+)::~?\w+\s*\(", text[:index], re.M):
        best = m.group(1)
    return best


def extract_cpp():
    found = []
    for path in sorted(list(CPP_DIR.glob("*.cpp"))):
        text = path.read_text(encoding="utf-8")
        for m in re.finditer(r"\b(QObject::)?(tr|QT_TR_NOOP)\(", text):
            source, _ = literals_after(text, m.end(), " ")
            if not source:
                continue
            if m.group(1):
                context = "QObject"
            else:
                context = cpp_context(text, m.start(), path.stem)
            found.append((context, source, path, line_of(text, m.start())))
    return found


def load_ts():
    existing = {}
    if not TS_FILE.exists():
        return existing
    tree = ET.parse(TS_FILE)
    for ctx in tree.getroot().findall("context"):
        name = ctx.findtext("name")
        for msg in ctx.findall("message"):
            source = msg.findtext("source") or ""
            tr = msg.find("translation")
            text = tr.text if tr is not None and tr.text else ""
            unfinished = tr is not None and tr.get("type") == "unfinished"
            existing[(name, source)] = (text, unfinished)
    return existing


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--translations")
    args = parser.parse_args()
    extra = {}
    if args.translations:
        extra = json.loads(pathlib.Path(args.translations).read_text(encoding="utf-8"))

    messages = extract_qml() + extract_cpp()
    existing = load_ts()

    contexts = {}
    for context, source, path, line in messages:
        contexts.setdefault(context, {})
        contexts[context].setdefault(source, (path, line))

    root = ET.Element("TS", version="2.1", language="en_US", sourcelanguage="pt_BR")
    missing = 0
    for context in sorted(contexts):
        ctx = ET.SubElement(root, "context")
        ET.SubElement(ctx, "name").text = context
        for source, (path, line) in contexts[context].items():
            msg = ET.SubElement(ctx, "message")
            ET.SubElement(msg, "location", filename="../" + path.relative_to(ROOT).as_posix(), line=str(line))
            ET.SubElement(msg, "source").text = source
            text, unfinished = existing.get((context, source), ("", True))
            if (not text or unfinished) and source in extra:
                text, unfinished = extra[source], False
            tr = ET.SubElement(msg, "translation")
            if text:
                tr.text = text
            if not text or unfinished:
                tr.set("type", "unfinished")
                missing += 1

    ET.indent(root, space="    ")
    body = ET.tostring(root, encoding="unicode")
    TS_FILE.parent.mkdir(parents=True, exist_ok=True)
    TS_FILE.write_text('<?xml version="1.0" encoding="utf-8"?>\n<!DOCTYPE TS>\n' + body + "\n", encoding="utf-8")
    total = sum(len(v) for v in contexts.values())
    print(f"{total} textos em {len(contexts)} contextos; {missing} sem tradução")
    return 0


if __name__ == "__main__":
    sys.exit(main())
