"""SD に入れる描画データ(.bez、仮の形式)を作る

使い方:
    python3 make_bez.py            # plots/ にサンプルを 3 つ作る。SD カードの /plots にコピーする

形式(リトルエンディアン、firm/src/jobs/SdPlot.h と同じ):
    "BEZ1"、線の数 uint16、予約 uint16(0)
    線ごとに: 区間の数 uint16、始点 int16 x, y、区間ごとに int16 x 6(制御点1、制御点2、終点)
    座標の単位は 0.01 mm。機械の座標(x は右、y は上)。紙は x -70〜70、y 75〜150
"""
import math
import os
import struct

UNIT_MM = 0.01


def write_bez(path, strokes):
    """strokes: [(始点 (x, y), [(制御点1, 制御点2, 終点), ...]), ...]。座標は mm"""
    def q(v):
        n = round(v / UNIT_MM)
        if not -32768 <= n <= 32767:
            raise ValueError(f"座標が範囲外: {v} mm")
        return n

    with open(path, "wb") as f:
        f.write(b"BEZ1" + struct.pack("<HH", len(strokes), 0))
        for start, segs in strokes:
            f.write(struct.pack("<Hhh", len(segs), q(start[0]), q(start[1])))
            for c1, c2, end in segs:
                f.write(struct.pack("<6h", *(q(v) for v in (*c1, *c2, *end))))


def line(p0, p1):
    """直線を 1 区間のベジェにする"""
    a = (p0[0] + (p1[0] - p0[0]) / 3, p0[1] + (p1[1] - p0[1]) / 3)
    b = (p0[0] + (p1[0] - p0[0]) * 2 / 3, p0[1] + (p1[1] - p0[1]) * 2 / 3)
    return (a, b, p1)


def polyline(points, closed=False):
    pts = points + [points[0]] if closed else points
    return (pts[0], [line(pts[i], pts[i + 1]) for i in range(len(pts) - 1)])


def circle(cx, cy, r):
    """円を 4 区間のベジェで近似する"""
    k = 0.5523 * r
    p = [(cx + r, cy), (cx, cy + r), (cx - r, cy), (cx, cy - r)]
    t = [(0, 1), (-1, 0), (0, -1), (1, 0)]   # 各点の接線の向き
    segs = []
    for i in range(4):
        a, b = p[i], p[(i + 1) % 4]
        ta, tb = t[i], t[(i + 1) % 4]
        segs.append(((a[0] + ta[0] * k, a[1] + ta[1] * k), (b[0] - tb[0] * k, b[1] - tb[1] * k), b))
    return (p[0], segs)


if __name__ == "__main__":
    os.makedirs("plots", exist_ok=True)
    write_bez("plots/circle.bez", [circle(0, 112, 30)])
    write_bez("plots/square.bez", [polyline([(-30, 85), (30, 85), (30, 140), (-30, 140)], closed=True)])
    star = [(math.cos(math.radians(90 + 144 * i)) * 30, 112 + math.sin(math.radians(90 + 144 * i)) * 30) for i in range(5)]
    write_bez("plots/demo.bez", [polyline(star, closed=True), circle(0, 112, 34), circle(-50, 90, 8), circle(50, 90, 8)])
    # 速さの比較用: 半径 2〜32mm の円(曲線では減速するので、どの大きさの円で線の波が出るかを見る)と、細かいジグザグ
    rings = [circle(-50, 135, 2), circle(-40, 135, 4), circle(-22, 130, 8), circle(15, 120, 16), circle(-40, 100, 20)]
    zigzag = polyline([(10 + 2 * i, 85 + (3 if i % 2 else 0)) for i in range(26)])
    write_bez("plots/speed.bez", rings + [zigzag])
    print("plots/ に circle.bez, square.bez, demo.bez, speed.bez を作った")
