#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""SoundBridge GUI 观察/操作小工具（零第三方依赖，仅 Windows）。

为什么存在：本机安全策略禁止 `Add-Type`，PowerShell 侧的 UIAutomation / .NET 互操作
全部不可用，因此截图与点击只能通过 ctypes 直连 Win32。也正因如此，这里刻意不引入
Pillow / pyautogui / mss —— 换台机器、进容器都能直接跑。

子命令
------
  shot   截取窗口（或整屏）存成 PNG；默认裁到客户区
  map    打印窗口内容的亮度字符图，用来量控件坐标；刻度即 `--client` 坐标
  where  查询某个屏幕坐标落在哪个窗口，或打印窗口的位置信息
  click  点击屏幕绝对坐标，或窗口客户区内的相对坐标

窗口寻址
--------
  --window "SoundBridge"   先按标题精确匹配，失败后退化为不区分大小写的子串匹配
  --pid 1234               按进程号定位（标题重复时更稳）
  --hwnd 0x1A2B3C4         直接指定窗口句柄（十进制也接受）；优先级最高

  浮层（`Qt::Popup`：添加菜单、音量/播放列表浮层、URL 输入框）与主窗口**同进程、
  同标题**（实测 title 都是 `SoundBridge`）。`--pid` 取面积最大者、`--window` 在标题
  评分相同时再比面积，两者因此都落到主窗口；真正无标题的阴影层连候选都进不去。
  要操作浮层必须用 `--hwnd`，句柄从 `where --pid <pid>` 的「同级窗口」列表里取。

典型用法
--------
  # 1. 截一张，看界面长什么样（已是客户区，图内坐标可直接用于 --client）
  python scripts/ui.py shot --window SoundBridge --out shot.png

  # 2. 不知道按钮在哪：打字符图，按 step 像素一格读出坐标
  python scripts/ui.py map --window SoundBridge --step 10

  # 3. 用「窗口客户区坐标」点击：工具自己加窗口偏移，窗口被拖动也不受影响
  python scripts/ui.py click --window SoundBridge --client 207,654

  # 4. 先看会点到谁，不真点
  python scripts/ui.py click --window SoundBridge --client 207,654 --dry-run

  # 5. 操作没有标题的浮层：先从 where --pid 取句柄，再按句柄截/点
  python scripts/ui.py where --pid 1234
  python scripts/ui.py shot --hwnd 0x130C4C --out menu.png

坐标约定
--------
  `--client X,Y` 是**客户区坐标**（不含标题栏与边框），原点在客户区左上角，与 Qt 里
  控件的 geometry() 同一套坐标系；绝对坐标直接写 `X Y`。两种写法都支持 `--dry-run`，
  此时只打印会命中哪个窗口，不动作。

  `shot` 与 `map` 默认裁到客户区，就是为了让图上读到的数字直接能填进 `--client`；
  需要连标题栏一起看时加 `--full-window`，此时会打印客户区在图内的偏移。

  `shot` 出的 PNG 是 24bpp RGB，通道序已按 PNG 约定校正，**可以直接取色核对配色**
  （DIB 内存序是 BGR，转换在 `_dib` 里做）；`map` 的字符图按 ITU-R 601 亮度加权，
  只看明暗，不用它判断颜色。

故障排查顺序
------------
  点击「没反应」时按顺序排除，不要跳步：
    1. 坐标是否真的落在控件上。`map` 的字符图是逐像素量的，可信；`shot` 出的 PNG
       也是原始尺寸，但若被看图工具缩放显示，目视读数会偏几十到上百像素。
    2. 该点最上层窗口是不是目标 —— `where X Y` 直接回答；按 `--client` 点击时工具也会
       自动比对，被遮挡就打印警告（绝对坐标的目标本就取自该点，无需比对）。
    3. 前两步都对仍无效，再考虑换投递通道。
  `--post` 把鼠标消息直接投给窗口，坐标取自消息 `lParam`，**与真实光标位置无关**
  （2026-12-06 实测：光标钉在窗口外，投递到按钮仍能弹出菜单）。因此它解决的是
  「窗口被遮挡 / 抢不到前台」，不是「坐标算错了」——后者换通道一样点不中。

退出码
------
  0 成功 / 2 参数错误 / 3 找不到窗口或句柄无效 / 4 截图或窗口几何查询失败 /
  5 坐标落在客户区之外
"""

import argparse
import ctypes
import ctypes.wintypes as wt
import os
import struct
import sys
import time
import zlib

user32 = ctypes.windll.user32
gdi32 = ctypes.windll.gdi32
kernel32 = ctypes.windll.kernel32

SRCCOPY = 0x00CC0020
PW_RENDERFULLCONTENT = 0x00000002
MOUSEEVENTF_LEFTDOWN = 0x0002
MOUSEEVENTF_LEFTUP = 0x0004
GA_ROOT = 2

RAMP = " .:-=+*#%@"


class UiError(Exception):
    """带退出码的失败，避免到处 if/raise SystemExit。"""

    def __init__(self, message, code=1):
        super().__init__(message)
        self.code = code


# --------------------------------------------------------------------------
# Win32 基础设施
# --------------------------------------------------------------------------


def set_dpi_aware():
    """必须在任何取窗口矩形/截屏动作之前调用，否则拿到的是被虚拟化的坐标。"""
    try:
        ctypes.windll.shcore.SetProcessDpiAwareness(2)  # per-monitor v2
    except Exception:
        try:
            user32.SetProcessDPIAware()
        except Exception:
            pass


def window_title(hwnd):
    length = user32.GetWindowTextLengthW(hwnd)
    if length <= 0:
        return ""
    buf = ctypes.create_unicode_buffer(length + 1)
    user32.GetWindowTextW(hwnd, buf, length + 1)
    return buf.value


def window_class(hwnd):
    buf = ctypes.create_unicode_buffer(256)
    user32.GetClassNameW(hwnd, buf, 256)
    return buf.value


def window_pid(hwnd):
    pid = wt.DWORD(0)
    user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    return pid.value


SW_RESTORE = 9
WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202
MK_LBUTTON = 0x0001


def activate_window(hwnd):
    """把窗口提到前台。后台窗口被别的窗口盖住时，屏幕坐标点击会打到上层窗口上。

    注意：从非前台进程调用 SetForegroundWindow 常常被系统忽略，返回 False 也属正常；
    这种情况点击未必失败（Qt 5 的窗口通常仍收得到），必要时改走 --post 直接投递消息。
    """
    if user32.IsIconic(hwnd):
        user32.ShowWindow(hwnd, SW_RESTORE)
    user32.SetForegroundWindow(hwnd)
    user32.BringWindowToTop(hwnd)
    time.sleep(0.12)
    return user32.GetForegroundWindow() == hwnd


def post_click(hwnd, client_x, client_y, double=False):
    """把鼠标消息直接投给窗口：不依赖前台，也不怕被遮挡。

    坐标放在 `lParam`；Qt 5 按 `lParam` 解析位置（2026-12-06 实测：光标钉在窗口外，
    投递到按钮仍能弹出菜单），所以它与真实光标无关。也因此，它解决不了「坐标算错」，
    排查顺序见模块文档。
    """
    lparam = (client_y << 16) | (client_x & 0xFFFF)
    rounds = 2 if double else 1
    for index in range(rounds):
        user32.PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lparam)
        time.sleep(0.03)
        user32.PostMessageW(hwnd, WM_LBUTTONUP, 0, lparam)
        if index + 1 < rounds:
            time.sleep(0.06)


def process_image_name(pid):
    """取进程可执行文件名（含扩展名）。用于区分同名但不同来源的窗口。"""
    PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
    handle = kernel32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
    if not handle:
        return ""
    try:
        size = wt.DWORD(260)
        buf = ctypes.create_unicode_buffer(260)
        if kernel32.QueryFullProcessImageNameW(handle, 0, buf, ctypes.byref(size)):
            return os.path.basename(buf.value)
    finally:
        kernel32.CloseHandle(handle)
    return ""


def _window_score(hwnd, title):
    """标题只能定位到「名字」，同名窗口（例如资源管理器里同名的文件夹）需要靠进程名与窗口类区分。"""
    score = 0
    stem = os.path.splitext(process_image_name(window_pid(hwnd)))[0].lower()
    wanted = title.replace(" ", "").lower()
    if stem and stem == wanted:
        score += 100
    elif stem and (wanted in stem or stem in wanted):
        score += 60
    if window_class(hwnd).startswith("Qt"):
        score += 40
    return score


def _enum_visible(predicate):
    """枚举满足 predicate 的可见顶层窗口。predicate 只做判断，不做取值。"""
    found = []
    proto = ctypes.WINFUNCTYPE(ctypes.c_bool, wt.HWND, wt.LPARAM)

    def callback(hwnd, _):
        if user32.IsWindowVisible(hwnd) and predicate(hwnd):
            found.append(hwnd)
        return True

    user32.EnumWindows(proto(callback), 0)
    return found


def _visible_windows():
    return _enum_visible(lambda hwnd: bool(window_title(hwnd)))


def _area(hwnd):
    """窗口面积；取不到（窗口正在消失）按 0 算，让它在候选里自然落选。"""
    rect = wt.RECT()
    if not user32.GetWindowRect(hwnd, ctypes.byref(rect)):
        return 0
    return max(0, rect.right - rect.left) * max(0, rect.bottom - rect.top)


def find_window(title=None, pid=None):
    """按标题/进程号找顶层窗口；标题支持精确优先、子串兜底。

    浮层（Qt::Popup）与主窗口同进程、且会继承同一个标题，因此同名候选里按面积取
    最大者：浮层只有几百像素，主窗口不会。否则浮层在场时寻址会随机漂到浮层上。
    """
    candidates = _visible_windows()

    if pid is not None:
        matched = [h for h in candidates if window_pid(h) == int(pid)]
        if not matched:
            raise UiError("找不到 pid=%s 的可见顶层窗口" % pid, 3)
        return max(matched, key=_area)

    if not title:
        raise UiError("需要 --window / --pid / --hwnd 之一", 2)

    exact = [h for h in candidates if window_title(h) == title]
    pool = exact or [h for h in candidates if title.lower() in window_title(h).lower()]
    if pool:
        return max(pool, key=lambda h: (_window_score(h, title), _area(h)))

    raise UiError("找不到标题匹配 %r 的窗口，可见窗口有：%s"
                  % (title, ", ".join(sorted({window_title(h) for h in candidates})[:12])), 3)


def pid_windows(pid):
    """该进程全部可见顶层窗口，含没有标题的（阴影层）。

    比 _visible_windows 多出的正是无标题窗口——浮层的阴影层只有这样才看得见。
    """
    wanted = int(pid)
    return _enum_visible(lambda hwnd: window_pid(hwnd) == wanted)


def parse_hwnd(text):
    """句柄字面量：`0x` / `0X` 前缀按十六进制，其余一律十进制。"""
    body = text.strip()
    try:
        if body.lower().startswith("0x"):
            return int(body, 16)
        return int(body, 10)
    except ValueError:
        raise argparse.ArgumentTypeError("hwnd 需要 0x1A2B3C4 或十进制整数：%r" % text)


def has_target(args):
    """是否给了任一寻址参数。新增寻址方式只需改这里，避免四处判定各漏一处。"""
    return args.hwnd is not None or args.pid is not None or bool(args.window)


def resolve_target(args):
    """按 --hwnd / --pid / --window 定位窗口，--hwnd 优先。

    浮层与主窗口同名同进程，前两者按面积总会选中主窗口，因此操作浮层只能指定句柄。
    """
    hwnd = getattr(args, "hwnd", None)
    if hwnd is None:
        return find_window(getattr(args, "window", None), getattr(args, "pid", None))
    if args.window or args.pid is not None:
        print("已按 --hwnd 定位，忽略 --window / --pid")
    if not user32.IsWindow(hwnd):
        raise UiError("--hwnd 0x%X 不是有效窗口句柄" % hwnd, 3)
    if not user32.IsWindowVisible(hwnd):
        raise UiError("--hwnd 0x%X 存在但不可见（class=%s），先让它显示出来"
                      % (hwnd, window_class(hwnd)), 3)
    return hwnd


def window_rect(hwnd):
    rect = wt.RECT()
    if not user32.GetWindowRect(hwnd, ctypes.byref(rect)):
        raise UiError("GetWindowRect 失败", 4)
    return rect.left, rect.top, rect.right, rect.bottom


def client_rect(hwnd):
    """返回客户区在屏幕坐标系里的 left/top/width/height。"""
    rc = wt.RECT()
    if not user32.GetClientRect(hwnd, ctypes.byref(rc)):
        raise UiError("GetClientRect 失败", 4)
    origin = wt.POINT(0, 0)
    if not user32.ClientToScreen(hwnd, ctypes.byref(origin)):
        raise UiError("ClientToScreen 失败", 4)
    return origin.x, origin.y, rc.right - rc.left, rc.bottom - rc.top


def describe(hwnd):
    left, top, right, bottom = window_rect(hwnd)
    cx, cy, cw, ch = client_rect(hwnd)
    return ("hwnd=0x%X pid=%d class=%s title=%r window=(%d,%d) %dx%d "
            "client_origin=(%d,%d) client=%dx%d"
            % (hwnd, window_pid(hwnd), window_class(hwnd), window_title(hwnd),
               left, top, right - left, bottom - top, cx, cy, cw, ch))


def warn_if_covered(hwnd, x, y):
    """真点击打的是屏幕上最上层窗口，目标被盖住就会打到别人身上。

    只报告不阻断：遮罩层可能并不吃点击，是否继续由调用方判断。
    只在「目标由 --client 独立解析」时才有意义——绝对坐标路径的目标本就取自该点。
    """
    under = user32.WindowFromPoint(wt.POINT(x, y))
    if under and (under == hwnd or user32.IsChild(hwnd, under)
                  or user32.GetAncestor(under, GA_ROOT) == hwnd):
        return
    if not under:
        print("警告: (%d,%d) 处没有窗口，点击不会落到目标 0x%X" % (x, y, hwnd))
        return
    print("警告: (%d,%d) 处最上层是 0x%X (class=%s title=%r)，不是目标 0x%X；"
          "真点击会落到上层窗口，可加 --post 绕过遮挡"
          % (x, y, under, window_class(under), window_title(under), hwnd))


def _grab(hdc_source, src_x, src_y, width, height):
    """从某个 DC 抠一块出来，返回 top-down 的 24bpp RGB 字节串。"""
    hdc_mem = gdi32.CreateCompatibleDC(hdc_source)
    hbitmap = gdi32.CreateCompatibleBitmap(hdc_source, width, height)
    try:
        gdi32.SelectObject(hdc_mem, hbitmap)
        if not gdi32.BitBlt(hdc_mem, 0, 0, width, height, hdc_source, src_x, src_y, SRCCOPY):
            raise UiError("BitBlt 失败", 4)
        return _dib(hdc_mem, hbitmap, width, height)
    finally:
        gdi32.DeleteObject(hbitmap)
        gdi32.DeleteDC(hdc_mem)


def _bgr_to_rgb(bgr):
    """BGR 字节串换成 RGB；按切片换序，纯 C 层，1200x720 约 3 ms。"""
    rgb = bytearray(len(bgr))
    rgb[0::3] = bgr[2::3]
    rgb[1::3] = bgr[1::3]
    rgb[2::3] = bgr[0::3]
    return bytes(rgb)


def _dib(hdc_mem, hbitmap, width, height):
    # 负数高度 = 让 GetDIBits 直接按 top-down 输出，省一次整幅翻转。
    header = struct.pack("<IiiHHIIiiII", 40, width, -height, 1, 24, 0, 0, 0, 0, 0, 0)
    buf = ctypes.create_string_buffer(width * height * 3)
    got = gdi32.GetDIBits(hdc_mem, hbitmap, 0, height, buf, header, 0)
    if got != height:
        raise UiError("GetDIBits 只拿到 %s/%s 行" % (got, height), 4)
    # 24bpp BI_RGB 的内存序是 B,G,R 三字节一组（DIB 约定），而 write_png 写的是
    # R,G,B —— 这里必须换序。少了这一步整幅图红蓝通道互换：界面青色 #5edcf3 会
    # 出成 (243,220,94) 的金褐色，背景 #25242a 会成 (42,36,37)（2026-12-07 实测）。
    return _bgr_to_rgb(buf.raw)


def capture_window(hwnd):
    """优先 PrintWindow（被遮挡/在后台也能截），失败再退回屏幕抠图。

    截的是**整个窗口**（含标题栏与边框），因此图内坐标与 `--client` 的客户区坐标之间
    存在一个偏移；需要客户区坐标系请用 crop_to_client。
    """
    left, top, right, bottom = window_rect(hwnd)
    width, height = right - left, bottom - top
    if width <= 0 or height <= 0:
        raise UiError("窗口尺寸无效：%dx%d（可能已最小化）" % (width, height), 4)

    hdc_screen = user32.GetDC(0)
    hdc_mem = gdi32.CreateCompatibleDC(hdc_screen)
    hbitmap = gdi32.CreateCompatibleBitmap(hdc_screen, width, height)
    try:
        gdi32.SelectObject(hdc_mem, hbitmap)
        if user32.PrintWindow(hwnd, hdc_mem, PW_RENDERFULLCONTENT):
            try:
                return width, height, _dib(hdc_mem, hbitmap, width, height), "PrintWindow"
            except UiError:
                pass  # 某些窗口（如资源管理器）会「成功但空位图」，退回屏幕抠图
    finally:
        gdi32.DeleteObject(hbitmap)
        gdi32.DeleteDC(hdc_mem)

    return width, height, _grab(hdc_screen, left, top, width, height), "BitBlt"


def capture_screen():
    width = user32.GetSystemMetrics(0)
    height = user32.GetSystemMetrics(1)
    hdc_screen = user32.GetDC(0)
    return width, height, _grab(hdc_screen, 0, 0, width, height), "screen"


def client_offset(hwnd):
    """客户区原点相对窗口原点的偏移 (dx, dy)；无边框窗口为 (0,0)。"""
    left, top, _, _ = window_rect(hwnd)
    cx, cy, _, _ = client_rect(hwnd)
    return cx - left, cy - top


def crop_to_client(hwnd, width, height, rgb):
    """把整窗截图裁到客户区，让图内坐标与 `--client` 用同一套坐标系。"""
    dx, dy = client_offset(hwnd)
    _, _, cw, ch = client_rect(hwnd)
    if dx < 0 or dy < 0:
        raise UiError("客户区原点落在窗口外：offset=(%d,%d)" % (dx, dy), 4)
    cw = min(cw, width - dx)
    ch = min(ch, height - dy)
    if cw <= 0 or ch <= 0:
        raise UiError("客户区与截图区域不相交：offset=(%d,%d) capture=%dx%d"
                      % (dx, dy, width, height), 4)
    stride = width * 3
    row_bytes = cw * 3
    out = bytearray(row_bytes * ch)
    for row in range(ch):
        src = (row + dy) * stride + dx * 3
        out[row * row_bytes:(row + 1) * row_bytes] = rgb[src:src + row_bytes]
    return cw, ch, bytes(out)


# --------------------------------------------------------------------------
# PNG 输出（stdlib 手写，避免引入 Pillow）
# --------------------------------------------------------------------------


def write_png(path, width, height, rgb):
    stride = width * 3
    raw = bytearray()
    for y in range(height):
        raw.append(0)  # filter type 0
        raw += rgb[y * stride:(y + 1) * stride]
    compressed = zlib.compress(bytes(raw), 6)

    def chunk(tag, payload):
        return (struct.pack(">I", len(payload)) + tag + payload
                + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF))

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    with open(path, "wb") as handle:
        handle.write(b"\x89PNG\r\n\x1a\n")
        handle.write(chunk(b"IHDR", ihdr))
        handle.write(chunk(b"IDAT", compressed))
        handle.write(chunk(b"IEND", b""))


# --------------------------------------------------------------------------
# 子命令
# --------------------------------------------------------------------------


def cmd_shot(args):
    if args.all:
        if has_target(args):
            raise UiError("--all 截整个主屏，不能与 --hwnd / --window / --pid 同时用", 2)
        width, height, rgb, via = capture_screen()
    else:
        hwnd = resolve_target(args)
        print(describe(hwnd))
        width, height, rgb, via = capture_window(hwnd)
        if not args.full_window:
            width, height, rgb = crop_to_client(hwnd, width, height, rgb)
            print("已裁到客户区 %dx%d：图内坐标可直接用作 --client" % (width, height))
        else:
            dx, dy = client_offset(hwnd)
            print("整窗区域 %dx%d；客户区原点在图内 (%d,%d)，"
                  "图内坐标减该偏移才是 --client" % (width, height, dx, dy))

    out = args.out or time.strftime("ui_shot_%Y%m%d_%H%M%S.png")
    out = os.path.abspath(out)
    write_png(out, width, height, rgb)
    print("截图 %dx%d via %s -> %s" % (width, height, via, out))
    return 0


def cmd_map(args):
    hwnd = resolve_target(args)
    print(describe(hwnd))
    width, height, rgb, via = capture_window(hwnd)
    if not args.full_window:
        width, height, rgb = crop_to_client(hwnd, width, height, rgb)
    else:
        dx, dy = client_offset(hwnd)
        print("整窗区域 %dx%d；客户区原点在图内 (%d,%d)" % (width, height, dx, dy))
    stride = width * 3

    x0, y0, x1, y1 = 0, 0, width, height
    if args.region:
        parts = [int(v) for v in args.region.split(",")]
        if len(parts) != 4:
            raise UiError("--region 需要 x,y,w,h", 2)
        x0 = max(0, parts[0])
        y0 = max(0, parts[1])
        x1 = min(width, x0 + parts[2])
        y1 = min(height, y0 + parts[3])

    step = max(2, args.step)
    print("via %s, step=%d, 坐标=%s, region=(%d,%d)-(%d,%d)"
          % (via, step, "整窗" if args.full_window else "客户区", x0, y0, x1, y1))
    ruler = [" "] * ((x1 - x0) // step + 1)
    for x in range(x0, x1, step * 10):
        label = str(x)
        at = (x - x0) // step
        for i, ch in enumerate(label):
            if at + i < len(ruler):
                ruler[at + i] = ch
    print("      x:" + "".join(ruler))

    for gy in range(y0, y1, step):
        cells = []
        for gx in range(x0, x1, step):
            total = 0
            count = 0
            for y in range(gy, min(gy + step, y1), 2):
                base = y * stride
                for x in range(gx, min(gx + step, x1), 2):
                    p = base + x * 3
                    r, g, b = rgb[p], rgb[p + 1], rgb[p + 2]
                    total += (r * 299 + g * 587 + b * 114) // 1000
                    count += 1
            lum = total // max(count, 1)
            cells.append(RAMP[min(lum * len(RAMP) // 256, len(RAMP) - 1)])
        print("y=%4d |%s|" % (gy, "".join(cells)))
    return 0


def cmd_where(args):
    print("screen: %dx%d" % (user32.GetSystemMetrics(0), user32.GetSystemMetrics(1)))
    cursor = wt.POINT()
    user32.GetCursorPos(ctypes.byref(cursor))
    print("cursor: %d,%d" % (cursor.x, cursor.y))

    if args.coords:
        x, y = args.coords
        hwnd = user32.WindowFromPoint(wt.POINT(x, y))
        if not hwnd:
            print("(%d,%d) 处没有窗口" % (x, y))
            return 0
        root = user32.GetAncestor(hwnd, GA_ROOT) or hwnd
        print("(%d,%d) -> %s" % (x, y, describe(root)))

    if has_target(args):
        hwnd = resolve_target(args)
        print("目标窗口: %s" % describe(hwnd))
        if args.hwnd is None and args.pid is not None:
            # 同进程的其它顶层窗口（含无标题的浮层）：--hwnd 的取样入口。
            for sibling in pid_windows(args.pid):
                if sibling == hwnd:
                    continue
                left, top, right, bottom = window_rect(sibling)
                print("  同级窗口 0x%X class=%s title=%r (%d,%d) %dx%d"
                      % (sibling, window_class(sibling), window_title(sibling),
                         left, top, right - left, bottom - top))
    return 0


def cmd_click(args):
    if args.client:
        if not has_target(args):
            raise UiError("--client 需要配合 --window / --pid / --hwnd 使用", 2)
        if len(args.client) != 2:
            raise UiError("--client 需要 X,Y", 2)
        hwnd = resolve_target(args)
        cx, cy, cw, ch = client_rect(hwnd)
        rel_x, rel_y = args.client
        if not (0 <= rel_x < cw and 0 <= rel_y < ch):
            raise UiError("客户区坐标 (%d,%d) 超出客户区 %dx%d，放弃点击"
                          % (rel_x, rel_y, cw, ch), 5)
        x, y = cx + rel_x, cy + rel_y
        target_hwnd = hwnd
        print("目标窗口: %s" % describe(hwnd))
        print("客户区 (%d,%d) + 原点 (%d,%d) -> 屏幕 (%d,%d)" % (rel_x, rel_y, cx, cy, x, y))
    else:
        if not args.coords or len(args.coords) != 2:
            raise UiError("需要绝对坐标 X Y，或 --window ... --client X,Y", 2)
        if args.hwnd is not None:
            raise UiError("--hwnd 只对 --client 坐标有意义；绝对坐标请直接写 X Y", 2)
        x, y = args.coords
        hwnd = user32.WindowFromPoint(wt.POINT(x, y))
        target_hwnd = user32.GetAncestor(hwnd, GA_ROOT) if hwnd else 0
        print("屏幕 (%d,%d) 命中: %s"
              % (x, y, describe(target_hwnd) if target_hwnd else "无窗口"))

    if args.dry_run:
        print("--dry-run：未执行点击")
        return 0

    if args.post:
        if not args.client:
            raise UiError("--post 需要 --window/--pid/--hwnd 配 --client X,Y"
                          "（消息坐标是客户区坐标）", 2)
        post_click(target_hwnd, args.client[0], args.client[1], args.double)
        print("已投递点击事件 客户区(%d,%d)%s"
              % (args.client[0], args.client[1], "（双击）" if args.double else ""))
        return 0

    if not args.no_activate and target_hwnd:
        if activate_window(target_hwnd):
            print("窗口已激活到前台")
        else:
            print("警告: 没能把窗口提到前台；若它被其它窗口盖住，真点击会落到上层窗口")

    if target_hwnd and args.client:
        # 只有 --client 的目标是独立解析出来的；绝对坐标路径的目标就取自该点，比对无意义。
        warn_if_covered(target_hwnd, x, y)

    user32.SetCursorPos(x, y)
    time.sleep(0.05)
    bursts = 2 if args.double else 1
    for index in range(bursts):
        user32.mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0)
        time.sleep(0.03)
        user32.mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0)
        if index + 1 < bursts:
            time.sleep(0.06)
    print("已点击 (%d,%d)%s" % (x, y, "（双击）" if args.double else ""))
    return 0


def build_parser():
    parser = argparse.ArgumentParser(
        prog="ui.py",
        description="SoundBridge GUI 截图/量坐标/点击工具（零第三方依赖）",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="提示：不知道按钮坐标时先跑 `map`，按字符图读出像素位置。")
    sub = parser.add_subparsers(dest="command", required=True)

    def add_window_opts(p):
        p.add_argument("--window", "-w", help="窗口标题（精确优先，子串兜底）")
        p.add_argument("--pid", type=int, help="按进程号定位窗口")
        p.add_argument("--hwnd", type=parse_hwnd,
                       help="直接指定窗口句柄（0x1A2B3C4 或十进制）；"
                            "浮层与主窗口同名同进程，只能用这个定位")

    p_shot = sub.add_parser("shot", help="截图存 PNG（默认裁到客户区）")
    add_window_opts(p_shot)
    p_shot.add_argument("--out", "-o", help="输出文件，默认 ui_shot_<时间戳>.png")
    p_shot.add_argument("--all", action="store_true", help="截整个主屏而不是某个窗口")
    p_shot.add_argument("--full-window", action="store_true",
                        help="连标题栏与边框一起截（默认裁掉，使图内坐标 == --client）")
    p_shot.set_defaults(func=cmd_shot)

    p_map = sub.add_parser("map", help="打印亮度字符图，用来量控件坐标")
    add_window_opts(p_map)
    p_map.add_argument("--step", type=int, default=10, help="每格像素数，默认 10")
    p_map.add_argument("--region", help="只看一块区域：x,y,w,h（默认客户区坐标，"
                                        "--full-window 时为整窗坐标）")
    p_map.add_argument("--full-window", action="store_true",
                       help="不裁到客户区（默认裁剪，字符图的刻度即 --client 坐标）")
    p_map.set_defaults(func=cmd_map)

    p_where = sub.add_parser("where", help="查询坐标命中哪个窗口 / 打印窗口位置")
    add_window_opts(p_where)
    p_where.add_argument("coords", nargs="*", type=int, help="屏幕坐标 X Y（可选）")
    p_where.set_defaults(func=cmd_where)

    p_click = sub.add_parser("click", help="点击绝对坐标或客户区相对坐标")
    add_window_opts(p_click)
    p_click.add_argument("coords", nargs="*", type=int, help="屏幕绝对坐标 X Y")
    p_click.add_argument("--client", type=lambda s: [int(v) for v in s.split(",")],
                         help="客户区相对坐标 X,Y（配合 --window / --pid / --hwnd）")
    p_click.add_argument("--dry-run", action="store_true", help="只报命中窗口，不点击")
    p_click.add_argument("--double", action="store_true", help="双击")
    p_click.add_argument("--no-activate", action="store_true",
                         help="点击前不把窗口提到前台（默认会提，否则后台窗口的点击会被上层窗口截走）")
    p_click.add_argument("--post", action="store_true",
                         help="用消息投递代替真实鼠标（坐标取自 lParam，不受遮挡影响）")
    p_click.set_defaults(func=cmd_click)

    return parser


def main(argv=None):
    set_dpi_aware()
    args = build_parser().parse_args(argv)
    try:
        return args.func(args)
    except UiError as exc:
        print("错误: %s" % exc, file=sys.stderr)
        return exc.code


if __name__ == "__main__":
    sys.exit(main())
