# cutting_machine v2 基板

部品リストは [list.txt](list.txt)、ピン定義のコードは [test/display_button_test/pins.h](test/display_button_test/pins.h) を参照。

## 使用部品

| 部品 | 型番 | 接続 |
|---|---|---|
| メインボード | ESP32-S3-WROOM-1-N16R8 | — |
| モタドラ ×2 | L6470 キット(ストロベリー・リナックス #12023) | SPI3 |
| ディスプレイ | M154-240240-RGB(ST7789、240×240) | SPI2 |
| microSD | DM3AT-SF-PEJM5(基板に直接実装。ブレッドボードでは同じスロットの AE-MICRO-SD-DIP) | SPI2(LCDと共用) |
| ジョイスティック | SKRHAAE010(4方向+押し込み) | GPIO |
| ボタン ×2 | — | GPIO |
| ペン上下 | フォトリレー TLP3553A | GPIO |
| フォトトランジスタ | NJL7302L-F3 | ADC1 |
| ホールセンサー ×2 | TCS40DPR | GPIO |

## ピン割り当て

### LCD + microSD(SPI2 / FSPI、IOMUX ピン)

| 信号 | GPIO | 備考 |
|---|---|---|
| SCK | 12 | |
| MOSI | 11 | |
| MISO | 13 | SDだけが使用 |
| LCD CS | 10 | |
| LCD DC | 9 | |
| LCD RST | 14 | |
| LCD BL | 21 | PWMで明るさ調整 |
| SD CS | 17 | カード検出ピンは使わない(差しっぱなし) |

### L6470 ×2(SPI3)

キット(ストロベリー・リナックス L6470 キット R2)の 10 ピンコネクタ CN1 でつなぐ。

| CN1 | キットの信号 | つなぐ先(A / B) | 備考 |
|---|---|---|---|
| 1 | ~BUSY / SYNC | なし | キット上で 10kΩ プルアップ済み。使わない |
| 2 | ~FLAG | なし | キット上で 10kΩ プルアップ済み。状態は SPI の GetStatus で読む |
| 3 | SDO | GPIO41(MISO)/ 同じ | A・B 共通 |
| 4 | EXT(ロジック電源) | 3.3V | ジャンパは「3.3V 動作」に設定 |
| 5 | SCK | GPIO39 / 同じ | A・B 共通 |
| 6 | SDI | GPIO40(MOSI)/ 同じ | A・B 共通 |
| 7 | ~CS | **GPIO42 / GPIO38** | A・B 別々 |
| 8 | GND | GND | |
| 9 | STCK | **GPIO8 / GPIO1** | ステップクロック。立ち上がり 1 回で 1(マイクロ)ステップ。B は基板の GPIO18 の経路で信号を確認できなかったので、GPIO1(モジュール 39 番パッド)からジャンパ線でつないでいる |
| 10 | ~STBY / RESET | なし | キット上で 10kΩ プルアップ済み。リセットは SPI の ResetDevice で行う |

### 入力

| 部品 | GPIO | 備考 |
|---|---|---|
| ジョイスティック 上 | 4 | 内部プルアップ、押すとLow |
| ジョイスティック 下 | 5 | 同上 |
| ジョイスティック 左 | 6 | 同上 |
| ジョイスティック 右 | 7 | 同上 |
| ジョイスティック 押し込み | 15 | 同上 |
| ボタン1 | 16 | 同上 |
| ボタン2 | 0 | ブートボタンと兼用。押しながら起動で書き込みモード |
| フォトトランジスタ | 未定 | 基板の IO1 には未接続。GPIO1 は STCK B が使っている |
| ホールセンサー1 | 47 | 磁石が近づくとLow |
| ホールセンサー2 | 48 | 磁石が近づくとLow |

### 出力

| 部品 | GPIO | 備考 |
|---|---|---|
| ペン上下(フォトリレー) | 2 | GPIO → 150Ω → LED → GND。回路は [solenoid_driver.md](solenoid_driver.md) |

### 使わないピン

| GPIO | 理由 |
|---|---|
| 19, 20 | USB D−/D+(書き込み・デバッグ) |
| 43, 44 | UART0(デバッグ) |
| 3, 45, 46 | ストラッピングピン |
| 35, 36, 37 | N16R8 の OPI PSRAM が使用 |
| — | 空きなし(下の「ピンが足りなくなったら」を参照) |

## 12V 電源入力

電源ユニット TDK-Lambda VS50E-12 の出力コネクタ CN51(JST VH 4P、1・2 = −、3・4 = +、1 ピンあたり 5A まで)と同じ並びで、基板側も JST VH 4P で受ける。ケーブルは両端 VHR-4N + SVH-21T-P1.1 で 1 番どうし・2 番どうし…とまっすぐつなぐ。

| 基板側コネクタ | B4PS-VH(LF)(SN)(JST VH 4P サイド型、スルーホール。千石 秋葉原本店 EEHD-6B5G、10 個単位) |
|---|---|
| 1、2 番 | GND |
| 3、4 番 | +12V |

- 12V 3A 以下なので、+ と − をそれぞれ 2 本ずつ使えば 1 ピンあたり 1.5A 程度で余裕がある。
- 表面実装のサイド型 VH は秋月・千石では見つからなかった(JST の VH シリーズ自体、基板用ポストはスルーホール品が中心)ので、スルーホールにした。

## 回路メモ

- **L6470**: キットのロジック電源ジャンパは「3.3V 動作」(外部から 3.3V を供給)。3.3V 未満では動かない。モータ電源は 8〜45V で、キットの緑の端子台から入れる(ロジックとモータの GND はキット内でつながっている)。設定や向きの指定は SPI(モード3、最大5MHz、8 ビットごとに ~CS を上げ下げ)、動かすのは STCK で行う。
- **L6470 の同期(2軸を同時に動かす)**:
  - **ステップクロックモード**: SPI で `StepClock` コマンド(向き付き)を送ると、STCK ピンの立ち上がりごとに 1 ステップ(STEP_SEL で設定したマイクロステップ)進む。ESP32 が 2 本の STCK にパルスを出すので、2 軸の位置・速度を ESP32 側で完全にそろえられる(直線・曲線の補間ができる)。旧 v1 の STEP/DIR 制御と同じ考え方で、向きだけ SPI で切り替える。パルスは RMT や MCPWM、タイマー割り込みで出す。
  - **SPI コマンドのずれ**: L6470 はコマンドを ~CS を上げた瞬間に実行するので、A・B に順番に送ると数十µs ずれる。ステップクロックモードなら動き出しは STCK で決まるので問題にならない。SPI だけで同時に動かしたい場合は、キットのマニュアルにあるデイジーチェーン(A の SDO → B の SDI、~CS を共通)にすると、最後に ~CS を上げた瞬間に 2 台同時に動き出す(この場合 CS が 1 本で済み、GPIO38 が空く)。
  - **クロック源**: L6470 は内蔵発振器(16MHz)で動くので、2 台でわずかに周波数がずれる。キットの CN1 には OSCIN / OSCOUT が出ていない(回路図上も未接続)ので、共通クロックにするには IC のピン(7 番 OSCIN、8 番 OSCOUT)に直接配線が必要。ステップクロックモードでは移動量・速度は STCK で決まり、内蔵発振器のずれは PWM 周期にしか影響しないので、配線しなくてよい。
  - **SW 入力**: キットには L6470 の SW ピン(原点スイッチ入力、100Ω + 0.01µF の RC 付き)用の 2 ピン端子がある。ホールセンサーをここにつなぐと、L6470 の GoUntil / ReleaseSW コマンドで原点復帰をハードウェアで行える(ステップクロックモードで ESP32 が原点を探すなら不要)。
- **ジョイスティック・ボタン**: 共通端子を GND へ。チャタリングが気になる場合は各ピンに 0.1µF。
- **EN**: 10kΩ プルアップ + 1µF、リセットスイッチを付ける。
- **フォトトランジスタ**: コレクタ → 3.3V、エミッタ → 抵抗(47k〜100kΩ)→ GND。エミッタ電圧を GPIO1 で読む。
- **フォトリレー(TLP3553A)**: 出力は 最大 4A・24V。ソレノイドには逆起電力用のダイオードを並列に付ける。詳細は [solenoid_driver.md](solenoid_driver.md)。
- **ホールセンサー(2個)**: それぞれ VDD 3.3V、近くに 0.1µF。出力形式(プッシュプル/オープンドレイン)はデータシートで確認する。
- **ピンが足りなくなったら**: 使えるGPIOはすべて割り当て済み。LCD RST をプルアップ固定してソフトウェアリセットにすれば GPIO14 が空く。L6470 の FLAG を GPIO で割り込みとして受けたい場合も、この GPIO14 を使う(2 台の ~FLAG はオープンドレインなので 1 本にまとめてよい)。

## テスト

`test/` に動作確認用のスケッチがある。書き込みは arduino-cli を使う(Notion「ESP32-S3-wroomn1」メモと同じ方法)。

### 初回だけ

```bash
arduino-cli core update-index --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli core install esp32:esp32 --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli lib install LovyanGFX
```

### ボード設定

USB(GPIO19/20)の内蔵 USB-Serial/JTAG 経由で書き込む。FQBN は各スケッチの `sketch.yaml` に書いてある。

| 項目 | 値 | 意味 |
|---|---|---|
| ボード | ESP32S3 Dev Module | `esp32:esp32:esp32s3` |
| USBMode | hwcdc | Hardware CDC and JTAG |
| CDCOnBoot | cdc | USB CDC On Boot 有効 |
| UploadMode | default | UART0 / Hardware CDC |
| FlashSize | 16M | N16R8 の 16MB Flash |
| PSRAM | opi | 8MB OPI PSRAM |

### 書き込み

スケッチフォルダ内で実行する。`sketch.yaml` があるので `--fqbn` は省略できる。

```bash
cd pcb/test/display_button_test
arduino-cli board list                                   # ポート名を確認
arduino-cli compile --upload -p /dev/cu.usbmodem101 .
arduino-cli monitor -p /dev/cu.usbmodem101 -c baudrate=115200
```

`--fqbn` を明示する場合:

```bash
arduino-cli compile --upload \
  -p /dev/cu.usbmodem101 \
  --fqbn "esp32:esp32:esp32s3:USBMode=hwcdc,CDCOnBoot=cdc,UploadMode=default,FlashSize=16M,PSRAM=opi" \
  .
```

シリアル出力は `HWCDCSerial` を使う。

### GPIO0(BTN2)の注意

- GPIO0 は BTN2 と兼用。押したまま電源を入れると書き込みモードになる。
- 書き込みは成功するのに起動しない・シリアルが出ないときは、GPIO0 が Low になっていないか確認して電源を入れ直す。
- 普段はネイティブUSBで書き込めるので BOOT スイッチは不要。書き込めなくなったときは BTN2 を押しながら電源を入れる(救済用)。

| スケッチ | 内容 |
|---|---|
| display_button_test | LCDの色テスト、ジョイスティックとボタン2つの表示、BTN1でバックライト切り替え、BTN1+BTN2で色テストやり直し |
| sd_test | microSD の認識・ファイル一覧・書き込み/読み出しの一致確認・1MB の速度測定。結果はシリアルと LCD に表示、BTN1 で再テスト |
| hall_test | ホールセンサー2個(GPIO47、48)の検出表示・回数・間隔・回転数。BTN1 でカウントリセット、BTN2 で SD に /hall_log.csv(時刻ms,センサー番号,状態)を記録 |
| solenoid_test | ペン上下ソレノイド(GPIO2)の ON/OFF。押し込み=押している間 ON、BTN1=切り替え、BTN2=自動くり返し(上下で周期、左右で ON 時間)。連続 ON 10 秒で自動 OFF。シリアルから 1/0/a でも操作可 |
| motor_test | L6470 ×2 の SPI 通信確認(CONFIG=0x2E88)、ジョイスティックでジョグ(上下=A、左右=B)、BTN1 で STCK 同期テスト(四角形→対角線を描いて原点に戻り、ABS_POS で確認)、BTN2 で励磁 OFF |

### microSD の配線(基板: DM3AT-SF-PEJM5)

ピン番号は microSD カードの端子番号と同じ。

| ピン | 信号 | つなぐ先 |
|---|---|---|
| 1 | DAT2 | 10kΩ で 3.3V にプルアップ |
| 2 | CD/DAT3 | GPIO17(CS)。10kΩ で 3.3V にプルアップ |
| 3 | CMD | GPIO11(MOSI、LCD の SDA と共通) |
| 4 | VDD | 3.3V。すぐ近くに 0.1µF と 10µF |
| 5 | CLK | GPIO12(SCK、LCD の SCL と共通) |
| 6 | VSS | GND |
| 7 | DAT0 | GPIO13(MISO)。10kΩ で 3.3V にプルアップ |
| 8 | DAT1 | 10kΩ で 3.3V にプルアップ |
| MP1〜MP6 | 固定用の端子・カード検出スイッチ | すべてはんだ付けする。カード検出は使わない(どれが検出スイッチかはデータシートで確認) |

### microSD の配線(AE-MICRO-SD-DIP)

SPI モードで使う。

| SD キットの端子 | SPI での意味 | つなぐ先 |
|---|---|---|
| CD/DAT3 | CS | GPIO17 |
| CMD | MOSI(DI) | GPIO11(LCD の SDA と共通) |
| CLK | SCK | GPIO12(LCD の SCL と共通) |
| DAT0 | MISO(DO) | GPIO13 |
| VDD | 電源 | 3.3V |
| VSS | GND | GND |
| DAT1、DAT2 | 使わない | 10kΩ で 3.3V にプルアップ |
| CD(カード検出) | 使わない | 未接続 |

DAT0(MISO)と CD/DAT3(CS)も 10kΩ で 3.3V にプルアップしておくと安定する。
