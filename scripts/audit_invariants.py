#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""终态不变量核验：把三轮收口审计（#507 / #515 / #529）手搓过的复算固化下来。

为什么需要它（#531）：这三件事每轮都要重算一次，而且**裸 grep 反推不出总数**——
§9.7.2 的判据表把区间聚合成一行（`UI-S1`–`UI-S5`、`UI-S8` 是 6 条，不是 3 条），
2026-12-13 的审计里第一版解析就把这一行读成了 3，导致总数 95≠103。这类错不能靠人眼。

设计约束：
- **不引入第二真相源**。期望值一律从文档自身读（§9.7.2 的最新计数注记、`kAnchors` 的长度、
  `defaultExtractorMap` 的键），脚本只做「文档 vs 源码 vs 文档」的交叉比对，不存任何基线数字。
- 只读，不改任何文件。
- 纯标准库；`--ctest` 可选（需要已配置的 `build/`，只跑 `ctest -N`，不执行用例）。

用法：
    python scripts/audit_invariants.py                # 文档与源码交叉比对
    python scripts/audit_invariants.py --ctest        # 附加 ctest 目标数
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

SPEC = ROOT / "doc" / "app-ui-spec.md"
APP_TESTS = ROOT / "app" / "tests" / "AppUiTests.cpp"
PORTS = ROOT / "app" / "playerport.h"
VERSION_H = ROOT / "sdk" / "include" / "soundbridge" / "version.h"
FACTORY = ROOT / "sdk" / "extractor" / "ExtractorFactory.cpp"
HELPER = ROOT / "sdk" / "extractor" / "ExtractorHelper.hpp"
MATRIX = ROOT / "sdk" / "test" / "unit" / "test_media_coverage.cpp"

failures: list[str] = []
notes: list[str] = []


def ok(label: str, value) -> None:
    notes.append(f"  [ok]   {label}: {value}")


def bad(label: str, expected, actual) -> None:
    failures.append(f"  [FAIL] {label}: 期望 {expected}，实测 {actual}")


def read(path: Path) -> str:
    return path.read_text(encoding="utf-8", errors="replace")


def section(text: str, heading: str) -> str:
    """取 `### x.y.z` 起到下一个同级或更高级标题之前的正文。"""
    lines = text.split("\n")
    start = next((i for i, ln in enumerate(lines) if ln.startswith(heading)), None)
    if start is None:
        raise SystemExit(f"未找到章节 {heading}")
    out = [lines[start]]
    for ln in lines[start + 1 :]:
        if ln.startswith("### ") or ln.startswith("## "):
            break
        out.append(ln)
    return "\n".join(out)


# ---------------------------------------------------------------- 判据（§9.7.2）

RANGE = re.compile(r"UI-([A-Z]+)(\d+)\s*[–-]\s*UI-([A-Z]+)(\d+)")
SINGLE = re.compile(r"UI-([A-Z]+)(\d+)")


def expand_ids(cell: str) -> list[str]:
    """把 `UI-S1`–`UI-S5`、`UI-S8` 展开成 6 个 id（区间先吃掉，剩余部分再取单点）。"""
    flat = cell.replace("`", "")
    found: list[str] = []
    rest = RANGE.sub(
        lambda m: found.extend(
            f"UI-{m.group(1)}{n}" for n in range(int(m.group(2)), int(m.group(4)) + 1)
        )
        or "",
        flat,
    )
    found.extend(f"UI-{m.group(1)}{m.group(2)}" for m in SINGLE.finditer(rest))
    return found


def audit_criteria() -> None:
    body = section(read(SPEC), "### 9.7.2")
    rows = [ln for ln in body.split("\n") if ln.startswith("|") and "UI-" in ln]
    auto = semi = human = 0
    seen: list[str] = []

    for row in rows:
        cells = [c.strip() for c in row.strip().strip("|").split("|")]
        if len(cells) < 4:
            continue
        ids_cell, grade = cells[1], cells[2]
        ids = expand_ids(ids_cell)
        seen.extend(ids)
        # 表里显式写明分项计数的两行（LIB1–11 与 LIB12–17），以写明值为准并校验自洽。
        explicit_auto = re.search(r"自动\s*(\d+)", grade)
        explicit_semi = re.search(r"半自动\s*(\d+)", grade)
        if grade.startswith("自动（文案）"):
            # 约定：`UI-E2` 只在其人工半边计数（表尾合计行明写）。
            human += len(ids)
        elif explicit_auto and (explicit_semi or "自动" in grade):
            a = int(explicit_auto.group(1))
            s = int(explicit_semi.group(1)) if explicit_semi else 0
            if a + s != len(ids):
                bad(f"§9.7.2 行 {ids_cell} 的分项与展开条数", len(ids), f"{a}+{s}")
            auto += a
            semi += s
        elif grade == "自动":
            auto += len(ids)
        elif grade == "半自动":
            semi += len(ids)
        elif grade == "人工":
            human += len(ids)
        else:
            failures.append(f"  [FAIL] §9.7.2 未识别的分级单元格: {grade!r}（{ids_cell}）")

    unique = set(seen)
    if len(unique) != len(seen):
        dupes = sorted({i for i in seen if seen.count(i) > 1})
        failures.append(f"  [FAIL] §9.7.2 判据 id 重复: {dupes}")
    else:
        ok("§9.7.2 判据 id 唯一", len(unique))

    # 文档自身的最新计数陈述 —— 期望值只从这里来，脚本不存基线。
    # 规格里带三分级分项的计数陈述写在变更记录里（§9.7.2 自身的注记是「A → B」增量式，
    # 全量分项在文末「判据 **N**（自动 x / 半自动 y / 人工 z）」形态的最末一条），
    # 按出现顺序取最后一条，并把出处行号打出来供人核对。
    text = read(SPEC)
    pattern = re.compile(
        r"判据[^（\n]{0,10}?(\d{2,3})[^（\n]{0,6}（自动\s*(\d+)\s*/\s*半自动\s*(\d+)\s*/\s*人工\s*(\d+)）"
    )
    matches = list(pattern.finditer(text))
    if not matches:
        failures.append("  [FAIL] 规格里找不到「判据 N（自动 x / 半自动 y / 人工 z）」形式的计数陈述")
        return
    last = matches[-1]
    total_c, auto_c, semi_c, human_c = (int(v) for v in last.groups())
    ok("最新计数陈述（真源）", f"{total_c} = {auto_c}/{semi_c}/{human_c}")
    ok("计数陈述出处", f"doc/app-ui-spec.md:{text[: last.start()].count(chr(10)) + 1}")
    ok("表展开实测", f"{len(unique)} = {auto}/{semi}/{human}")

    for label, want, got in (
        ("判据总数", total_c, len(unique)),
        ("自动", auto_c, auto),
        ("半自动", semi_c, semi),
        ("人工", human_c, human),
    ):
        if want != got:
            bad(f"判据 {label}", want, got)
        else:
            ok(f"判据 {label} 一致", got)


# ---------------------------------------------------------------- 锚点 / 命令口 / ABI / 端口

def audit_anchors() -> None:
    text = read(APP_TESTS)
    m = re.search(r"const QStringList kAnchors = \{(.*?)\n\};", text, re.S)
    if not m:
        failures.append("  [FAIL] AppUiTests.cpp 里找不到 kAnchors 初始化列表")
        return
    names = re.findall(r'"([A-Za-z_][A-Za-z0-9_]*)"', m.group(1))
    if len(set(names)) != len(names):
        failures.append(f"  [FAIL] kAnchors 有重复项: {sorted({n for n in names if names.count(n) > 1})}")
    ok("锚点 kAnchors（唯一且为 UI-A1 的集合比对源）", len(names))


def audit_command_port() -> None:
    lines = [ln for ln in read(PORTS).split("\n") if re.match(r"\s*virtual\s", ln)]
    dtors = [ln for ln in lines if "~" in ln]
    if len(dtors) != 1:
        failures.append(f"  [FAIL] PlayerCommandPort 的虚析构应当恰好 1 个，实测 {len(dtors)}")
    ok("命令口 PlayerCommandPort（virtual 行 − 虚析构）", len(lines) - len(dtors))


def audit_abi() -> None:
    m = re.search(r"#define\s+SOUNDBRIDGE_ABI_VERSION\s+(\d+)", read(VERSION_H))
    if not m:
        failures.append("  [FAIL] version.h 里找不到 SOUNDBRIDGE_ABI_VERSION")
        return
    ok("SOUNDBRIDGE_ABI_VERSION", m.group(1))


def audit_app_ui_ports() -> None:
    text = read(PORTS)
    m = re.search(r"struct AppUiPorts \{(.*?)\n\};", text, re.S)
    if not m:
        failures.append("  [FAIL] playerport.h 里找不到 AppUiPorts")
        return
    fields = [
        ln
        for ln in m.group(1).split("\n")
        if ";" in ln.split("//")[0] and "(" not in ln.split("//")[0]
    ]
    ok("AppUiPorts 字段", len(fields))


# ---------------------------------------------------------------- 格式面三处清单

def audit_formats() -> None:
    registry = re.findall(
        r"REGISTER_EXTRACTOR(?:_WITH_SNIFF)?\(\s*\"(\.[^\"]+)\"", read(FACTORY)
    )
    helper = re.search(
        r"defaultExtractorMap = \{(.*?)\n\};", read(HELPER), re.S
    )
    if not helper:
        failures.append("  [FAIL] ExtractorHelper.hpp 里找不到 defaultExtractorMap")
        return
    mapped = re.findall(r"\{\s*\"(\.[^\"]+)\"\s*,", helper.group(1))

    cases = re.search(r"const MediaCase kMediaCases\[\] = \{(.*?)\n        \};", read(MATRIX), re.S)
    if not cases:
        failures.append("  [FAIL] test_media_coverage.cpp 里找不到 kMediaCases")
        return
    rows = re.findall(r"\{\s*\"([^\"]+)\"\s*,\s*\"(\.[^\"]+)\"\s*\}", cases.group(1))

    ok("工厂注册表扩展名", len(registry))
    ok("defaultExtractorMap 扩展名", len(mapped))
    ok("覆盖度矩阵", f"{len(rows)} 行 / {len(set(e for _, e in rows))} 扩展名")

    if len(set(registry)) != len(registry):
        failures.append(f"  [FAIL] 工厂注册表有重复扩展名: {sorted(registry)}")
    if len(set(mapped)) != len(mapped):
        failures.append(f"  [FAIL] defaultExtractorMap 有重复键: {sorted(mapped)}")

    missing = sorted(set(mapped) - set(registry))
    if missing:
        failures.append(f"  [FAIL] defaultExtractorMap 有键未在工厂注册: {missing}")
    else:
        ok("扫描白名单 ⊆ 工厂注册表", "是")

    extra = sorted(set(registry) - set(mapped))
    ok("只进注册表、不进扫描白名单", extra if extra else "无")

    matrix_exts = {e for _, e in rows}
    uncovered = sorted(set(mapped) - matrix_exts)
    if uncovered:
        failures.append(f"  [FAIL] 受支持扩展名没有覆盖度素材: {uncovered}")
    else:
        ok("每个受支持扩展名都有覆盖度素材", len(matrix_exts))

    stray = sorted(matrix_exts - set(mapped))
    if stray:
        failures.append(f"  [FAIL] 覆盖度矩阵里有未受支持的扩展名: {stray}")


# ---------------------------------------------------------------- 可选：ctest 目标数

def audit_ctest() -> None:
    build = ROOT / "build"
    if not build.is_dir():
        notes.append("  [skip] ctest：build/ 不存在")
        return
    proc = subprocess.run(
        ["ctest", "-N"], cwd=str(build), capture_output=True, text=True, errors="replace"
    )
    m = re.search(r"Total Tests:\s*(\d+)", proc.stdout + proc.stderr)
    if not m:
        failures.append("  [FAIL] ctest -N 未给出 Total Tests（build/ 是否已配置？）")
        return
    ok("ctest 目标", m.group(1))


def main() -> int:
    parser = argparse.ArgumentParser(description="终态不变量核验（只读）")
    parser.add_argument("--ctest", action="store_true", help="附加 ctest 目标数（需已配置 build/）")
    args = parser.parse_args()

    audit_criteria()
    audit_anchors()
    audit_command_port()
    audit_abi()
    audit_app_ui_ports()
    audit_formats()
    if args.ctest:
        audit_ctest()

    print("终态不变量核验")
    print("=" * 60)
    for line in notes:
        print(line)
    if failures:
        print("-" * 60)
        for line in failures:
            print(line)
        print(f"\n{len(failures)} 项不一致")
        return 1
    print("\n全部一致")
    return 0


if __name__ == "__main__":
    sys.exit(main())
