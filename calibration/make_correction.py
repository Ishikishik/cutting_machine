#!/usr/bin/env python3
"""補正シートの上に描いた格子の写真から、位置の補正テーブルを作る。

使い方:
    # 1 回目: 機械で corr 0 → test で描いた写真から、表を新しく作る
    python3 make_correction.py 写真.jpg
    # 2 回目以降: 表を入れたまま(corr 1)test で描いた写真から、残りのずれを今の表に足す
    python3 make_correction.py 写真.jpg --update
    # 途中の画像を debug/ に保存する
    python3 make_correction.py 写真.jpg --debug debug

手順:
    1. 4 つの ArUco マーカーから、写真 → 機械座標 [mm] の変換(ホモグラフィー)を求める
    2. 写真を真上から見た画像(1mm = 10 ピクセル)に直し、青いペンの線だけを取り出す
    3. 横線(y 一定)と縦線(x 一定)をたどり、格子の交点の位置を求める
    4. 交点ごとに「実際に描かれた位置 - 指令した位置」のずれを求める
       シートは台の印に合わせて置くので、全体の平行移動と回転も機械のずれとして補正する
       (--remove-rigid を付けると、平行移動と回転は補正しない)
    5. 「描きたい位置」ごとに「指令に足す量」(= 指令した位置 - 実際に描かれた位置)を
       表の点ごとに近くの交点で当てはめ(局所回帰。線の波や往復のずれはならす)、
       5mm 間隔の表にして firm/src/motion/CorrectionTable.h に書き出す
       ファームウェアは、描きたい位置 t に対して t + 表の値 を指令する
    6. 参考として、原点の角度のずれとリンクの長さを当てはめた結果も表示する

必要なもの: Python 3、numpy、opencv-python(cv2.aruco が使えるもの)
"""
import argparse
import json
import warnings
import math
import re
import sys
from pathlib import Path

import cv2
import numpy as np

warnings.simplefilter("ignore", np.exceptions.RankWarning if hasattr(np, "exceptions") else Warning)
np.seterr(all="ignore")

HERE = Path(__file__).resolve().parent
DEFAULT_CONFIG = HERE.parent / "firm" / "src" / "config" / "PlotterConfig.h"
DEFAULT_SHEET = HERE / "calibration_sheet.json"
DEFAULT_OUT = HERE.parent / "firm" / "src" / "motion" / "CorrectionTable.h"

SCALE = 10.0            # 真上から見た画像の 1mm あたりのピクセル数
POLY_DEGREE = 4         # 往復のずれを見積もるときに、ずれ全体に当てはめる多項式の次数
LOCAL_SIGMA_MM = 8.0    # 表の各点で、近くの交点に重みを付けて当てはめる範囲(ガウス分布の幅)
TABLE_STEP_MM = 5.0     # 表の間隔(交点は 10mm ごとだが、急に変わる場所を表しやすくする)
TRACK_STEP_MM = 0.5     # 線をたどる間隔
TRACK_WINDOW_MM = 1.5   # 次の点を探す範囲(予測位置からのずれ)
MAX_GAP_MM = 15.0       # 線が途切れていても、たどり続ける長さ


# ---------------------------------------------------------------- 設定の読み込み
def read_config(path, names):
    """PlotterConfig.h から const float NAME = 値; を読む。"""
    text = Path(path).read_text(encoding="utf-8")
    values = {}
    for name in names:
        match = re.search(rf"\b{name}\s*=\s*(-?[0-9.]+)f?\s*;", text)
        if not match:
            sys.exit(f"{path} に {name} が見つからない")
        values[name] = float(match.group(1))
    return values


def grid_values(start, stop, pitch, end_line=False):
    """start から pitch ごとに stop 以下の値を並べる。

    end_line=True のときは firm の drawGrid と同じく、割り切れなければ最後に stop を足す
    (最後の間隔だけ pitch より短くなる)。補正テーブルの格子は end_line=False で作る。
    """
    values = []
    value = start
    while value <= stop + 0.01:
        values.append(round(value, 6))
        value += pitch
    if end_line and stop - values[-1] > 0.5:
        values.append(round(stop, 6))
    return values


# ---------------------------------------------------------------- 1. マーカー → 機械座標
def photo_to_machine(image, sheet):
    """マーカーを探して、写真 → 機械座標のホモグラフィーを返す。"""
    gray = cv2.cvtColor(image, cv2.COLOR_BGR2GRAY)
    detector = cv2.aruco.ArucoDetector(cv2.aruco.getPredefinedDictionary(cv2.aruco.DICT_4X4_50))
    corners, ids, _ = detector.detectMarkers(gray)
    if ids is None:
        sys.exit("マーカーが見つからない")
    src, dst = [], []
    found = []
    for corner, marker_id in zip(corners, ids.ravel()):
        key = str(int(marker_id))
        if key not in sheet["markers"]:
            continue
        found.append(key)
        src.extend(corner[0])
        dst.extend(sheet["markers"][key])
    if len(found) < 2:
        sys.exit(f"使えるマーカーが {len(found)} 個しかない(4 個写るように撮る)")
    src = np.array(src, np.float64)
    dst = np.array(dst, np.float64)
    homography, _ = cv2.findHomography(src, dst)
    back = cv2.perspectiveTransform(src.reshape(-1, 1, 2), homography).reshape(-1, 2)
    rms = math.sqrt(((back - dst) ** 2).sum(1).mean())
    print(f"マーカー: {sorted(found)} を検出。当てはまりの誤差 {rms:.2f} mm")
    if rms > 0.5:
        print("  注意: 誤差が大きい。印刷の倍率か、マーカーの読み取りを確認する")
    return homography


def top_view(image, homography, area):
    """機械座標の area = (x0, y0, x1, y1) を、真上から見た画像にする(x は右、y は上)。"""
    x0, y0, x1, y1 = area
    to_pixel = np.array([[SCALE, 0, -x0 * SCALE], [0, -SCALE, y1 * SCALE], [0, 0, 1]])
    size = (int(round((x1 - x0) * SCALE)), int(round((y1 - y0) * SCALE)))
    return cv2.warpPerspective(image, to_pixel @ homography, size)


# ---------------------------------------------------------------- 2. 青いペンの線
def ink_mask(top):
    """青いペンの線だけを白にした画像を返す(印刷の格子は灰色なので含まれない)。"""
    hsv = cv2.cvtColor(top, cv2.COLOR_BGR2HSV)
    h, s, v = cv2.split(hsv)
    mask = ((h > 95) & (h < 140) & (s > 30) & (v > 30) & (v < 235)).astype(np.uint8) * 255
    mask = cv2.morphologyEx(mask, cv2.MORPH_OPEN, np.ones((2, 2), np.uint8))
    return cv2.dilate(mask, np.ones((3, 3), np.uint8))


# ---------------------------------------------------------------- 3. 線をたどる
def runs(line, max_len):
    """1 列(または 1 行)の中のインクのかたまりの中心を返す。長すぎるもの(交わる線)は除く。"""
    on = np.concatenate([[0], line > 0, [0]]).astype(int)
    diff = np.diff(on)
    starts, ends = np.where(diff == 1)[0], np.where(diff == -1)[0]
    return [(a + b - 1) / 2 for a, b in zip(starts, ends) if b - a <= max_len]


def trace(mask, horizontal, seed_index, seed_pos):
    """seed から両方向へ線をたどり、(進む方向の位置, 横方向の位置) の点の並びを返す。"""
    length = mask.shape[1] if horizontal else mask.shape[0]
    step = max(1, int(TRACK_STEP_MM * SCALE))
    window = TRACK_WINDOW_MM * SCALE
    max_miss = int(MAX_GAP_MM / TRACK_STEP_MM)
    points = []
    for direction in (1, -1):
        history = []
        t = seed_index
        miss = 0
        while 0 <= t < length and miss < max_miss:
            line = mask[:, t] if horizontal else mask[t, :]
            if len(history) >= 3:
                recent = np.array(history[-8:])
                fit = np.polyfit(recent[:, 0], recent[:, 1], 1)
                predicted = np.polyval(fit, t)
            else:
                predicted = history[-1][1] if history else seed_pos
            near = [c for c in runs(line, 3 * SCALE) if abs(c - predicted) < window]
            if near:
                c = min(near, key=lambda c: abs(c - predicted))
                history.append((t, c))
                points.append((t, c))
                miss = 0
            else:
                miss += 1
            t += step * direction
    points = sorted(set(points))
    return np.array(points, float)


def detect_tracks(mask, horizontal, scan_positions, min_length_mm):
    """いくつかの列(行)から線を探してたどり、線らしいものだけを返す。

    余計な線(移動中にペンが触れた跡など)は、短いもの、曲がりの大きいもの、
    傾きの大きいものとして取り除く。
    """
    tracks = []
    for t in scan_positions:
        line = mask[:, t] if horizontal else mask[t, :]
        for seed in runs(line, 3 * SCALE):
            # すでにたどった線の上なら飛ばす
            if any(len(tr) and np.min(np.abs(tr[:, 0] - t)) < SCALE and
                   abs(np.interp(t, tr[:, 0], tr[:, 1]) - seed) < 2 * SCALE for tr in tracks):
                continue
            tracks.append(trace(mask, horizontal, t, seed))
    good = []
    for tr in tracks:
        if len(tr) < 10 or tr[-1, 0] - tr[0, 0] < min_length_mm * SCALE:
            continue
        fit = np.polyfit(tr[:, 0], tr[:, 1], 3)
        residual = np.sqrt(((np.polyval(fit, tr[:, 0]) - tr[:, 1]) ** 2).mean())
        slope = np.polyfit(tr[:, 0], tr[:, 1], 1)[0]
        if residual > 1.5 * SCALE or abs(slope) > 0.6:
            continue
        good.append(tr)
    return good


def find_lines_by_count(mask, horizontal, count, scan_range):
    """count 本の線がちょうど並んでいる列(行)を探し、そこから全部の線をたどる。

    並び順で番号を付ける(格子が全部写っていて、余計な線が少ないときに確実)。見つからなければ None。
    """
    for t in scan_range:
        line = mask[:, t] if horizontal else mask[t, :]
        merged = []
        for s in sorted(runs(line, 3 * SCALE)):
            if merged and s - merged[-1] < 3 * SCALE:
                continue
            merged.append(s)
        if len(merged) == count:
            return [trace(mask, horizontal, t, s) for s in merged]
    return None


def assign_indices(lines, cross_lines, values, usable):
    """線に格子の番号(0〜len(values)-1)を付ける。返り値: {番号: 線}
    values: 線の設計上の位置 [mm](最後の間隔だけ短いことがある)

    lines と cross_lines は、どちらも (進む方向の座標, 横方向の座標) [mm] の点の並び。
    cross_lines(もう一方の向きの線)の端は、格子の端の線(0 番か count-1 番)の上にある。
    そこで、cross_lines の端ごとに、その場所での lines の位置との差を格子の間隔で割って番号を数え、
    中央値をとる。場所ごとに比べるので、格子が大きくゆがんでいても番号を取り違えない。
    usable(点): その端が、はがきの縁などで切れていなければ True
    """
    values = np.asarray(values, float)
    count = len(values)
    result = {}
    for tr in lines:
        votes = []
        for cross in cross_lines:
            for end, base in ((cross[0], values[0]), (cross[-1], values[-1])):
                if not usable(end):
                    continue
                along, across = end                  # cross の端: lines の向きで見ると (横方向, 進む方向)
                if not tr[0, 0] - 2 <= across <= tr[-1, 0] + 2:
                    continue
                here = np.interp(across, tr[:, 0], tr[:, 1])   # その場所での tr の位置
                votes.append(base + (here - along))     # 設計上の位置 [mm] の推定
        if not votes:
            continue
        # 0 番側と最後の番号側の、両方の票の中央値に一番近い線を選ぶ
        n = float(np.median(votes))
        k = int(np.argmin(np.abs(values - n)))
        gaps = np.diff(values)
        gap = min(gaps[max(k - 1, 0)], gaps[min(k, count - 2)])   # 隣の線までの短い方の間隔
        if abs(n - values[k]) > 0.35 * gap:
            continue
        if k not in result or len(tr) > len(result[k]):
            result[k] = tr
    return result


# ---------------------------------------------------------------- 3. 交点
def local_line(points, q, radius):
    """点 q の近くの点に直線を当てはめる。(中心, 向き, 一番近い点までの距離, q の両側に線があるか) を返す。"""
    d = np.hypot(points[:, 0] - q[0], points[:, 1] - q[1])
    near = points[d < radius]
    if len(near) < 5:
        return None
    center = near.mean(0)
    _, _, vt = np.linalg.svd(near - center)
    t = (near - q) @ vt[0]                           # q から線に沿った位置
    both_sides = t.min() < -2 * SCALE and t.max() > 2 * SCALE
    return center, vt[0], d.min(), both_sides


def intersections(h_lines, v_lines, h_count, v_count):
    """横線 i と縦線 j の交点(ピクセル)を {(i, j): (u, v)} で返す。h_lines、v_lines は {番号: 線}。"""
    radius = 7 * SCALE
    result = {}
    h_last, v_last = h_count - 1, v_count - 1        # 外周の線の番号
    for i, h in h_lines.items():
        hp = np.c_[h[:, 0], h[:, 1]]                 # (u, v)
        h_fit = np.polyfit(h[:, 0], h[:, 1], 3)
        for j, v in v_lines.items():
            vp = np.c_[v[:, 1], v[:, 0]]             # (u, v)
            v_fit = np.polyfit(v[:, 0], v[:, 1], 3)
            # 2 本の多項式の交点を反復で求めてから、近くの直線で細かく求め直す
            vv = np.polyval(h_fit, np.median(v[:, 1]))
            for _ in range(30):
                uu = np.polyval(v_fit, vv)
                vv = np.polyval(h_fit, uu)
            q = np.array([uu, vv])
            for _ in range(3):
                a, b = local_line(hp, q, radius), local_line(vp, q, radius)
                if a is None or b is None or a[2] > 3 * SCALE or b[2] > 3 * SCALE:
                    q = None
                    break
                # 線の途中で交わるはずなのに片方の線がそこで終わっている(かすれて途切れた)交点は使わない。
                # 線の端で交わってよいのは、格子の外周の交点だけ
                if (not a[3] and j not in (0, v_last)) or (not b[3] and i not in (0, h_last)):
                    q = None
                    break
                matrix = np.c_[a[1], -b[1]]
                if abs(np.linalg.det(matrix)) < 1e-6:
                    q = None
                    break
                t = np.linalg.solve(matrix, b[0] - a[0])
                q = a[0] + t[0] * a[1]
            if q is not None:
                result[(i, j)] = q
    return result


# ---------------------------------------------------------------- 4. ずれ
def remove_rigid(measured, nominal):
    """シートの置き方のずれ(回転と平行移動)を取り除いた measured を返す。"""
    mc, nc = measured.mean(0), nominal.mean(0)
    u, _, vt = np.linalg.svd((nominal - nc).T @ (measured - mc))
    rotation = (u @ vt).T
    if np.linalg.det(rotation) < 0:
        vt[-1] *= -1
        rotation = (u @ vt).T
    # measured ≒ rotation @ nominal + shift  →  逆に戻す
    shift = mc - rotation @ nc
    corrected = (measured - shift) @ rotation      # rotation.T @ (m - shift) を行ごとに
    angle = math.degrees(math.atan2(rotation[1, 0], rotation[0, 0]))
    return corrected, angle, shift


# ---------------------------------------------------------------- 5. なめらかな当てはめと表
def basis(x, y, cx, cy, sx, sy):
    u, w = (x - cx) / sx, (y - cy) / sy
    return np.array([u ** a * w ** b for a in range(POLY_DEGREE + 1)
                     for b in range(POLY_DEGREE + 1 - a)]).T


def fit_smooth(points, errors, parity_i, parity_j, center, span):
    """ずれ = 多項式 + 往復のずれ(線の番号の偶奇)で当てはめ、多項式の係数を返す。"""
    b = basis(points[:, 0], points[:, 1], *center, *span)
    coefs = []
    for k, parity in ((0, parity_j), (1, parity_i)):   # dx は縦線の偶奇、dy は横線の偶奇
        matrix = np.c_[b, parity]
        c, *_ = np.linalg.lstsq(matrix, errors[:, k], rcond=None)
        residual = errors[:, k] - matrix @ c
        name = "dx" if k == 0 else "dy"
        print(f"  {name}: 往復のずれ ±{abs(c[-1]):.2f} mm、なめらかな当てはめの残り {np.sqrt((residual ** 2).mean()):.2f} mm(RMS)")
        coefs.append(c[:-1])
    return coefs


def fit_direction(keys, nominal, errors, h_count, center, span):
    """描く向きで変わるずれを当てはめる。返り値: (DIR_XY, DIR_YX) の係数(それぞれ [1, u, v] の 3 つ)

    firm の drawGrid は、横線を i が偶数なら +x 向き、奇数なら -x 向きに描く。
    縦線は横線の続きで向きが交互になるので、横線の本数が偶数なら j が偶数のとき +y 向き、奇数なら逆。
    縦線の x のずれ = DIR_XY × (y の向き)、横線の y のずれ = DIR_YX × (x の向き) として、
    位置で決まるなめらかなずれ(3 次の多項式)と一緒に当てはめる。
    """
    keys = np.asarray(keys)
    u = (nominal[:, 0] - center[0]) / span[0]
    v = (nominal[:, 1] - center[1]) / span[1]
    lateral = np.c_[np.ones(len(u)), u, v]
    smooth = np.array([u ** a * v ** b for a in range(4) for b in range(4 - a)]).T
    sign_x = np.where(keys[:, 0] % 2 == 0, 1.0, -1.0)
    sign_y = np.where(keys[:, 1] % 2 == 0, 1.0, -1.0) * (1.0 if h_count % 2 == 0 else -1.0)
    result = []
    for k, sign, name in ((0, sign_y, "縦線の x"), (1, sign_x, "横線の y")):
        matrix = np.c_[lateral * sign[:, None], smooth]
        c, *_ = np.linalg.lstsq(matrix, errors[:, k], rcond=None)
        c0, *_ = np.linalg.lstsq(smooth, errors[:, k], rcond=None)
        before = np.sqrt(np.mean((errors[:, k] - smooth @ c0) ** 2))
        after = np.sqrt(np.mean((errors[:, k] - matrix @ c) ** 2))
        print(f"  {name}: 向きのずれ {c[0]:+.2f} {c[1]:+.2f}u {c[2]:+.2f}v mm"
              f"(なめらかな分を除いた残り {before:.2f} → {after:.2f} mm)")
        result.append(c[:3])
    return result


def fit_local(points, errors, parity_i, parity_j, center, span, nodes):
    """表の各点(nodes)での値を、近くの交点だけで当てはめて求める。

    全体を 1 つの多項式で表すと、手前の中央のような局所的なゆがみを表しきれない。
    そこで、表の点ごとに近くの交点へガウス分布の重みを付けて平面を当てはめる(局所回帰)。
    往復のずれ(線の番号の偶奇)は、先に全体の当てはめで見積もって取り除く。
    返り値: (表の点での dx, dy), データ点での当てはめの残り(RMS)
    """
    b = basis(points[:, 0], points[:, 1], *center, *span)
    cleaned = errors.copy()
    for k, parity in ((0, parity_j), (1, parity_i)):   # dx は縦線の偶奇、dy は横線の偶奇
        matrix = np.c_[b, parity]
        c, *_ = np.linalg.lstsq(matrix, errors[:, k], rcond=None)
        cleaned[:, k] -= c[-1] * parity
        name = "dx" if k == 0 else "dy"
        print(f"  {name}: 往復のずれ ±{abs(c[-1]):.2f} mm(取り除く)")

    def local(at, skip=None):
        d = points - at
        w = np.exp(-(d ** 2).sum(1) / (2 * LOCAL_SIGMA_MM ** 2))
        if skip is not None:
            w[skip] = 0          # その点自身を使わずに予想する(外れた点を見つけるため)
        if w.sum() < 1e-6:
            w = np.exp(-np.sqrt((d ** 2).sum(1)) / LOCAL_SIGMA_MM)   # 遠い点は、ゆるい重みで
        matrix = np.c_[np.ones(len(d)), d] * np.sqrt(w)[:, None]
        c, *_ = np.linalg.lstsq(matrix, cleaned * np.sqrt(w)[:, None], rcond=None)
        return c[0]
    # 読み取りを間違えた交点(線を取り違えたものなど)は、周りと合わないので外して当てはめ直す
    for _ in range(2):
        predicted = np.array([local(q, k) for k, q in enumerate(points)])
        norm = np.hypot(*(cleaned - predicted).T)
        bad = norm > max(1.5, 4 * np.median(norm))
        if not bad.any():
            break
        print(f"  周りと合わない交点を {bad.sum()} 個外した: "
              + ", ".join(f"({x:.0f}, {y:.0f})" for x, y in points[bad]))
        points, cleaned = points[~bad], cleaned[~bad]
    values = np.array([local(n) for n in nodes])
    fitted = np.array([local(q) for q in points])
    residual = cleaned - fitted
    for k, name in ((0, "dx"), (1, "dy")):
        print(f"  {name}: 当てはめの残り(線の波など) {np.sqrt((residual[:, k] ** 2).mean()):.2f} mm(RMS)")
    return values


def resample(xs, ys, table, nx, ny):
    """表を別の格子 (nx, ny) へ、双一次補間で写す(端の外は端の値)。"""
    out = np.empty((len(nx), len(ny)))
    for a, x in enumerate(nx):
        for b, y in enumerate(ny):
            fx = np.clip((x - xs[0]) / (xs[1] - xs[0]), 0, len(xs) - 1)
            fy = np.clip((y - ys[0]) / (ys[1] - ys[0]), 0, len(ys) - 1)
            i, j = min(int(fx), len(xs) - 2), min(int(fy), len(ys) - 2)
            u, v = fx - i, fy - j
            out[a, b] = ((1 - u) * (1 - v) * table[i, j] + u * (1 - v) * table[i + 1, j] +
                         (1 - u) * v * table[i, j + 1] + u * v * table[i + 1, j + 1])
    return out


def write_table(path, xs, ys, dx, dy, info, direction):
    def array(name, table):
        rows = ",\n".join("  {" + ", ".join(f"{v:6.2f}f" for v in row) + "}" for row in table)
        return f"const float {name}[CORR_NX][CORR_NY] = {{\n{rows},\n}};\n"
    text = f"""// 位置の補正テーブル(calibration/make_correction.py が自動生成。手で直さない)
// {info}
// 値 = 指令に足す量 [mm]。描きたい位置 t に対して、t + 値 を指令すると t に描かれる
//   (測った交点で、指令した位置 - 実際に描かれた位置 を、描かれた位置ごとに当てはめたもの)
// シートの置き方のずれ(回転と平行移動)は取り除いてある。線の波は補正しない
// 往復のずれ(描く向きで変わるずれ)は、下の DIR_XY、DIR_YX で別に補正する
// 格子: x = {xs[0]:g}〜{xs[-1]:g} mm、y = {ys[0]:g}〜{ys[-1]:g} mm、{xs[1] - xs[0]:g} mm 間隔
#pragma once

const int   CORR_NX = {len(xs)};
const int   CORR_NY = {len(ys)};
const float CORR_X0 = {xs[0]:.1f}f;
const float CORR_Y0 = {ys[0]:.1f}f;
const float CORR_STEP = {xs[1] - xs[0]:.1f}f;

// [x の番号][y の番号]
""" + array("CORR_DX", dx) + "\n" + array("CORR_DY", dy) + direction_text(direction)
    Path(path).write_text(text, encoding="utf-8")


def direction_text(direction):
    (cx, sx, cy, sy), xy, yx = direction
    numbers = lambda c: ", ".join(f"{v:.3f}f" for v in c)
    return f"""
// 描く向きで変わるずれ [mm](ペン先の摩擦で腕がたわむ分など)。ペンを下ろして動くときだけ打ち消す
// +y 向きに描くと x が DIR_XY だけずれ、+x 向きに描くと y が DIR_YX だけずれる(逆向きなら符号が逆)
// 値 = c[0] + c[1] * u + c[2] * v、u = (x - DIR_CX) / DIR_SX、v = (y - DIR_CY) / DIR_SY
const float DIR_CX = {cx:.1f}f;
const float DIR_SX = {sx:.1f}f;
const float DIR_CY = {cy:.1f}f;
const float DIR_SY = {sy:.1f}f;
const float DIR_XY[3] = {{{numbers(xy)}}};
const float DIR_YX[3] = {{{numbers(yx)}}};
"""


def read_table(path):
    """今の CorrectionTable.h を読む。(x の格子, y の格子, dx, dy) を返す。"""
    text = Path(path).read_text(encoding="utf-8")
    def value(name):
        return float(re.search(rf"{name}\s*=\s*(-?[0-9.]+)f?;", text).group(1))
    nx, ny = int(value("CORR_NX")), int(value("CORR_NY"))
    x0, y0, step = value("CORR_X0"), value("CORR_Y0"), value("CORR_STEP")
    def array(name):
        body = re.search(rf"{name}\[CORR_NX\]\[CORR_NY\] = \{{(.*?)\}};", text, re.S).group(1)
        numbers = [float(v) for v in re.findall(r"-?[0-9]+\.[0-9]+", body)]
        return np.array(numbers).reshape(nx, ny)
    xs = [round(x0 + k * step, 6) for k in range(nx)]
    ys = [round(y0 + k * step, 6) for k in range(ny)]
    def coefficients(name):         # 古い表には無い。そのときは 0
        match = re.search(rf"{name}\[3\] = \{{(.*?)\}};", text)
        return np.array([float(v) for v in re.findall(r"-?[0-9.]+", match.group(1))]) if match else np.zeros(3)
    return xs, ys, array("CORR_DX"), array("CORR_DY"), coefficients("DIR_XY"), coefficients("DIR_YX")


# ---------------------------------------------------------------- 6. 参考: 機構の当てはめ
def forward(theta_l, theta_r, p):
    """firm の forwardKinematics と同じ計算(p = d, l1, l2, e)。角度は度、配列でよい。"""
    d, l1, l2, e = p
    tl, tr = np.radians(theta_l), np.radians(theta_r)
    ax, ay = -d / 2 - l1 * np.cos(tl), l1 * np.sin(tl)
    bx, by = d / 2 + l1 * np.cos(tr), l1 * np.sin(tr)
    dx, dy = bx - ax, by - ay
    dist = np.hypot(dx, dy)
    h = np.sqrt(np.maximum(l2 ** 2 - dist ** 2 / 4, 0))
    mx, my = (ax + bx) / 2, (ay + by) / 2
    rx, ry = -dy * h / dist, dx * h / dist
    sign = np.where(ry >= 0, 1, -1)
    px, py = mx + sign * rx, my + sign * ry
    return px + (px - ax) / l2 * e, py + (py - ay) / l2 * e


def inverse(x, y, p):
    """firm の inverseKinematics と同じ計算(干渉の確認は省略)。"""
    d, l1, l2, e = p
    mx = -x
    l3 = l2 + e
    ux = mx - d / 2
    r = np.hypot(ux, y)
    pen = np.arctan2(y, ux) - np.arccos((l1 ** 2 + r ** 2 - l3 ** 2) / (2 * l1 * r))
    bx, by = d / 2 + l1 * np.cos(pen), l1 * np.sin(pen)
    px, py = bx + l2 / l3 * (mx - bx), by + l2 / l3 * (y - by)
    vx = px + d / 2
    r2 = np.hypot(vx, py)
    other = np.arctan2(py, -vx) - np.arccos((l1 ** 2 + r2 ** 2 - l2 ** 2) / (2 * l1 * r2))
    return np.degrees(pen), np.degrees(other)


def fit_mechanism(nominal, measured, link):
    """原点の角度のずれ(A、B)、リンクの長さ(L1、L2、E)、シートの置き方を当てはめる。"""
    theta_l, theta_r = inverse(nominal[:, 0], nominal[:, 1], link)
    names = ["A の原点 [度]", "B の原点 [度]", "LINK_L1", "LINK_L2", "LINK_E"]

    def model(q):
        off_a, off_b, l1, l2, e, angle, tx, ty = q
        x, y = forward(theta_l + off_a, theta_r + off_b, (link[0], l1, l2, e))
        c, s = math.cos(angle), math.sin(angle)
        return np.c_[c * x - s * y + tx, s * x + c * y + ty]

    q = np.array([0, 0, link[1], link[2], link[3], 0, 0, 0], float)
    for _ in range(50):          # ガウス・ニュートン法(数値微分)
        r = (model(q) - measured).ravel()
        jac = np.empty((r.size, q.size))
        for k in range(q.size):
            dq = np.zeros_like(q)
            dq[k] = 1e-4
            jac[:, k] = ((model(q + dq) - measured).ravel() - r) / 1e-4
        step, *_ = np.linalg.lstsq(jac, -r, rcond=None)
        q += step
        if np.abs(step).max() < 1e-7:
            break
    before = np.sqrt(((nominal - measured) ** 2).sum(1).mean())
    after = np.sqrt(((model(q) - measured) ** 2).sum(1).mean())
    print("参考: 機構の当てはめ(この値を設定に入れて描き直すと、表が小さくて済む)")
    for name, value, base in zip(names, q[:5], [0, 0, link[1], link[2], link[3]]):
        print(f"  {name}: {value:7.2f}(設定 {base:g})")
    print(f"  ずれ(RMS): {before:.2f} mm → {after:.2f} mm")


# ---------------------------------------------------------------- まとめ
def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("photo")
    parser.add_argument("--update", action="store_true",
                        help="表を入れたまま(corr 1)描いた写真から、残りのずれを今の表に足す")
    parser.add_argument("--remove-rigid", action="store_true",
                        help="全体の平行移動と回転を補正しない(シートの置き方が毎回ばらつくとき)")
    parser.add_argument("--rigid-gain", type=float, default=0.5,
                        help="--update のとき、全体の平行移動と回転を何割だけ足すか(既定 0.5)。"
                             "シートの置き方のばらつきで、更新のたびに行き過ぎるのを防ぐ")
    parser.add_argument("--sheet", default=str(DEFAULT_SHEET))
    parser.add_argument("--config", default=str(DEFAULT_CONFIG))
    parser.add_argument("--out", default=str(DEFAULT_OUT))
    parser.add_argument("--debug", help="途中の画像を保存するフォルダ")
    args = parser.parse_args()

    cfg = read_config(args.config, ["PAPER_X_MIN", "PAPER_X_MAX", "PAPER_Y_MIN", "PAPER_Y_MAX",
                                    "GRID_PITCH_MM", "LINK_D", "LINK_L1", "LINK_L2", "LINK_E"])
    sheet = json.loads(Path(args.sheet).read_text(encoding="utf-8"))
    for key in ("x_min", "x_max", "y_min", "y_max"):
        if abs(sheet["paper"][key] - cfg["PAPER_" + key.upper()]) > 0.01:
            sys.exit("シートと設定の紙の範囲が違う。make_sheet.py でシートを作り直す")
    pitch = cfg["GRID_PITCH_MM"]
    xs = grid_values(cfg["PAPER_X_MIN"], cfg["PAPER_X_MAX"], pitch, end_line=True)   # 縦線の x
    ys = grid_values(cfg["PAPER_Y_MIN"], cfg["PAPER_Y_MAX"], pitch, end_line=True)   # 横線の y

    image = cv2.imread(args.photo)
    if image is None:
        sys.exit(f"写真が読めない: {args.photo}")
    homography = photo_to_machine(image, sheet)

    # 真上から見た画像(描ける範囲より 20mm 広く)
    margin = 20
    area = (cfg["PAPER_X_MIN"] - margin, cfg["PAPER_Y_MIN"] - margin,
            cfg["PAPER_X_MAX"] + margin, cfg["PAPER_Y_MAX"] + margin)
    top = top_view(image, homography, area)
    mask = ink_mask(top)

    def to_px(x, y):
        return (x - area[0]) * SCALE, (area[3] - y) * SCALE

    def to_mm(u, v):
        return u / SCALE + area[0], area[3] - v / SCALE

    # はがきの外(台やテープの影)とマーカーの上は、線を探す対象から外す
    sheet_rect = sheet.get("sheet") or {"x_min": area[0], "x_max": area[2], "y_min": area[1], "y_max": area[3]}
    keep = np.zeros_like(mask)
    u0, v0 = to_px(sheet_rect["x_min"] + 1.5, sheet_rect["y_max"] - 1.5)
    u1, v1 = to_px(sheet_rect["x_max"] - 1.5, sheet_rect["y_min"] + 1.5)
    keep[int(v0):int(v1), int(u0):int(u1)] = 255
    for corners in sheet["markers"].values():
        cx = [c[0] for c in corners]
        cy = [c[1] for c in corners]
        u0, v0 = to_px(min(cx) - 1, max(cy) + 1)
        u1, v1 = to_px(max(cx) + 1, min(cy) - 1)
        keep[int(v0):int(v1), int(u0):int(u1)] = 0
    mask = cv2.bitwise_and(mask, keep)

    # 線を探す。横線は x = -50〜50 の列、縦線は y が紙の中ほどの行から、たどり始める
    mid_y = (cfg["PAPER_Y_MIN"] + cfg["PAPER_Y_MAX"]) / 2
    cols = [int(to_px(x, 0)[0]) for x in np.arange(-50, 51, 5)]
    rows = [int(to_px(0, y)[1]) for y in np.arange(mid_y - 25, mid_y + 26, 5)]
    h_tracks = detect_tracks(mask, True, cols, 40)     # 点は (u, v)
    v_tracks = detect_tracks(mask, False, rows, 25)    # 点は (v, u)

    # 番号を付ける(縦線の端 = 横線の 0 番と最後の位置、横線の端 = 縦線の 0 番と最後の位置)
    # mm に直す。横線は (x, y)、縦線は (y, x) の並び(どちらも進む方向の座標が増える順)
    def h_mm(tr):
        return np.c_[area[0] + tr[:, 0] / SCALE, area[3] - tr[:, 1] / SCALE]
    def v_mm(tr):
        return np.c_[area[3] - tr[:, 0] / SCALE, area[0] + tr[:, 1] / SCALE][::-1]
    h_in_mm = [h_mm(tr) for tr in h_tracks]
    v_in_mm = [v_mm(tr) for tr in v_tracks]

    def usable(point):           # 端がはがきの縁から 3mm 以上内側
        a, b = point
        return all(sheet_rect["x_min"] + 3 < c < sheet_rect["x_max"] - 3 or
                   sheet_rect["y_min"] + 3 < c < sheet_rect["y_max"] - 3 for c in (a, b))

    def usable_h_end(point):     # 横線の端 (x, y)
        x, y = point
        return sheet_rect["x_min"] + 3 < x < sheet_rect["x_max"] - 3

    def usable_v_end(point):     # 縦線の端 (y, x)
        y, x = point
        return sheet_rect["y_min"] + 3 < y < sheet_rect["y_max"] - 3

    # 横線の番号: 縦線の端(y が最小 = 0 番、最大 = 最後)を基準に数える
    h_index = assign_indices(h_in_mm, [v for v in v_in_mm], ys, usable_v_end)
    # 縦線の番号: 横線の端(x が最小 = 0 番、最大 = 最後)を基準に数える
    v_index = assign_indices(v_in_mm, [h for h in h_in_mm], xs, usable_h_end)
    # 番号 → 元のピクセルの線
    h_lines = {k: h_tracks[[id(a) for a in h_in_mm].index(id(tr))] for k, tr in h_index.items()}
    v_lines = {k: v_tracks[[id(a) for a in v_in_mm].index(id(tr))] for k, tr in v_index.items()}
    candidates = [("端から数える", h_lines, v_lines)]

    # もう 1 つの方法: 線がちょうどの本数並んでいる場所から、並び順で番号を付ける
    # 中央から外へ向かって探す(端ほど余計な線や欠けが多い)
    mid_x = (cfg["PAPER_X_MIN"] + cfg["PAPER_X_MAX"]) / 2
    cols_all = [int(to_px(mid_x + k * sgn, 0)[0]) for k in np.arange(0, 40, 0.7) for sgn in (1, -1)]
    rows_all = [int(to_px(0, mid_y + k * sgn)[1]) for k in np.arange(0, 25, 0.7) for sgn in (1, -1)]
    h_count = find_lines_by_count(mask, True, len(ys), cols_all)
    v_count = find_lines_by_count(mask, False, len(xs), rows_all)
    if h_count and v_count:
        h_count.sort(key=lambda h: -np.median(h[:, 1]))      # y の小さい順
        v_count.sort(key=lambda v: np.median(v[:, 1]))       # x の小さい順
        candidates.append(("並び順", dict(enumerate(h_count)), dict(enumerate(v_count))))

    # 番号の付け方が正しければ、ずれはなめらかになる。なめらかな当てはめの残りが小さい方を使う
    def score(h, v):
        c = intersections(h, v, len(ys), len(xs))
        if len(c) < 0.5 * len(xs) * len(ys):
            return None, c
        k = sorted(c)
        nom = np.array([(xs[j], ys[i]) for i, j in k])
        mea = np.array([to_mm(*c[q]) for q in k])
        b0 = basis(nom[:, 0], nom[:, 1], (xs[0] + xs[-1]) / 2, (ys[0] + ys[-1]) / 2,
                   (xs[-1] - xs[0]) / 2, (ys[-1] - ys[0]) / 2)
        err = mea - nom
        res = err - b0 @ np.linalg.lstsq(b0, err, rcond=None)[0]
        return float(np.sqrt((res ** 2).sum(1).mean())), c
    best = None
    for name, h, v in candidates:
        rms, c = score(h, v)
        print(f"番号の付け方「{name}」: 横線 {len(h)} 本、縦線 {len(v)} 本、交点 {len(c)} 個"
              + (f"、当てはめの残り {rms:.2f} mm" if rms is not None else "(交点が少ない)"))
        if rms is not None and (best is None or rms < best[0] - 0.05 or
                                (abs(rms - best[0]) <= 0.05 and len(c) > len(best[3]))):
            best = (rms, h, v, c)
    if best is None:
        sys.exit("交点が少なすぎる。--debug で線の検出を確認する")
    _, h_lines, v_lines, cross = best
    print(f"交点: {len(cross)} / {len(xs) * len(ys)} 個を使う")

    keys = sorted(cross)
    nominal = np.array([(xs[j], ys[i]) for i, j in keys])
    measured = np.array([to_mm(*cross[k]) for k in keys])
    raw = measured - nominal
    print(f"ずれ: 平均 {np.hypot(*raw.T).mean():.2f} mm、最大 {np.hypot(*raw.T).max():.2f} mm")
    shape, angle, shift = remove_rigid(measured, nominal)
    shape_err = shape - nominal
    print(f"  うち全体の回転 {angle:+.2f} 度、平行移動 ({shift[0]:+.2f}, {shift[1]:+.2f}) mm")
    print(f"  うち形のゆがみ: 平均 {np.hypot(*shape_err.T).mean():.2f} mm、最大 {np.hypot(*shape_err.T).max():.2f} mm")
    print("描く向きで変わるずれ:")
    dir_xy, dir_yx = fit_direction(keys, nominal, shape_err, len(ys),
                                   ((xs[0] + xs[-1]) / 2, (ys[0] + ys[-1]) / 2),
                                   ((xs[-1] - xs[0]) / 2, (ys[-1] - ys[0]) / 2))
    if args.remove_rigid:
        print("  --remove-rigid: 回転と平行移動は補正しない")
        measured = shape
    elif args.update and args.rigid_gain != 1.0:
        print(f"  回転と平行移動は {args.rigid_gain:.0%} だけ補正する(--rigid-gain)")
        measured = shape + args.rigid_gain * (measured - shape)

    parity_i = np.array([1 if i % 2 else -1 for i, j in keys])
    parity_j = np.array([1 if j % 2 else -1 for i, j in keys])
    center = ((xs[0] + xs[-1]) / 2, (ys[0] + ys[-1]) / 2)
    span = ((xs[-1] - xs[0]) / 2, (ys[-1] - ys[0]) / 2)

    # 表は描ける範囲の端まで覆う(端が格子の間隔で割り切れなければ 1 つ足す)
    def cover(start, stop):
        values = grid_values(start, stop, TABLE_STEP_MM)
        if values[-1] < stop - 0.01:
            values.append(values[-1] + TABLE_STEP_MM)
        return values
    tx = cover(cfg["PAPER_X_MIN"], cfg["PAPER_X_MAX"])
    ty = cover(cfg["PAPER_Y_MIN"], cfg["PAPER_Y_MAX"])
    gx, gy = np.meshgrid(tx, ty, indexing="ij")
    nodes = np.c_[gx.ravel(), gy.ravel()]

    if args.update:
        # 表を入れて描いたので、指令したかった位置 = nominal。残りのずれを、描きたい位置ごとに足す
        ox, oy, old_x, old_y, old_xy, old_yx = read_table(args.out)
        dir_xy, dir_yx = old_xy + dir_xy, old_yx + dir_yx     # 表と同じく、残りのずれを足す
        old_dx = resample(ox, oy, old_x, tx, ty)
        old_dy = resample(ox, oy, old_y, tx, ty)
        print(f"今の表に残りのずれを足す: {args.out}")
        print("残りの補正量の当てはめ:")
        values = fit_local(nominal, nominal - measured, parity_i, parity_j, center, span, nodes)
        data_points = nominal
    else:
        # 表の値は「描きたい位置(= 実際に描かれた位置)」ごとの「指令に足す量」
        old_dx = np.zeros((len(tx), len(ty)))
        old_dy = np.zeros((len(tx), len(ty)))
        print("補正量の当てはめ:")
        values = fit_local(measured, nominal - measured, parity_i, parity_j, center, span, nodes)
        data_points = measured

    table_dx = old_dx + values[:, 0].reshape(len(tx), len(ty))
    table_dy = old_dy + values[:, 1].reshape(len(tx), len(ty))
    mode = "更新" if args.update else "新規"
    direction = ((center[0], span[0], center[1], span[1]), dir_xy, dir_yx)
    write_table(args.out, tx, ty, table_dx, table_dy, f"元の写真: {Path(args.photo).name}({mode})", direction)
    print(f"向きのずれの係数: DIR_XY = {np.round(dir_xy, 3)}、DIR_YX = {np.round(dir_yx, 3)}")
    print(f"表を書き出した: {args.out}({len(tx)} x {len(ty)})")
    print(f"  表の補正量の大きさ: 最大 {np.hypot(table_dx, table_dy).max():.2f} mm")
    outside = ((gx < data_points[:, 0].min() - 5) | (gx > data_points[:, 0].max() + 5) |
               (gy < data_points[:, 1].min() - 5) | (gy > data_points[:, 1].max() + 5))
    if outside.any():
        print(f"  注意: 表の {outside.sum()} 点は、測った交点の範囲から 5mm 以上外にある(外挿)。"
              "表を入れて描き直し、--update で測ると、その範囲も測れる")

    if not args.update:
        fit_mechanism(nominal, measured, (cfg["LINK_D"], cfg["LINK_L1"], cfg["LINK_L2"], cfg["LINK_E"]))

    if args.debug:
        out = Path(args.debug)
        out.mkdir(exist_ok=True)
        cv2.imwrite(str(out / "1_top.jpg"), top)
        cv2.imwrite(str(out / "2_ink.png"), mask)
        view = top.copy()
        for tr in h_tracks:                      # 線の候補(灰色)
            for t, c in tr[::4]:
                cv2.circle(view, (int(t), int(c)), 2, (150, 150, 150), -1)
        for tr in v_tracks:
            for t, c in tr[::4]:
                cv2.circle(view, (int(c), int(t)), 2, (150, 150, 150), -1)
        colors = [(0, 0, 255), (0, 160, 0)]
        for k, line in h_lines.items():          # 番号が付いた線(赤と緑を交互)
            for t, c in line[::4]:
                cv2.circle(view, (int(t), int(c)), 2, colors[k % 2], -1)
        for k, line in v_lines.items():
            for t, c in line[::4]:
                cv2.circle(view, (int(c), int(t)), 2, colors[k % 2], -1)
        for (i, j), q in cross.items():
            u, v = to_px(xs[j], ys[i])
            cv2.circle(view, (int(u), int(v)), 4, (255, 0, 0), -1)            # 指令した位置(青)
            cv2.circle(view, (int(q[0]), int(q[1])), 6, (0, 0, 255), 2)       # 描かれた位置(赤い丸)
            cv2.line(view, (int(u), int(v)), (int(q[0]), int(q[1])), (0, 0, 255), 1)
        cv2.imwrite(str(out / "3_points.jpg"), view)
        print(f"確認用の画像を保存した: {out}/")


if __name__ == "__main__":
    main()
