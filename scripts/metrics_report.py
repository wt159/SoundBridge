#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""离线读取 `metric=` 日志行并聚合为数表（地图 #549 / 裁决 #554）。

本节数值只作观测记录，**不作为失败门禁**；记录失败（素材缺失 / 命令异常 / 无输出）
不得让 CI 失败，也不得被解读为判据通过。

定位：`doc/observability-contract.md` 的 L2（口径已定、CI 不可见）取数工具，
**只在本机离线运行**——不接进 CI（该规格的 O2 已裁「维持 CI 不可见」）、
不设任何阈值、不输出 PASS/FAIL。

线格式（`doc/error-and-instrumentation-spec.md` §4.3 冻结）：
    metric=<name> type=<timing|count|gauge> value=<number> [unit=<u>]
           [traceId=<id>] [index=<i>] [file=<path>]
`file=` 永远是末字段，值吞到行尾（路径可含空格）；`file=` 之后没有其他字段。
未知键忽略；不符合线格式的行跳过。

用法：
    python scripts/metrics_report.py                        # 缺省扫 ./log
    python scripts/metrics_report.py build/app/log          # 文件或目录（目录递归 *.log）
    python scripts/metrics_report.py build/app/log --by traceId
    python scripts/metrics_report.py build/app/log --json
    python scripts/metrics_report.py build/app/log --all-fields   # 逐条原样输出

退出码：0 正常（含 0 匹配行）；2 输入路径不存在 / 不可读。
"""

from __future__ import annotations

import argparse
import json
import re
import statistics
import sys
from pathlib import Path

TOKEN_RE = re.compile(r"([A-Za-z_][A-Za-z0-9_]*)=(\S*)")
REQUIRED_KEYS = ("metric", "type", "value")
KNOWN_TYPES = ("timing", "count", "gauge")


def parse_line(line: str):
    """解析一行；不匹配线格式返回 None。"""
    idx = line.find("metric=")
    if idx < 0:
        return None
    rest = line[idx:].rstrip("\r\n")
    if " file=" in rest:
        head, file_value = rest.split(" file=", 1)
        file_value = file_value.rstrip()
    else:
        head, file_value = rest, ""
    fields = {}
    for key, value in TOKEN_RE.findall(head):
        fields[key] = value
    if any(k not in fields for k in REQUIRED_KEYS):
        return None
    mtype = fields["type"]
    if mtype not in KNOWN_TYPES:
        return None
    record = {
        "name": fields["metric"],
        "type": mtype,
        "value": fields["value"],
        "unit": fields.get("unit", ""),
        "traceId": fields.get("traceId", ""),
        "index": fields.get("index", ""),
        "file": file_value,
    }
    try:
        if mtype == "gauge":
            record["number"] = float(record["value"])
        else:
            record["number"] = int(record["value"])
    except ValueError:
        return None
    return record


def collect_files(paths):
    files = []
    for raw in paths:
        path = Path(raw)
        if not path.exists():
            raise FileNotFoundError(str(path))
        if path.is_dir():
            files.extend(sorted(p for p in path.rglob("*.log") if p.is_file()))
        else:
            files.append(path)
    return files


def aggregate(records, by):
    groups = {}
    order = []
    for rec in records:
        key = (rec["name"], rec["traceId"]) if by == "traceId" else (rec["name"], "")
        if key not in groups:
            groups[key] = []
            order.append(key)
        groups[key].append(rec)

    rows = []
    for key in order:
        recs = groups[key]
        name, trace_id = key
        values = [r["number"] for r in recs]
        mtype = recs[0]["type"]
        unit = next((r["unit"] for r in recs if r["unit"]), "")
        row = {
            "name": name,
            "type": mtype,
            "unit": unit,
            "traceId": trace_id if by == "traceId" else None,
            "n": len(values),
            "min": None,
            "median": None,
            "max": None,
            "sum": None,
            "last": None,
        }
        if mtype == "timing":
            row["min"] = min(values)
            row["median"] = statistics.median(values)
            row["max"] = max(values)
        elif mtype == "count":
            row["sum"] = sum(values)
        elif mtype == "gauge":
            row["min"] = min(values)
            row["max"] = max(values)
            row["last"] = values[-1]
        rows.append(row)
    return rows


def fmt(value, mtype=None):
    if value is None:
        return "-"
    if isinstance(value, float):
        if mtype == "gauge" and float(value).is_integer():
            return f"{value:.3f}"
        if float(value).is_integer():
            return str(int(value))
        return f"{value:.3f}"
    return str(value)


def print_table(rows, by):
    headers = ["NAME", "TYPE", "UNIT"]
    if by == "traceId":
        headers.insert(0, "TRACE")
    headers += ["N", "MIN", "MEDIAN", "MAX", "SUM", "LAST"]
    table = []
    for row in rows:
        cells = [row["name"], row["type"], row["unit"] or "-"]
        if by == "traceId":
            cells.insert(0, row["traceId"] or "-")
        mtype = row["type"]
        cells += [
            str(row["n"]),
            fmt(row["min"], mtype),
            fmt(row["median"], mtype),
            fmt(row["max"], mtype),
            fmt(row["sum"], mtype),
            fmt(row["last"], mtype),
        ]
        table.append(cells)
    widths = [len(h) for h in headers]
    for cells in table:
        for i, cell in enumerate(cells):
            widths[i] = max(widths[i], len(cell))
    print("  ".join(h.ljust(widths[i]) for i, h in enumerate(headers)))
    for cells in table:
        print("  ".join(cell.ljust(widths[i]) for i, cell in enumerate(cells)))
    print(f"({len(rows)} rows)")


def print_all_fields(records):
    for rec in records:
        print(
            "\t".join(
                [
                    rec["name"] or "-",
                    rec["type"] or "-",
                    rec["value"] or "-",
                    rec["unit"] or "-",
                    rec["traceId"] or "-",
                    rec["index"] or "-",
                    rec["file"] or "-",
                ]
            )
        )
    print(f"({len(records)} records)")


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(
        description="读取 metric= 日志行并聚合（离线观测工具；非门禁、不设阈值）"
    )
    parser.add_argument(
        "paths",
        nargs="*",
        help="日志文件或目录（目录递归收集 *.log）；缺省 ./log",
    )
    parser.add_argument(
        "--by",
        choices=("name", "traceId"),
        default="name",
        help="聚合键：name（缺省，全体按名聚合）或 traceId（按名×traceId 分组）",
    )
    parser.add_argument("--json", action="store_true", help="stdout 输出 JSON")
    parser.add_argument(
        "--all-fields",
        action="store_true",
        help="不做聚合，逐条原样输出解析到的字段",
    )
    args = parser.parse_args(argv)

    paths = args.paths if args.paths else ["./log"]
    try:
        files = collect_files(paths)
    except FileNotFoundError as exc:
        print(f"metrics_report: 输入路径不存在: {exc}", file=sys.stderr)
        return 2

    records = []
    for path in files:
        try:
            with open(path, "r", encoding="utf-8", errors="replace") as handle:
                for line in handle:
                    rec = parse_line(line)
                    if rec is not None:
                        records.append(rec)
        except OSError as exc:
            print(f"metrics_report: 读取失败: {path}: {exc}", file=sys.stderr)
            return 2

    if args.all_fields:
        if args.json:
            print(json.dumps({"records": records}, ensure_ascii=False))
        else:
            print_all_fields(records)
        return 0

    rows = aggregate(records, args.by)
    if args.json:
        print(json.dumps({"rows": rows}, ensure_ascii=False))
    else:
        print_table(rows, args.by)
    return 0


if __name__ == "__main__":
    sys.exit(main())
