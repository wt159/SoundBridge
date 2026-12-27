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
- 纯标准库；`--ctest` 可选（需要已配置的 `build/`，跑 `ctest -N` 与
  `ctest --show-only=json-v1` 读属性，不执行用例）。

用法：
    python scripts/audit_invariants.py                # 文档与源码交叉比对
    python scripts/audit_invariants.py --ctest        # 附加 ctest 目标数与属性守卫
"""

from __future__ import annotations

import argparse
import json
import os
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
COVERAGE_SCRIPT = ROOT / "scripts" / "coverage" / "run_linux.sh"
TEST_CMAKE = ROOT / "sdk" / "test" / "CMakeLists.txt"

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
        ("总数", total_c, len(unique)),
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
    """#592：ABI 宏（version.h）↔ 文档不变式锚双向比对 + 版本串与版本宏自洽。"""
    vh = read(VERSION_H)
    m = re.search(r"#define\s+SOUNDBRIDGE_ABI_VERSION\s+(\d+)", vh)
    if not m:
        failures.append("  [FAIL] version.h 里找不到 SOUNDBRIDGE_ABI_VERSION")
    else:
        abi = m.group(1)
        # 文档侧锚：`SOUNDBRIDGE_ABI_VERSION` **N**，取最后一条匹配（与 audit_criteria 取末条同构）。
        spec = read(INSTR_SPEC)
        anchors = list(
            re.finditer(r"`SOUNDBRIDGE_ABI_VERSION`\s+\*\*(\d+)\*\*", spec)
        )
        if not anchors:
            failures.append(
                "  [FAIL] doc/error-and-instrumentation-spec.md 找不到 "
                "`SOUNDBRIDGE_ABI_VERSION` **N** 形态的不变式锚"
            )
        else:
            last = anchors[-1]
            anchor_line = spec[: last.start()].count("\n") + 1
            if last.group(1) != abi:
                bad(
                    "SOUNDBRIDGE_ABI_VERSION（version.h ↔ 文档锚）",
                    f"doc/error-and-instrumentation-spec.md:{anchor_line} 的 {last.group(1)}",
                    f"version.h 的 {abi}",
                )
            else:
                ok(
                    "SOUNDBRIDGE_ABI_VERSION",
                    f"{abi}（version.h ↔ doc/error-and-instrumentation-spec.md:{anchor_line}）",
                )

    major = re.search(r"#define\s+SOUNDBRIDGE_VERSION_MAJOR\s+(\d+)", vh)
    minor = re.search(r"#define\s+SOUNDBRIDGE_VERSION_MINOR\s+(\d+)", vh)
    patch = re.search(r"#define\s+SOUNDBRIDGE_VERSION_PATCH\s+(\d+)", vh)
    vstr = re.search(r'#define\s+SOUNDBRIDGE_VERSION_STRING\s+"([^"]*)"', vh)
    if not (major and minor and patch and vstr):
        failures.append(
            "  [FAIL] version.h 缺 SOUNDBRIDGE_VERSION_MAJOR/MINOR/PATCH 或 SOUNDBRIDGE_VERSION_STRING"
        )
        return
    expected = f"{major.group(1)}.{minor.group(1)}.{patch.group(1)}"
    if vstr.group(1) != expected:
        bad("SOUNDBRIDGE_VERSION_STRING（版本宏自洽）", expected, vstr.group(1))
    else:
        ok("SOUNDBRIDGE_VERSION_STRING", f"{vstr.group(1)} == {expected}")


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


# ---------------------------------------------------------------- 覆盖率门禁两源一致（地图 #561 / #566）

def audit_coverage_gate() -> None:
    """#566：覆盖率门禁的两处真源数值必须一致（只比对，不硬编码阈值）。"""
    m_script = re.search(r"SB_COVERAGE_MIN_PERCENT:-(\d+)", read(COVERAGE_SCRIPT))
    m_cmake = re.search(r"SB_COVERAGE_MIN_PERCENT=(\d+)", read(TEST_CMAKE))
    if not m_script:
        failures.append(
            "  [FAIL] scripts/coverage/run_linux.sh 找不到 SB_COVERAGE_MIN_PERCENT:-<N>"
        )
        return
    if not m_cmake:
        failures.append("  [FAIL] sdk/test/CMakeLists.txt 找不到 SB_COVERAGE_MIN_PERCENT=<N>")
        return
    script_pct = int(m_script.group(1))
    cmake_pct = int(m_cmake.group(1))
    if not (1 <= script_pct <= 100 and 1 <= cmake_pct <= 100):
        bad(
            "覆盖率门禁是合法整数百分比",
            "1..100",
            f"run_linux.sh={script_pct} / CMakeLists.txt={cmake_pct}",
        )
        return
    if script_pct != cmake_pct:
        bad(
            "覆盖率门禁两源一致",
            f"run_linux.sh={script_pct} == CMakeLists.txt={cmake_pct}",
            f"{script_pct} != {cmake_pct}",
        )
        return
    ok("覆盖率门禁两源一致", f"{script_pct}%")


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


# ---------------------------------------------------------------- ctest 属性守卫（地图 #577 / #580）

# 期望值来自 2026-12-17 #580 裁决（doc/test-integrity-spec.md §7.4 的 #580 注记）。
# 真源是 sdk/test/CMakeLists.txt 与 app/CMakeLists.txt 的求值结果：用
# `ctest --show-only=json-v1` 读求值后的属性（configure 后、build 前可用），
# 锁定 15 个目标的 TIMEOUT 与 ENVIRONMENT 注入，不扫 CMakeLists 原文。
CTEST_LEGACY_TIMEOUT_60 = (
    "sdk_core_tests",
    "sdk_resample_tests",
    "sdk_decode_tests",
    "sdk_player_tests",
    "sdk_extractor_iso_tests",
    "sdk_media_smoke",
    "sdk_extractor_spec_tests",
)
CTEST_BADINPUT_TIMEOUT_60 = (
    "sdk_badinput_rejection_tests",
    "sdk_badinput_frames_tests",
    "sdk_badinput_duration_tests",
    "sdk_badinput_tags_tests",
)
CTEST_UNIT_TIMEOUT_180 = ("sdk_unit_tests", "sdk_streaming_tests", "sdk_interaction_tests")
# SB_MEDIA_DIR 经 `cmake -E env` 注入在 test 的 command 里：2 个 legacy 目标本就带
# （sdk_media_smoke / sdk_extractor_spec_tests），#567 又给 7 个 UnitTests 目标补齐，共 9 个。
CTEST_SB_MEDIA_DIR = (
    "sdk_media_smoke",
    "sdk_extractor_spec_tests",
    *CTEST_BADINPUT_TIMEOUT_60,
    *CTEST_UNIT_TIMEOUT_180,
)
CTEST_APP_UI = "sdk_app_ui_tests"
CTEST_APP_UI_ENV = ("QT_QPA_PLATFORM=offscreen", "SDL_AUDIODRIVER=dummy")


def audit_ctest_properties() -> None:
    """#580：ctest 求值后的 TIMEOUT / 环境注入 / 目标集合必须与裁决一致。"""
    build = ROOT / "build"
    if not build.is_dir():
        notes.append("  [skip] ctest 属性：build/ 不存在")
        return
    proc = subprocess.run(
        ["ctest", "--show-only=json-v1"],
        cwd=str(build),
        capture_output=True,
        text=True,
        errors="replace",
    )
    if proc.returncode != 0:
        failures.append(
            f"  [FAIL] ctest --show-only=json-v1 失败: {proc.stderr.strip()[:200]}"
        )
        return
    try:
        payload = json.loads(proc.stdout)
    except ValueError as exc:
        failures.append(f"  [FAIL] ctest --show-only=json-v1 输出不是合法 JSON: {exc}")
        return

    tests: dict[str, dict] = {}
    commands: dict[str, list] = {}
    for entry in payload.get("tests", []):
        props = {p.get("name"): p.get("value") for p in entry.get("properties", [])}
        tests[entry.get("name", "")] = props
        commands[entry.get("name", "")] = entry.get("command", [])

    expected_timeouts: dict[str, int] = {}
    for name in CTEST_LEGACY_TIMEOUT_60 + CTEST_BADINPUT_TIMEOUT_60:
        expected_timeouts[name] = 60
    for name in CTEST_UNIT_TIMEOUT_180:
        expected_timeouts[name] = 180
    expected_timeouts[CTEST_APP_UI] = 120

    if sorted(tests) != sorted(expected_timeouts):
        bad("ctest 目标名集合", sorted(expected_timeouts), sorted(tests))
    else:
        ok("ctest 目标名集合", f"{len(tests)} 个")

    mismatched = []
    for name, want in expected_timeouts.items():
        if name not in tests:
            continue
        got = tests[name].get("TIMEOUT")
        if got is None or abs(float(got) - want) > 1e-6:
            mismatched.append(f"{name}: {got} != {want}")
    if mismatched:
        failures.append(f"  [FAIL] ctest TIMEOUT 与裁决不一致: {mismatched}")
    else:
        ok("ctest TIMEOUT", "legacy+badinput=60 / unit+streaming+interaction=180 / app_ui=120")

    # SB_MEDIA_DIR 经 `cmake -E env` 注入在 test 的 command 里（不是 ENVIRONMENT 属性）。
    with_media = {
        name
        for name, cmd in commands.items()
        if any(str(token).startswith("SB_MEDIA_DIR=") for token in cmd)
    }
    want_media = set(CTEST_SB_MEDIA_DIR)
    if with_media != want_media:
        bad("ctest SB_MEDIA_DIR 注入目标", sorted(want_media), sorted(with_media))
    else:
        ok("ctest SB_MEDIA_DIR 注入目标", len(with_media))

    app_env = {str(item) for item in (tests.get(CTEST_APP_UI, {}).get("ENVIRONMENT") or [])}
    missing = [item for item in CTEST_APP_UI_ENV if item not in app_env]
    if missing:
        failures.append(f"  [FAIL] sdk_app_ui_tests 环境缺: {missing}")
    else:
        ok("sdk_app_ui_tests 环境", " + ".join(CTEST_APP_UI_ENV))


# ---------------------------------------------------------------- 错误码 / 文案 / 观测出口（地图 #549）

ERROR_HPP = ROOT / "sdk" / "ErrorCode.hpp"
ERROR_CPP = ROOT / "sdk" / "ErrorCode.cpp"
ERROR_PUBLIC_H = ROOT / "sdk" / "include" / "soundbridge" / "error.h"
ERROR_IMPL = ROOT / "sdk" / "error_impl.cpp"
CONTROLLER = ROOT / "app" / "playercontroller.cpp"
PLAYER_CONTRACT = ROOT / "doc" / "player-state-contract.md"
MUSIC_PLAYER_CPP = ROOT / "sdk" / "MusicPlayer.cpp"
METRICS_CPP = ROOT / "sdk" / "Metrics.cpp"
INSTR_SPEC = ROOT / "doc" / "error-and-instrumentation-spec.md"


def strip_comments(text: str) -> str:
    """去 C/C++ 注释（审计按代码 token 判定，注释里的关键词不算）。"""
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def enum_block(text: str, name: str) -> str:
    m = re.search(r"enum\s+class\s+" + re.escape(name) + r"\s*(?::[^{]+)?\{(.*?)\}\s*;", text, re.S)
    if not m:
        raise ValueError(f"未找到 enum class {name}")
    return m.group(1)


def enum_pairs(text: str, name: str) -> list:
    body = enum_block(text, name)
    return [
        (m.group(1), int(m.group(2), 0))
        for m in re.finditer(r"([A-Za-z_]\w*)\s*=\s*(0x[0-9a-fA-F]+|\d+)", body)
    ]


def enum_names(text: str, name: str) -> list:
    body = enum_block(text, name)
    out = []
    for chunk in body.split(","):
        chunk = chunk.strip()
        if not chunk:
            continue
        out.append(chunk.split("=", 1)[0].strip().split()[0])
    return out


def function_body(text: str, marker: str) -> str:
    idx = text.find(marker)
    if idx < 0:
        raise ValueError(f"未找到 {marker}")
    start = text.find("{", idx)
    if start < 0:
        raise ValueError(f"未找到 {marker} 的函数体")
    depth = 0
    for i in range(start, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[start + 1 : i]
    raise ValueError(f"{marker} 函数体未闭合")


def audit_error_text() -> None:
    """#551：errorReasonText 的 case 集合 == 内部枚举非 Ok 集合、无 default、不借 GetErrorInfo。"""
    internal = enum_pairs(read(ERROR_HPP), "ErrorCode")
    all_names = {name for name, _ in internal}
    try:
        body = strip_comments(
            function_body(read(CONTROLLER), "QString PlayerController::errorReasonText(")
        )
    except ValueError as exc:
        failures.append(f"  [FAIL] errorReasonText: {exc}")
        return

    cases = set(re.findall(r"case\s+soundbridge::ErrorCode::([A-Za-z_]\w*)\s*:", body))
    if cases != all_names:
        bad(
            "errorReasonText case 集合 == 枚举全集合（含 Ok）",
            sorted(all_names),
            f"缺 {sorted(all_names - cases)}，多 {sorted(cases - all_names)}",
        )
    else:
        ok("errorReasonText case 集合", len(cases))

    if re.search(r"\bdefault\s*:", body):
        failures.append("  [FAIL] errorReasonText switch 内出现 default:（新码会静默落回兜底）")
    else:
        ok("errorReasonText 无 default:", "是")

    if "GetErrorInfo" in body:
        failures.append(
            "  [FAIL] errorReasonText 体内出现 GetErrorInfo（可能把内部英文术语当用户文案外显）"
        )
    else:
        ok("errorReasonText 不借 GetErrorInfo（无术语泄漏）", "是")


def audit_unreported_codes() -> None:
    """#552：有码但不承诺上报三码只许出现在公开枚举行（+ error_impl 的 static_assert 行）。"""
    contract = read(PLAYER_CONTRACT)
    line = next(
        (ln for ln in contract.split("\n") if ln.startswith("**有码但不承诺上报**：")), None
    )
    if line is None:
        failures.append("  [FAIL] player-state-contract.md 找不到「**有码但不承诺上报**：」段落")
        return
    cut = line.find("在 `sdk/ErrorCode.cpp`")
    if cut < 0:
        cut = line.find("`sdk/ErrorCode.cpp`")
    codes = re.findall(r"`([A-Za-z_]\w*)`", line[:cut] if cut > 0 else line)
    codes = [c for c in codes if c != "ErrorCode.cpp"]
    if not codes:
        failures.append("  [FAIL] 有码但不承诺上报清单解析为空")
        return

    hits: list[str] = []
    for base, dirs, files in os.walk(ROOT / "sdk"):
        dirs[:] = [d for d in dirs if d not in ("3rdparty", "test")]
        for fn in files:
            if not fn.endswith((".h", ".hpp", ".cpp", ".cc", ".cxx")):
                continue
            if fn in ("ErrorCode.hpp", "ErrorCode.cpp"):
                continue
            path = Path(base) / fn
            rel = path.relative_to(ROOT).as_posix()
            in_static_assert = False
            for lineno, ln in enumerate(read(path).split("\n"), 1):
                if rel == "sdk/error_impl.cpp" and "static_assert" in ln:
                    in_static_assert = True
                for code in codes:
                    if not re.search(r"\b" + re.escape(code) + r"\b", ln):
                        continue
                    allowed = (
                        rel == "sdk/include/soundbridge/error.h"
                        and re.search(r"^\s*" + re.escape(code) + r"\s*=", ln)
                    ) or (rel == "sdk/error_impl.cpp" and in_static_assert)
                    if not allowed:
                        hits.append(f"{code} @ {rel}:{lineno}: {ln.strip()[:120]}")
                if rel == "sdk/error_impl.cpp" and in_static_assert and ln.rstrip().endswith(";"):
                    in_static_assert = False

    if hits:
        for hit in hits[:10]:
            failures.append(f"  [FAIL] 有码但不承诺上报新增引用: {hit}")
        failures.append(
            "  [提示] 新增上报点须先重审 action 并追加 player-state-contract.md §6.2 注记"
        )
    else:
        ok("有码但不承诺上报白名单", f"{len(codes)} 码零新增引用")


def audit_trace_guard() -> None:
    """#553：beginSegmentSwitch 调 bumpTraceId(；bumpTraceId 调 setTraceId(；Impl 构造初始化 traceId。"""
    mp = read(MUSIC_PLAYER_CPP)
    try:
        seg = strip_comments(function_body(mp, "void MusicPlayer::Impl::beginSegmentSwitch("))
        bump = strip_comments(function_body(mp, "void MusicPlayer::Impl::bumpTraceId("))
        ctor = strip_comments(function_body(mp, "MusicPlayer::Impl::Impl("))
    except ValueError as exc:
        failures.append(f"  [FAIL] trace 守卫: {exc}")
        return
    if "bumpTraceId(" not in seg:
        failures.append("  [FAIL] beginSegmentSwitch 函数体内未调用 bumpTraceId(（切歌不刷新 trace）")
    else:
        ok("beginSegmentSwitch 调 bumpTraceId", "是")
    if "setTraceId(" not in bump:
        failures.append("  [FAIL] bumpTraceId 函数体内未调用 setTraceId(（MusicPlayList 侧沿用旧 trace）")
    else:
        ok("bumpTraceId 调 setTraceId", "是")
    if "m_traceId = newTraceId();" not in ctor:
        failures.append("  [FAIL] MusicPlayer::Impl 构造函数体内未生成 m_traceId = newTraceId()（首个 play 前上报的 traceId 为空）")
    else:
        ok("Impl 构造初始化 traceId", "是")


def audit_error_codes() -> None:
    """#556：公开/内部枚举逐值对齐 + GetErrorInfo case 全集 + 兄弟枚举成员集合。"""
    pub_pairs = enum_pairs(read(ERROR_PUBLIC_H), "ErrorCode")
    int_pairs = enum_pairs(read(ERROR_HPP), "ErrorCode")
    if pub_pairs != int_pairs:
        diff = [
            (a, b)
            for a, b in zip(pub_pairs, int_pairs)
            if a != b
        ]
        bad("公开/内部 ErrorCode (name,value) 对齐", "逐值相等", f"{len(pub_pairs)} vs {len(int_pairs)}, diff={diff[:4]}")
    else:
        ok("公开/内部 ErrorCode 逐值对齐", len(pub_pairs))

    try:
        get_body = strip_comments(
            function_body(read(ERROR_CPP), "const ErrorCodeInfo &GetErrorInfo(ErrorCode code)")
        )
    except ValueError as exc:
        failures.append(f"  [FAIL] GetErrorInfo: {exc}")
        return
    cases = set(re.findall(r"case\s+ErrorCode::([A-Za-z_]\w*)\s*:", get_body))
    enum_set = {name for name, _ in int_pairs}
    if cases != enum_set:
        bad("GetErrorInfo case 集合 == 枚举名集合", sorted(enum_set), f"缺 {sorted(enum_set - cases)}，多 {sorted(cases - enum_set)}")
    else:
        ok("GetErrorInfo case 集合", len(cases))

    for ename in ("ErrorModule", "ErrorSeverity", "ErrorAction"):
        a = enum_names(read(ERROR_PUBLIC_H), ename)
        b = enum_names(read(ERROR_HPP), ename)
        if a != b:
            bad(f"{ename} 公开/内部成员集合", a, b)
        else:
            ok(f"{ename} 公开/内部成员集合", len(a))


def audit_metrics() -> None:
    """#554：必打点清单（规格表）== 代码 Record* 首参；type 一致；LogMetric 键序。"""
    spec_lines = read(INSTR_SPEC).split("\n")
    hi = next((i for i, ln in enumerate(spec_lines) if ln.startswith("| 指标名 |")), None)
    if hi is None:
        failures.append("  [FAIL] error-and-instrumentation-spec.md 找不到「| 指标名 |」必打点清单表")
        return
    spec_rows: list[tuple[str, str]] = []
    for ln in spec_lines[hi + 2 :]:
        if not ln.startswith("|"):
            break
        cells = [c.strip() for c in ln.strip().strip("|").split("|")]
        if len(cells) < 3:
            continue
        spec_rows.append((cells[0].strip("`"), cells[1]))
    spec_map = dict(spec_rows)

    code_types: dict[str, set] = {}
    for base, dirs, files in os.walk(ROOT / "sdk"):
        dirs[:] = [d for d in dirs if d not in ("3rdparty", "test")]
        for fn in files:
            if not fn.endswith((".cpp", ".hpp", ".h")):
                continue
            if fn in ("Metrics.cpp", "Metrics.h"):
                continue
            text = read(Path(base) / fn)
            for m in re.finditer(r'Record(Timing|Count|Gauge)\(\s*"([^"]+)"', text):
                t = {"Timing": "timing", "Count": "count", "Gauge": "gauge"}[m.group(1)]
                code_types.setdefault(m.group(2), set()).add(t)

    if set(code_types) != set(spec_map):
        bad("指标名集合 == 规格必打点清单", sorted(spec_map), sorted(code_types))
    else:
        ok("指标名集合 == 规格必打点清单", len(spec_map))

    mismatched = [
        f"{name}: 规格 {spec_map.get(name)} 代码 {sorted(types)}"
        for name, types in sorted(code_types.items())
        if types != {spec_map.get(name)}
    ]
    if mismatched:
        for item in mismatched:
            failures.append(f"  [FAIL] 指标 type 不一致: {item}")
    else:
        ok("每个指标 type 与 Record* 函数一致", "是")

    try:
        body = strip_comments(function_body(read(METRICS_CPP), "void LogMetric("))
    except ValueError as exc:
        failures.append(f"  [FAIL] LogMetric: {exc}")
        return
    keys = ["metric=", "type=", "value=", "unit=", "traceId=", "index=", "file="]
    offsets = [body.find(k) for k in keys]
    if any(o < 0 for o in offsets) or offsets != sorted(offsets) or len(set(offsets)) != len(offsets):
        bad("LogMetric 字段顺序", " < ".join(keys), str(dict(zip(keys, offsets))))
    else:
        ok("LogMetric 字段顺序", " < ".join(keys))


def audit_no_bare_skip() -> None:
    """跳过旁路守卫：sdk/test 下 C++ 源码（含注释）禁止裸方括号 SKIP 输出，前提跳过须走 skipCase。"""
    hits: list[str] = []
    for base, dirs, files in os.walk(ROOT / "sdk" / "test"):
        dirs[:] = [d for d in dirs if d != "3rdparty"]
        for fn in sorted(files):
            if not fn.endswith((".cpp", ".h", ".hpp")):
                continue
            path = Path(base) / fn
            rel = path.relative_to(ROOT).as_posix()
            for lineno, ln in enumerate(read(path).split("\n"), 1):
                if "[SKIP]" in ln:
                    hits.append(f"{rel}:{lineno}: {ln.strip()[:120]}")
    if hits:
        bad("裸 [SKIP] 旁路", "0 处", f"{len(hits)} 处 -> " + "; ".join(hits[:10]))
    else:
        ok("裸 [SKIP] 旁路", "0 处")


def split_shell_segments(text: str) -> list[str]:
    """按 shell 引号外分隔符（&& / || / ; / |）切段：单双引号内的分隔符属于参数内容，不切分。"""
    segs: list[str] = []
    start = 0
    i = 0
    n = len(text)
    quote = ""
    while i < n:
        ch = text[i]
        if quote == "'":
            if ch == "'":
                quote = ""
            i += 1
            continue
        if quote == '"':
            if ch == "\\" and i + 1 < n:
                i += 2
                continue
            if ch == '"':
                quote = ""
            i += 1
            continue
        if ch == "\\" and i + 1 < n:
            i += 2
            continue
        if ch in ("'", '"'):
            quote = ch
            i += 1
            continue
        if ch == ";":
            segs.append(text[start:i])
            i += 1
            start = i
            continue
        if ch == "|":
            segs.append(text[start:i])
            i += 2 if (i + 1 < n and text[i + 1] == "|") else 1
            start = i
            continue
        if ch == "&" and i + 1 < n and text[i + 1] == "&":
            segs.append(text[start:i])
            i += 2
            start = i
            continue
        i += 1
    segs.append(text[start:])
    return segs


def audit_doc_ctest_filter() -> None:
    """文档/脚本中的 ctest 过滤参数守卫：字面参数须在安全子集内可编译且至少命中 1 个真实目标。"""
    targets = sorted(
        set(
            CTEST_LEGACY_TIMEOUT_60
            + CTEST_BADINPUT_TIMEOUT_60
            + CTEST_UNIT_TIMEOUT_180
            + (CTEST_APP_UI,)
        )
    )
    r_ctest = re.compile(r"(?<![A-Za-z0-9_])ctest(?![A-Za-z0-9_])")
    r_flag = re.compile(r"(?<![A-Za-z0-9_])-R(?:\s+|=)(?:'([^']*)'|\"([^\"]*)\"|([^\s'\"`]+))")
    r_var = re.compile(r"\$(?:\{[A-Za-z_][A-Za-z0-9_]*\}|[A-Za-z_][A-Za-z0-9_]*)")
    unsafe_tokens = ("(?", "{", "[:", "\\w", "\\d", "\\s")

    bad_dialect: list[str] = []
    bad_zero: list[str] = []
    files_scanned = 0
    literals_checked = 0

    for base, dirs, files in os.walk(ROOT):
        dirs[:] = sorted(
            d for d in dirs if d not in (".git", "3rdparty") and not d.startswith("build")
        )
        for fn in sorted(files):
            if not (fn.endswith((".md", ".yml", ".yaml", ".sh", ".cmake", ".py")) or fn == "CMakeLists.txt"):
                continue
            path = Path(base) / fn
            rel = path.relative_to(ROOT).as_posix()
            is_cmake = fn == "CMakeLists.txt" or fn.endswith(".cmake")
            files_scanned += 1

            logical: list[tuple[int, str]] = []
            buf = ""
            start_lineno = 1
            in_cont = False
            for lineno, raw in enumerate(read(path).split("\n"), 1):
                line = raw[:-1] if raw.endswith("\r") else raw
                if is_cmake:
                    hash_pos = line.find("#")
                    piece = line[hash_pos:] if hash_pos >= 0 else ""
                else:
                    piece = line
                if not in_cont:
                    buf = piece
                    start_lineno = lineno
                else:
                    buf += piece
                if buf.endswith("\\"):
                    buf = buf[:-1]
                    in_cont = True
                else:
                    logical.append((start_lineno, buf))
                    in_cont = False
            if in_cont:
                logical.append((start_lineno, buf))

            for line_no, line_text in logical:
                for seg in split_shell_segments(line_text):
                    if not r_ctest.search(seg):
                        continue
                    for m in r_flag.finditer(seg):
                        pattern = next(g for g in m.groups() if g is not None).strip()
                        if r_var.search(pattern) or "$(" in pattern or "<" in pattern or ">" in pattern:
                            continue
                        where = f"{rel}:{line_no} pattern={pattern!r}"
                        if any(tok in pattern for tok in unsafe_tokens):
                            bad_dialect.append(where)
                            continue
                        try:
                            re.compile(pattern)
                        except re.error:
                            bad_dialect.append(where)
                            continue
                        literals_checked += 1
                        matched = False
                        for t in targets:
                            if re.search(pattern, t):
                                matched = True
                                break
                        if not matched:
                            bad_zero.append(where)

    if bad_dialect:
        bad(
            "文档 ctest 过滤参数在 CTest 安全子集且可编译",
            "0 处非法结构/编译错",
            f"{len(bad_dialect)} 处 -> " + "; ".join(bad_dialect[:10]),
        )
    else:
        ok("文档 ctest 过滤参数安全子集与可编译", "0 处违规")

    if bad_zero:
        bad(
            "文档 ctest 过滤参数至少命中 1 个真实目标",
            "0 处幽灵过滤",
            f"{len(bad_zero)} 处 -> " + "; ".join(bad_zero[:10]),
        )
    else:
        ok(
            "文档 ctest 过滤参数命中目标",
            f"{files_scanned} 文件 / {literals_checked} 处字面过滤全命中（目标集 {len(targets)} 个）",
        )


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
    audit_coverage_gate()
    audit_error_text()
    audit_unreported_codes()
    audit_trace_guard()
    audit_error_codes()
    audit_metrics()
    audit_no_bare_skip()
    audit_doc_ctest_filter()
    if args.ctest:
        audit_ctest()
        audit_ctest_properties()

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
