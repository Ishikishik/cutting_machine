# 天板(下(黒))に ArUco マーカーの白い部分を埋め込むスクリプト
# 使い方: 天板のデザイン(下(黒))を開き、ユーティリティ → アドイン → スクリプトとアドイン で実行する
# - 天板の上面(Z = 3.5mm)から深さ DEPTH_MM の白いボディ「marker_白_ID」を作り、天板からその形をくり抜く
# - 黒いマスは天板の黒をそのまま使う。印刷では marker_白_* を白で出す
# - マーカーの位置は calibration/plate_markers.json(機械の座標)と対応している。動かすときは両方を作り直す
import adsk.core, adsk.fusion, traceback

DEPTH_MM = 0.6          # 埋め込む深さ(0.2mm 層で 3 層)
TOP_Z_MM = 3.5          # 天板の上面の高さ
PLATE_SIZE_MM = (120.0, 175.0)
MARKERS = [{"id": 10, "center": [110.0, 24.0], "cell": 2.0, "white": [[103.0, 17.0], [103.0, 19.0], [103.0, 21.0], [103.0, 23.0], [103.0, 25.0], [103.0, 27.0], [103.0, 29.0], [103.0, 31.0], [105.0, 17.0], [105.0, 31.0], [107.0, 17.0], [107.0, 21.0], [107.0, 23.0], [107.0, 25.0], [107.0, 27.0], [107.0, 31.0], [109.0, 17.0], [109.0, 21.0], [109.0, 27.0], [109.0, 31.0], [111.0, 17.0], [111.0, 21.0], [111.0, 27.0], [111.0, 31.0], [113.0, 17.0], [113.0, 27.0], [113.0, 31.0], [115.0, 17.0], [115.0, 31.0], [117.0, 17.0], [117.0, 19.0], [117.0, 21.0], [117.0, 23.0], [117.0, 25.0], [117.0, 27.0], [117.0, 29.0], [117.0, 31.0]], "xmin": 102.0, "xmax": 118.0, "ymin": 16.0, "ymax": 32.0}, {"id": 11, "center": [110.0, 151.0], "cell": 2.0, "white": [[103.0, 144.0], [103.0, 146.0], [103.0, 148.0], [103.0, 150.0], [103.0, 152.0], [103.0, 154.0], [103.0, 156.0], [103.0, 158.0], [105.0, 144.0], [105.0, 158.0], [107.0, 144.0], [107.0, 154.0], [107.0, 158.0], [109.0, 144.0], [109.0, 154.0], [109.0, 158.0], [111.0, 144.0], [111.0, 148.0], [111.0, 152.0], [111.0, 158.0], [113.0, 144.0], [113.0, 150.0], [113.0, 152.0], [113.0, 154.0], [113.0, 158.0], [115.0, 144.0], [115.0, 158.0], [117.0, 144.0], [117.0, 146.0], [117.0, 148.0], [117.0, 150.0], [117.0, 152.0], [117.0, 154.0], [117.0, 156.0], [117.0, 158.0]], "xmin": 102.0, "xmax": 118.0, "ymin": 143.0, "ymax": 159.0}, {"id": 12, "center": [24.0, 6.25], "cell": 1.4, "white": [[19.1, 1.35], [19.1, 2.75], [19.1, 4.15], [19.1, 5.55], [19.1, 6.95], [19.1, 8.35], [19.1, 9.75], [19.1, 11.15], [20.5, 1.35], [20.5, 11.15], [21.9, 1.35], [21.9, 11.15], [23.3, 1.35], [23.3, 4.15], [23.3, 5.55], [23.3, 6.95], [23.3, 11.15], [24.7, 1.35], [24.7, 4.15], [24.7, 6.95], [24.7, 8.35], [24.7, 11.15], [26.1, 1.35], [26.1, 5.55], [26.1, 6.95], [26.1, 8.35], [26.1, 11.15], [27.5, 1.35], [27.5, 11.15], [28.9, 1.35], [28.9, 2.75], [28.9, 4.15], [28.9, 5.55], [28.9, 6.95], [28.9, 8.35], [28.9, 9.75], [28.9, 11.15]], "xmin": 18.400000000000006, "xmax": 29.599999999999994, "ymin": 0.6500000000000057, "ymax": 11.849999999999994}, {"id": 13, "center": [24.0, 168.75], "cell": 1.4, "white": [[19.1, 163.85], [19.1, 165.25], [19.1, 166.65], [19.1, 168.05], [19.1, 169.45], [19.1, 170.85], [19.1, 172.25], [19.1, 173.65], [20.5, 163.85], [20.5, 173.65], [21.9, 163.85], [21.9, 169.45], [21.9, 173.65], [23.3, 163.85], [23.3, 166.65], [23.3, 169.45], [23.3, 173.65], [24.7, 163.85], [24.7, 173.65], [26.1, 163.85], [26.1, 166.65], [26.1, 168.05], [26.1, 169.45], [26.1, 170.85], [26.1, 173.65], [27.5, 163.85], [27.5, 173.65], [28.9, 163.85], [28.9, 165.25], [28.9, 166.65], [28.9, 168.05], [28.9, 169.45], [28.9, 170.85], [28.9, 172.25], [28.9, 173.65]], "xmin": 18.400000000000006, "xmax": 29.599999999999994, "ymin": 163.15, "ymax": 174.35}, {"id": 14, "center": [70.0, 6.25], "cell": 1.4, "white": [[65.1, 1.35], [65.1, 2.75], [65.1, 4.15], [65.1, 5.55], [65.1, 6.95], [65.1, 8.35], [65.1, 9.75], [65.1, 11.15], [66.5, 1.35], [66.5, 11.15], [67.9, 1.35], [67.9, 6.95], [67.9, 11.15], [69.3, 1.35], [69.3, 5.55], [69.3, 11.15], [70.7, 1.35], [70.7, 4.15], [70.7, 6.95], [70.7, 8.35], [70.7, 11.15], [72.1, 1.35], [72.1, 8.35], [72.1, 11.15], [73.5, 1.35], [73.5, 11.15], [74.9, 1.35], [74.9, 2.75], [74.9, 4.15], [74.9, 5.55], [74.9, 6.95], [74.9, 8.35], [74.9, 9.75], [74.9, 11.15]], "xmin": 64.4, "xmax": 75.6, "ymin": 0.6500000000000057, "ymax": 11.849999999999994}]


def find_plate(root):
    """大きさが 120 x 175 mm の板のボディを探す。"""
    for body in root.bRepBodies:
        box = body.boundingBox
        sx = (box.maxPoint.x - box.minPoint.x) * 10
        sy = (box.maxPoint.y - box.minPoint.y) * 10
        if abs(sx - PLATE_SIZE_MM[0]) < 0.5 and abs(sy - PLATE_SIZE_MM[1]) < 0.5 and \
                abs(box.maxPoint.z * 10 - TOP_Z_MM) < 0.05 and abs(box.minPoint.x) < 0.005 and abs(box.minPoint.y) < 0.005:
            return body
    return None


def run(context):
    ui = None
    try:
        app = adsk.core.Application.get()
        ui = app.userInterface
        design = adsk.fusion.Design.cast(app.activeProduct)
        if not design:
            ui.messageBox('デザインを開いてから実行してください')
            return
        root = design.rootComponent
        plate = find_plate(root)
        if not plate:
            ui.messageBox('天板のボディが見つかりません。\n'
                          '原点が角にあり、大きさ 120 x 175 mm、上面が Z = 3.5 mm の天板(下(黒))の\n'
                          'デザインを開いて実行してください(アセンブリの中のコンポーネントでは動きません)。')
            return
        for body in root.bRepBodies:
            if body.name.startswith('marker_白'):
                ui.messageBox('marker_白 のボディがすでにあります。やり直すときは、タイムラインで戻してから実行してください。')
                return

        # 上面の高さに作業平面を作り、その上にスケッチする(スケッチの座標 = モデルの X, Y)
        planes = root.constructionPlanes
        plane_input = planes.createInput()
        plane_input.setByOffset(root.xYConstructionPlane, adsk.core.ValueInput.createByReal(TOP_Z_MM / 10))
        plane = planes.add(plane_input)
        plane.name = 'マーカーの面'

        extrudes = root.features.extrudeFeatures
        tools = adsk.core.ObjectCollection.create()
        made = []
        for m in MARKERS:
            sketch = root.sketches.add(plane)
            sketch.name = 'marker_%d' % m['id']
            lines = sketch.sketchCurves.sketchLines
            s = m['cell']
            x0, y0 = m['xmin'], m['ymin']
            # 8 x 8 マスの格子の線を引く(マスごとの領域ができる)
            for k in range(9):
                x = x0 + k * s
                y = y0 + k * s
                lines.addByTwoPoints(adsk.core.Point3D.create(x / 10, y0 / 10, 0),
                                     adsk.core.Point3D.create(x / 10, (y0 + 8 * s) / 10, 0))
                lines.addByTwoPoints(adsk.core.Point3D.create(x0 / 10, y / 10, 0),
                                     adsk.core.Point3D.create((x0 + 8 * s) / 10, y / 10, 0))
            # 白いマスの領域だけを選ぶ(領域の重心がどの白いマスの中心に近いかで判断)
            profiles = adsk.core.ObjectCollection.create()
            for profile in sketch.profiles:
                c = profile.areaProperties().centroid
                cx, cy = c.x * 10, c.y * 10
                if any(abs(cx - w[0]) < s * 0.3 and abs(cy - w[1]) < s * 0.3 for w in m['white']):
                    profiles.add(profile)
            if profiles.count != len(m['white']):
                ui.messageBox('マーカー %d: 白いマスの数が合いません(%d / %d)。中止します。'
                              % (m['id'], profiles.count, len(m['white'])))
                return
            ext_input = extrudes.createInput(profiles, adsk.fusion.FeatureOperations.NewBodyFeatureOperation)
            ext_input.setDistanceExtent(False, adsk.core.ValueInput.createByString('-%g mm' % DEPTH_MM))
            ext = extrudes.add(ext_input)
            for i in range(ext.bodies.count):
                body = ext.bodies.item(i)
                body.name = 'marker_白_%d' % m['id'] + ('' if ext.bodies.count == 1 else '_%d' % i)
                tools.add(body)
                made.append(body.name)

        # 天板から白いボディの形をくり抜く(白いボディは残す)
        combines = root.features.combineFeatures
        combine_input = combines.createInput(plate, tools)
        combine_input.operation = adsk.fusion.FeatureOperations.CutFeatureOperation
        combine_input.isKeepToolBodies = True
        combines.add(combine_input)

        ui.messageBox('マーカーを %d 個埋め込みました。\n白で印刷するボディ: %s'
                      % (len(MARKERS), ', '.join(made)))
    except:
        if ui:
            ui.messageBox('失敗しました:\n{}'.format(traceback.format_exc()))
