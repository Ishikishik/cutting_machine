#!/usr/bin/env python3
"""補正用の基準シート(A4、PDF)を作る。

機械の座標系のまま格子とマーカーを配置する。
はがきの位置(SHEET_*)、描ける範囲(PAPER_*)、待機位置(PARK_*)は firm/src/config/PlotterConfig.h から読むので、
設定を変えたらこのスクリプトを実行し直すだけでよい。
出力: calibration_sheet.pdf、calibration_sheet.json(後で写真を解析するときに使う配置情報)
"""
import json
import re
import sys
from pathlib import Path

import cv2
from playwright.sync_api import sync_playwright

HERE = Path(__file__).resolve().parent
CONFIG_H = HERE.parent / "firm" / "src" / "config" / "PlotterConfig.h"


def read_config(names):
    """PlotterConfig.h から const float NAME = 値; を読む。"""
    text = CONFIG_H.read_text(encoding="utf-8")
    values = {}
    for name in names:
        match = re.search(rf"\b{name}\s*=\s*(-?[0-9.]+)f?\s*;", text)
        if not match:
            sys.exit(f"{CONFIG_H} に {name} が見つからない")
        values[name] = float(match.group(1))
    return values


_cfg = read_config(["PAPER_X_MIN", "PAPER_X_MAX", "PAPER_Y_MIN", "PAPER_Y_MAX", "PARK_X", "PARK_Y",
                    "SHEET_X_MIN", "SHEET_X_MAX", "SHEET_Y_MIN", "SHEET_Y_MAX"])
SHEET = {"x_min": _cfg["SHEET_X_MIN"], "x_max": _cfg["SHEET_X_MAX"],
         "y_min": _cfg["SHEET_Y_MIN"], "y_max": _cfg["SHEET_Y_MAX"]}
PAPER = {"x_min": _cfg["PAPER_X_MIN"], "x_max": _cfg["PAPER_X_MAX"],
         "y_min": _cfg["PAPER_Y_MIN"], "y_max": _cfg["PAPER_Y_MAX"]}
PARK = (_cfg["PARK_X"], _cfg["PARK_Y"])
GRID_PITCH = 10.0

# マーカーは、はがきの四隅(描ける範囲より上と下の余白)に置く。ペンが届く必要はない
MARKER_SIZE = 8.0       # ArUco マーカーの一辺(写真で 6x6 のマスが読める大きさを残す)
MARKER_EDGE = 1.0       # はがきの辺からマーカーまでの距離
MARKER_MIN_GAP = 1.0    # 描ける範囲とマーカーの間に最低限あける距離
A4 = (210.0, 297.0)

OUT_PDF = HERE / "calibration_sheet.pdf"
OUT_JSON = HERE / "calibration_sheet.json"

center_x = (PAPER["x_min"] + PAPER["x_max"]) / 2
center_y = (PAPER["y_min"] + PAPER["y_max"]) / 2


def page_x(x):
    """機械の x [mm] を、紙面の左からの距離 [mm] にする。"""
    return A4[0] / 2 + (x - center_x)


def page_y(y):
    """機械の y [mm] を、紙面の上からの距離 [mm] にする(y は上向き)。"""
    return A4[1] / 2 - 18 - (y - center_y)


def frange(start, stop, step):
    values = []
    value = start
    while value <= stop + 1e-6:
        values.append(round(value, 6))
        value += step
    return values


def marker_rects(marker_id, x, y):
    """左下が機械座標 (x, y) の ArUco マーカーを SVG の四角形にする。"""
    dictionary = cv2.aruco.getPredefinedDictionary(cv2.aruco.DICT_4X4_50)
    cells = 6
    image = cv2.aruco.generateImageMarker(dictionary, marker_id, cells)
    cell = MARKER_SIZE / cells
    left, top = page_x(x), page_y(y + MARKER_SIZE)
    rects = [f'<rect x="{left}" y="{top}" width="{MARKER_SIZE}" height="{MARKER_SIZE}" fill="#fff"/>']
    for row in range(cells):
        for col in range(cells):
            if image[row, col] == 0:
                rects.append(
                    f'<rect x="{left + col * cell:.4f}" y="{top + row * cell:.4f}" '
                    f'width="{cell + 0.01:.4f}" height="{cell + 0.01:.4f}" fill="#000"/>'
                )
    corners = [[x, y + MARKER_SIZE], [x + MARKER_SIZE, y + MARKER_SIZE], [x + MARKER_SIZE, y], [x, y]]
    return "".join(rects), corners


def build_svg():
    parts = []
    xs = frange(PAPER["x_min"], PAPER["x_max"], GRID_PITCH)
    ys = frange(PAPER["y_min"], PAPER["y_max"], GRID_PITCH)

    for x in xs:
        parts.append(f'<line x1="{page_x(x)}" y1="{page_y(ys[0])}" x2="{page_x(x)}" y2="{page_y(ys[-1])}" '
                     'stroke="#9a9a9a" stroke-width="0.12"/>')
    for y in ys:
        parts.append(f'<line x1="{page_x(xs[0])}" y1="{page_y(y)}" x2="{page_x(xs[-1])}" y2="{page_y(y)}" '
                     'stroke="#9a9a9a" stroke-width="0.12"/>')

    for x in xs[::2]:
        parts.append(f'<text x="{page_x(x)}" y="{page_y(ys[0]) + 3.4}" text-anchor="middle" class="axis">{x:g}</text>')
    for y in ys[::2]:
        parts.append(f'<text x="{page_x(xs[0]) - 1.2}" y="{page_y(y) + 0.8}" text-anchor="end" class="axis">{y:g}</text>')

    # マーカーは、はがきの四隅に置く(左下の座標を決める)
    left = SHEET["x_min"] + MARKER_EDGE
    right = SHEET["x_max"] - MARKER_EDGE - MARKER_SIZE
    bottom = SHEET["y_min"] + MARKER_EDGE
    top = SHEET["y_max"] - MARKER_EDGE - MARKER_SIZE
    if bottom + MARKER_SIZE > PAPER["y_min"] - MARKER_MIN_GAP or top < PAPER["y_max"] + MARKER_MIN_GAP:
        sys.exit("マーカーが描ける範囲に重なる。はがきの上下の余白が足りない(MARKER_SIZE を小さくする)")
    markers = {0: (left, top), 1: (right, top), 2: (right, bottom), 3: (left, bottom)}
    layout = {}
    for marker_id, (x, y) in markers.items():
        rects, corners = marker_rects(marker_id, x, y)
        parts.append(rects)
        layout[str(marker_id)] = corners

    # 切り取り線 = はがきの外形
    parts.append(f'<rect x="{page_x(SHEET["x_min"])}" y="{page_y(SHEET["y_max"])}" '
                 f'width="{SHEET["x_max"] - SHEET["x_min"]}" height="{SHEET["y_max"] - SHEET["y_min"]}" '
                 'fill="none" stroke="#777" stroke-width="0.15" stroke-dasharray="2 1.5"/>')
    layout["_trim"] = [SHEET["x_min"], SHEET["y_min"], SHEET["x_max"], SHEET["y_max"]]

    # 描ける範囲の枠(格子の外周)
    parts.append(f'<rect x="{page_x(PAPER["x_min"])}" y="{page_y(PAPER["y_max"])}" '
                 f'width="{PAPER["x_max"] - PAPER["x_min"]}" height="{PAPER["y_max"] - PAPER["y_min"]}" '
                 'fill="none" stroke="#c8c8c8" stroke-width="0.12"/>')

    # 向きの目印(上下の余白の中央。マーカーは四隅なので重ならない)
    top_label_y = (PAPER["y_max"] + SHEET["y_max"]) / 2
    bottom_label_y = (SHEET["y_min"] + PAPER["y_min"]) / 2 - 2
    parts.append(f'<text x="{page_x(center_x)}" y="{page_y(top_label_y) + 1}" text-anchor="middle" class="note">奥(y が大きい側)</text>')
    parts.append(f'<text x="{page_x(center_x)}" y="{page_y(bottom_label_y) + 1}" text-anchor="middle" class="note">モーター側(手前)</text>')

    # 印刷倍率の確認用の目盛り
    bar_y = page_y(ys[0]) + 34
    bar_left = page_x(center_x) - 50
    parts.append(f'<line x1="{bar_left}" y1="{bar_y}" x2="{bar_left + 100}" y2="{bar_y}" stroke="#000" stroke-width="0.2"/>')
    for offset in frange(0, 100, 10):
        parts.append(f'<line x1="{bar_left + offset}" y1="{bar_y - 1.5}" x2="{bar_left + offset}" y2="{bar_y + 1.5}" '
                     'stroke="#000" stroke-width="0.2"/>')
    parts.append(f'<text x="{page_x(center_x)}" y="{bar_y + 5}" text-anchor="middle" class="note">倍率確認: この目盛りが定規で 100mm なら OK</text>')

    title_y = page_y(ys[-1]) - 34
    parts.append(f'<text x="{page_x(center_x)}" y="{title_y}" text-anchor="middle" class="title">cutting_machine 補正用シート</text>')
    parts.append(f'<text x="{page_x(center_x)}" y="{title_y + 6}" text-anchor="middle" class="note">'
                 '「実際のサイズ」または倍率 100% で印刷する(用紙に合わせて拡大縮小しない)</text>')
    parts.append(f'<text x="{page_x(center_x)}" y="{title_y + 11}" text-anchor="middle" class="note">'
                 '破線で切る。4 つのマーカーは隠さず、シートは動かないように固定する</text>')
    return "".join(parts), layout


def main():
    body, layout = build_svg()
    trim = layout.pop("_trim")
    print(f"紙の範囲: x {PAPER['x_min']:g}〜{PAPER['x_max']:g}, y {PAPER['y_min']:g}〜{PAPER['y_max']:g} mm")
    print(f"はがき(切り取り線): x {trim[0]:g}〜{trim[2]:g}, y {trim[1]:g}〜{trim[3]:g} mm"
          f"({trim[2] - trim[0]:.0f} x {trim[3] - trim[1]:.0f} mm)")
    # 待機位置がマーカーに重なると、ペンを下ろしたときに点が付き、写真でも腕がマーカーを隠す
    for marker_id, corners in layout.items():
        xs = [c[0] for c in corners]
        ys = [c[1] for c in corners]
        if min(xs) - 3 <= PARK[0] <= max(xs) + 3 and min(ys) - 3 <= PARK[1] <= max(ys) + 3:
            print(f"注意: 待機位置 {PARK} がマーカー {marker_id} に重なる。PARK_X/Y かマーカーの位置を変える")
    html = f"""<!doctype html><html lang="ja"><head><meta charset="utf-8"><style>
@page {{ size: {A4[0]}mm {A4[1]}mm; margin: 0; }}
html, body {{ margin: 0; padding: 0; }}
svg {{ display: block; width: {A4[0]}mm; height: {A4[1]}mm; }}
text {{ font-family: 'Noto Sans CJK JP', sans-serif; fill: #333; }}
.axis {{ font-size: 2.3px; fill: #777; }}
.note {{ font-size: 3px; }}
.title {{ font-size: 5px; font-weight: bold; }}
</style></head><body><svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {A4[0]} {A4[1]}">{body}</svg></body></html>"""

    with sync_playwright() as p:
        browser = p.chromium.launch()
        page = browser.new_page()
        page.set_content(html)
        page.pdf(path=str(OUT_PDF), prefer_css_page_size=True, print_background=True)
        browser.close()

    OUT_JSON.write_text(json.dumps({
        "paper": PAPER,
        "grid_pitch": GRID_PITCH,
        "marker_dictionary": "DICT_4X4_50",
        "sheet": SHEET,
        "marker_size": MARKER_SIZE,
        "markers": layout,
        "page_mm": {"origin": "page center", "center_machine": [center_x, center_y]},
    }, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
