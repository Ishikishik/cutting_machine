# cutting_machine v2 部品ライブラリ

このプロジェクト専用の KiCad ライブラリ。
KiCad プロジェクトは `pcb/main/` と `pcb/censor/` にあり、それぞれの `sym-lib-table` と `fp-lib-table` から `${KIPRJMOD}/../lib/...`(相対パス)で参照している。

```
lib/
├── symbols/      回路図シンボル(1部品 = 1ファイル)
├── footprints/   フットプリント(<ライブラリ名>.pretty/)
└── 3dmodels/     3Dモデル(STEP)
```

| 部品 | 用途 | シンボル | フットプリント | 3D | 入手元・備考 |
|---|---|---|---|---|---|
| ESP32-S3-WROOM-1-N16R8 | メインマイコン | ✓ | ✓ | ✓ | Component Search Engine |
| SKRHAAE010 | ジョイスティック(4方向+押し込み) | ✓ | ✓ | ✓ | Component Search Engine。端子 A/B/C/D=4方向、CENTER_PUSH、COMMON。どれが上下左右かはデータシート要確認 |
| M154-240240-RGB | 1.54" ST7789 液晶(秋月 131019) | ✓(自作) | ✓(自作) | ✗ | 秋月データシートの外形図(PCBA 32.00×43.72)から作成。原点=1番ピン、1×8 2.54mm。ピン: 1 GND, 2 VCC, 3 SCL, 4 SDA, 5 RES, 6 DC, 7 CS, 8 BLK |
| TPS1117LV33S | 3.3V LDO(1A、ドロップアウト 250mV@500mA。LM1117GS-3.3 から変更、秋月 117229) | ✓(LM1117 のシンボルを流用) | 標準 `Package_TO_SOT_SMD:SOT-223-3_TabPin2` | 標準 | ピン配置は LM1117 と同じ: 1 GND, 2 OUT, 3 IN, タブ = OUT。入力 2.5〜5.5V。入出力に 6.8µF 以上のセラミックコンデンサが必要 |
| LS6J2M-T | タクトスイッチ(ボタン) | ✓ | ✓ | ✓ | Component Search Engine。端子: 1 COM_1, 2 COM_2, 3 NO_1, 4 NO_2(1-2、3-4 は内部で導通)。標準の `Switch:SW_Push`(1,2番)と組み合わせると COM 同士になって押しても切り替わらないので、このシンボルを使う |
| AE-MICRO-SD-DIP | microSD スロット(秋月 105488、組み立て済みモジュールをそのまま実装) | ✓(自作) | ✓(自作) | ✗ | 秋月の基板図(AE-MICRO-SD-DIP_plot.pdf)とピン配置から作成。基板 25.40×19.56、1×10 2.54mm、原点=1番ピン。上から見て右端が1番。カードはピンと反対側の辺から挿す(カードの出っ張りに注意)。ピン: 1 DAT2, 2 CD/DAT3, 3 CMD, 4 VDD, 5 CLK, 6 VSS, 7 DAT0, 8 DAT1, 9 カード検出B, 10 カード検出A |
| LXDC55FAAA-203 | 降圧 DC-DC コンバーターモジュール(Murata、1.5A、5×5.7mm) | ✓ | ✓ | ✓ | Component Search Engine。ピン: 1 EN, 2 NC, 3-5 VIN, 6・12-14 GND, 7-9 VOUT, 10 PG, 11 FB |
| DM3AT-SF-PEJM5 | microSD カードコネクタ(Hirose、プッシュ式。基板ではこれを使う) | ✓ | ✓ | ✓ | Component Search Engine。ピンは microSD の番号: 1 DAT2, 2 CD/DAT3(CS), 3 CMD(MOSI), 4 VDD, 5 CLK, 6 VSS, 7 DAT0(MISO), 8 DAT1、MP1〜MP6 は固定用・カード検出スイッチ |
| RT8250GSP | 降圧 DC-DC(5V 生成。回路は pcb/power_5v_RT8250.md) | ✓ | ✓ | ✓ | Component Search Engine。SOP-8 裏面パッド付き(9番 = GND)。裏面パッドには放熱用ビアを自分で追加する |
| B4PS-VH | 12V 入力コネクタ(JST VH 4P サイド型、3.96mm、スルーホール) | ✓ | ✓ | ✓ | Component Search Engine。電源ユニット VS50E の出力(VHR-4N)と同じハウジングで受ける。千石 秋葉原本店で購入(EEHD-6B5G) |
| TLP3553A | フォトリレー 30V 4A(ペン上下ソレノイド駆動、秋月 117254) | ✓(自作) | 標準 `Package_DIP:DIP-4_W7.62mm` | 標準 | Component Search Engine は 1 日のダウンロード上限に達したので、データシートの端子配置で自作。ピン: 1 アノード, 2 カソード, 3・4 ドレイン |
| SS14 | ショットキーバリアダイオード 40V 1A(ソレノイドの逆起電力吸収、秋月 113240) | 標準 `Device:D_Schottky` | 標準 `Diode_SMD:D_SMA` | 標準 | SMA(DO-214AC)は規格パッケージなので KiCad 標準ライブラリを使う。カソード側に帯 |
| SSSS213202 | スライドスイッチ(ALPS、表面実装、1 回路 2 接点、0.3A) | ✓ | ✓ | ✓ | Component Search Engine(ダウンロード済みライブラリから)。端子は 1〜6(どれが共通端子かはデータシートで確認)。定格 0.3A なので 12V の主電源スイッチには使えない |
| S2B-PH-SM4-TB | JST PH 2P 横向き表面実装(ペン用ソレノイド、秋月 112810) | ✓ | ✓ | ✓ | Component Search Engine。1・2 番 + 固定用 MP1・MP2(はんだ付けのみ) |
| 2213SM-xxG(Neltron) | 2.54mm 2 列 表面実装ピンヘッダー(秋月 106098 の 2×20 を切って使う) | 標準 `Connector_Generic:Conn_02xNN_Odd_Even` | ✓(自作 2×3・2×5) | ✗ | データシートの推奨パターン(パッド 1.00×2.30、列間 6.20)から作成。奇数番と偶数番が向かい合う並び。ライブラリ名 `Neltron_2213SM` |
| S3B-PH-SM4-TB | JST PH 3P 横向き表面実装(ホールセンサー用。秋月・千石になく、マルツで取り寄せ) | ✓ | ✓ | ✓ | Component Search Engine。1〜3 番 + 固定用パッド 4・5(はんだ付けのみ) |
| CDRH6D38NP-220NC | 22µH 1.3A パワーインダクタ(RT8250 の L1、千石 7AMA-LDE4) | ✓ | ✓ | ✗ | Component Search Engine(3D モデルなし) |
| LQH5BPB100MT0L | 10µH パワーインダクタ(RT8250 の L1、3.3V 化で CDRH6D38NP-220NC から変更。村田 LQH5BPB100MT0、秋月 115628。5×5×2mm、ΔL 2.0A / ΔT 1.6A、DCR 127.2mΩ) | ✓ | ✓ | ✓ | SnapMagic(旧 SnapEDA)。メーカー推奨ランド(1.85×4.1mm ×2、中心間 3.65mm)。フットプリント名は `IND_LQH5BPB100MT0L` |
| NJL7302L-F3 | 照度センサー(フォトトランジスタ、otter-device-link の受光用。ADC1 の GPIO3 で読む予定) | ✓ | ✓ | △ | kawaeyes のライブラリから流用(シンボル・FP: Component Search Engine / 3D: データシート外形から作った簡易モデル)。スルーホール 2 ピン 2.54mm。ピン: 1 C(コレクタ、角パッド), 2 E(エミッタ) |
| XC8114AA01PR-G | 理想ダイオード付きロードスイッチ 3A(Torex、秋月 131335)。3.3V の OR 用に 2 個(RT8250 側 / TPS1117 側、旧 D6・D5 の置き換え) | ✓(自作) | ✓(自作) | ✗ | Component Search Engine のダウンロードが 503 で止まっていたため、Torex の sot-89-5-pkg.pdf の参考パターン寸法から作成。ピン: 1 VSS, 2 EP(中央の大パッド、上下両側のリード。VSS につなぐ), 3 EN, 4 VIN, 5 VOUT。上段 5・2・4 / 下段 1・2・3、ピッチ 1.5mm。EN は開放だとスタンバイなので VIN へ。CSE が復旧したら正式データに差し替える |
| TCS40DPR | ホールセンサー(`pcb/censor/` のセンサー基板で使用) | ✓ | ✓ | ✓ | Component Search Engine。ピン: 1 VCC, 2 VOUT, 3 GND。フットプリント名は `2SC2712GRLF` |
| MTB7D0N06RJ3 | Nch MOSFET 60V 53A(CYStech、TO-252、6mΩ@VGS=10V / 9.5mΩ@4.5V、秋月 117191。秋月の表記は MTB7D0N6RJ3) | 標準 `Device:Q_NMOS_GDS` | 標準 `Package_TO_SOT_SMD:TO-252-2` | 標準 | Component Search Engine に登録なし。TO-252 は規格パッケージなので KiCad 標準ライブラリを使う。ピン: 1 G, 2 D(タブ), 3 S。VGS(th) 1〜2.5V |

## 部品を追加するとき

1. シンボルを `symbols/<部品名>.kicad_sym` に置く
2. フットプリントを `footprints/<部品名>.pretty/` に置く
3. 3Dモデルを `3dmodels/` に置き、フットプリントの model パスを
   `${KIPRJMOD}/../lib/3dmodels/<ファイル名>` にする
4. `pcb/main/sym-lib-table` と `pcb/main/fp-lib-table` に `${KIPRJMOD}/../lib/...` の形で追加する
