// ペンプロッターの設定をまとめたファイル
// ピン割り当て、リンクの長さ、可動領域、紙の位置、モーターの設定はここだけを変更する
// 座標の単位は mm。原点は左右のモーター軸の中点で、x は右、y は上(ik_report.pdf の図 1 と同じ)
#pragma once

#include <stdint.h>

// ---- GPIO ピン(ESP32-S3-WROOM-1-N16R8。詳細は pcb/README.md) ----
// LCD(ST7789 240x240)+ microSD : SPI2(FSPI)
#define PIN_SPI2_SCK   12
#define PIN_SPI2_MOSI  11
#define PIN_SPI2_MISO  13   // SD だけが使用
#define PIN_LCD_CS     10
#define PIN_LCD_DC      9
#define PIN_LCD_RST    14
#define PIN_LCD_BL     21
#define PIN_SD_CS      17

// L6470 x2 : SPI3
#define PIN_SPI3_SCK   39
#define PIN_SPI3_MOSI  40   // L6470 SDI
#define PIN_SPI3_MISO  41   // L6470 SDO
// モーターのコネクタが回路図の名前と左右逆につながっているので、
// 回路図の「Right_Moter」(CS IO38、STCK IO1 ※ジャンパ)が左腕、「Left_Moter」(CS IO42、STCK IO8)が右腕
#define PIN_L6470_CS_A 38   // A = 図の左腕
#define PIN_L6470_CS_B 42   // B = 図の右腕
#define PIN_STCK_A      1   // L6470 A のステップクロック(立ち上がりで 1 ステップ)。基板の IO18 経路が不通のため GPIO1 からジャンパ
#define PIN_STCK_B      8   // L6470 B のステップクロック

// 入力
#define PIN_JOY_UP      4
#define PIN_JOY_DOWN    5
#define PIN_JOY_LEFT    6
#define PIN_JOY_RIGHT   7
#define PIN_JOY_CENTER 15
#define PIN_BTN1       16
#define PIN_BTN2        0   // ブートボタンと兼用
// ホールセンサーも回路図の名前と左右逆につながっている(図の Right_Hole = IO48 が左腕)
#define PIN_HALL1      48   // 左腕(モーター A)のホールセンサー
#define PIN_HALL2      47   // 右腕(モーター B)のホールセンサー

// 出力
#define PIN_PEN         2   // ペン上下のソレノイドの MOSFET MTN2306AN3 のゲート(High = ソレノイド ON)

// ---- リンクの長さ [mm] ----
// ペン先は左側の第 2 リンクを P からさらに LINK_E だけ延ばした先にある
const float LINK_D  = 50.0f;   // モーター軸の間隔
const float LINK_L1 = 65.0f;   // 第 1 リンク(モーター側)の長さ
const float LINK_L2 = 85.0f;   // 第 2 リンク(ペン側)の長さ
const float LINK_E  = 36.0f;   // 左の第 2 リンクの延長量

// ---- 機構の干渉を避ける条件 [mm](ik_report.pdf の 4.4 節) ----
const float SAFE_JOINT_MARGIN = 1.0f;    // P と第 1 リンク先端の x 方向の余裕
const float SAFE_ELBOW_Y      = 20.0f;   // 第 1 関節が両方ともこれより低い姿勢は禁止
const float SAFE_CROSS_X      = 10.0f;   // 第 1 関節が反対側へこの量を越えて回り込む姿勢は禁止
const float SAFE_CROSS_Y      = 10.0f;   // 上の条件で見る、第 1 関節の下側の量

// ---- はがき(実物の紙)の位置 [mm] ----
// 機械に置いたはがきの辺の位置。補正シートの外形とマーカーの位置に使う(make_sheet.py が読む)
const float SHEET_X_MIN = -75.0f;
const float SHEET_X_MAX =  75.0f;
const float SHEET_Y_MIN =  60.0f;
const float SHEET_Y_MAX = 160.0f;

// ---- 紙の位置(描ける範囲) [mm] ----
// ペンが届き、描いてよい範囲。はがきの内側に置く
const float PAPER_X_MIN = -70.0f;
const float PAPER_X_MAX =  70.0f;
const float PAPER_Y_MIN =  75.0f;
const float PAPER_Y_MAX = 150.0f;

// ---- ペン先の可動領域 [mm] ----
// この範囲の中でも、紙の左下などの IK が解けない場所には行かない
const float MOVE_X_MIN = PAPER_X_MIN;
const float MOVE_X_MAX = PAPER_X_MAX;
const float MOVE_Y_MIN = PAPER_Y_MIN;
const float MOVE_Y_MAX = PAPER_Y_MAX;

// ---- ペン(ソレノイド) ----
// ON でペンが上がり、OFF で自重で下がる。上げるときはピーク&ホールドで駆動する
// 電源は 12V。PWM のデューティで「平均の電圧」を作る(デューティ = 電圧 ÷ PEN_SUPPLY_V)
// コイルは 5Ω(5V 定格、1A)。電流 ≒ 電圧 ÷ 5Ω
const uint32_t PEN_PWM_HZ    = 25000;      // PWM の周波数 [Hz](耳に聞こえないように 20kHz 以上)
const float    PEN_SUPPLY_V  = 12.0f;      // ソレノイドの電源電圧 [V]
const float    PEN_PULL_V    = 6.0f;       // 引き込むときの電圧 [V](定格 5V より少し高く。pp で試せる)
const uint32_t PEN_PULL_MS   = 40;         // 引き込む時間 [ms](30 で 10 回とも上がった。余裕を見て 40。set pull)
const float    PEN_HOLD_V    = 3.6f;      // 保持の電圧 [V](ph で試せる)。1.5V では速い移動の振動でペンが落ち、2.0V でも長い移動で落ちて線が出た
const float    PEN_COIL_OHM  = 5.0f;       // コイルの抵抗 [Ω](電流の表示に使う)
const float    PEN_MAX_V     = 7.5f;       // pp / ph で指定できる上限 [V](コイルを焼かないため)
const uint32_t PEN_UP_SETTLE_MS   = 30;     // ペンを上げたあと、動き終わるまで待つ時間 [ms](60 → 30 にしても、移動中にペンが落ちた線は出なかった。set penup)
const uint32_t PEN_DOWN_SETTLE_MS = 30;     // ペンを下ろしたあと、紙に着くまで待つ時間 [ms](60 → 30 にしても、描き始めのかすれは出なかった。set pendown)

// ---- 待機位置 [mm] ----
// キャリブレーションや格子テストが終わったら、ペンを上げたままここへ移動する
// 紙(可動領域)の外でもよいが、IK が解ける場所に置く
const float PARK_X = 78.0f;
const float PARK_Y = 95.0f;
// 待機位置へ直線で行けないときに経由する点
const float PARK_VIA_X = 0.0f;
const float PARK_VIA_Y = 100.0f;

// ---- ペン先をぬぐう(motion/PenWipe.h) ----
// 天板の右の 2 つのマーカー(x -81、y 90 と y 136)の間に貼った画用紙の中央。絵を描く前(キャリブレーションのあと)に、
// ここでペンを下ろして WIPE_LEN_MM を WIPE_STROKES 往復する(set wipe 0 で切る)。腕が届くことは設計の寸法の IK で確かめた
const bool  WIPE_BEFORE_PLOT = true;
const float WIPE_X = -82.0f;
const float WIPE_Y = 109.0f;
const float WIPE_LEN_MM = 10.0f;
const int   WIPE_STROKES = 5;
const float WIPE_SPEED_MM_S = 40.0f;
// ぬぐったあと、ペンを上げてから動き出すまで待つ時間 [ms]。普段のペン上げ(引き込み 40 + 待ち 30 ms)では
// 画用紙から上がりきらないうちに動き出し、画用紙から絵の描き始めまで線を引いてしまった
// ぬぐったあとは、普段(5 V、40 ms)より強く長く引き込む。待つだけでは上がらなかった(引き込む力が足りない)
const float    WIPE_PULL_V  = 7.5f;    // PEN_MAX_V まで
const uint32_t WIPE_PULL_MS = 200;
const uint32_t WIPE_LIFT_MS = 1000;   // 300 でも足りなかった。1 回だけの動作なので長めに待ち、待ったあともう一度引き込む
// 紙の右側(前から見て。機械の x が小さい側)ではペンが上がりにくい(右の 5 列ほどで、字の間もペンが下りたままだった。
// ぬぐう所も右の外で、同じく上がりにくかった)。ペンが x < STRONG_PULL_X にあるときは、強く長く引き込む
// (set strongx / strongv / strongms。strongx -999 で切る)
const float    STRONG_PULL_X  = -30.0f;   // [mm]
const float    STRONG_PULL_V  = 6.5f;     // [V] PEN_MAX_V まで(7.5 V・120 ms は強すぎたので少し戻した)
const uint32_t STRONG_PULL_MS = 80;       // [ms]

// ---- 格子のテスト ----
const float GRID_PITCH_MM = 10.0f;         // 線の間隔
// 描く速さ [mm/s]。モーターのむら(3.6 度周期)が腕を揺する周波数は速さに比例し、90〜150 mm/s で腕が共振して線の波が大きくなる。
// 40 mm/s(共振より遅い)か、200 mm/s 以上(共振より速い。波は 40 のときの半分以下)で描く。2026-11-17 の速さの実験
// SD の絵を描き始める前(一時停止からの再開も)に、毎回キャリブレーションをする(set autocal 0 で切れる)
// 描く前に位置のずれ(脱調など)をなくすため。位置が分からないとき(起動直後、励磁を切ったあと)も始められ、
// そのときはメニューの Calibrate と同じく、右の腕 B が真上を向いているとみなす(手で真上に向けてから再生を押す)
const bool AUTO_CALIBRATE_BEFORE_PLOT = true;

// 塗りつぶし(PlotSender から届く BEZ2 の塗り。jobs/Fill.h)の輪の間隔 [mm]。ペンの線の太さくらいにする(set fillpitch)
const float FILL_PITCH_MM = 0.25f;   // ft で比べて、0.25 mm が塗りに見える限度だった(0.30 mm 以上は筋が見える)
// 塗りつぶしの速さ。輪郭(いちばん外の輪)は丁寧に、内側は速く(よれてもよい。set filledge / set fillspeed)
const float FILL_EDGE_SPEED_MM_S = 30.0f;
const float FILL_SPEED_MM_S = 300.0f;

// 格子(補正データを作る写真)は、ふだん描く速さと同じ速さで描く(set gridspeed / set plotspeed で変えられる)
const float GRID_SPEED_MM_S = 40.0f;       // 格子を描く速さ
const float PLOT_SPEED_MM_S = 250.0f;      // SD の絵を描く速さ(直線や大きなカーブ。共振の帯より上)
// 共振する速さの帯。この帯の中で速さが山になる所(短い直線やカーブ)は、帯の下まで落として描く(MotionPlanner.h)
// 40 mm/s では静か、90〜150 mm/s で波打ちが最大、200 mm/s 以上では細かい波が弱まった(速さを変えた試し描き)
const float RESONANCE_BAND_LO_MM_S = 70.0f;   // ペン部の下にスポンジを付けて揺れを止めたあと、40 → 70 で絵 1 枚が 115 → 101 秒になり、wt bandlo 40 70 100 でも 70 以上の方がまっすぐだった
const float RESONANCE_BAND_HI_MM_S = 190.0f;
// SD の絵で、次の線の始まりがこの距離以内なら、ペンを上げずにつないで描く [mm](set joingap。0 で切る)
// ペンの線の太さくらいなら、つないだ跡はほとんど見えない
const float JOIN_GAP_MM = 0.3f;
// ペンを上げての移動のあと、描き始める前に待つ時間の上限 [ms](移動の最高速度に比例。set settle。0 で切る)
const uint32_t SETTLE_MS = 30;   // 100 → 30(えるの絵で移動 16.4 → 14.7 秒、線の頭は乱れなかった)
// 短い線(ペンを下ろしてから上げるまでの長さがこれ未満)は、加速しきれず共振の帯の中でぶれやすいので、
// 別に決めた遅い速さで丁寧に描く(set shortlen / set shortspeed。shortlen 0 で切る)
const float SHORT_STROKE_MM = 5.0f;
const float SHORT_STROKE_SPEED_MM_S = 60.0f;   // 20 → 60(神奈川沖浪裏で 20・40・60 を比べ、質はほとんど変わらず、描く時間は 295 → 222 秒)
// 描くとき、帯の上(RESONANCE_BAND_HI)まで加速しきれない区間(短い線、カーブ)も SHORT_STROKE_SPEED で描く(set slowhump。0 で切ると帯の下限で描く)
const bool SLOW_HUMP = true;
// 描くとき、曲がりのきつい所だけ遅くする: 曲率半径 R [mm] の所の速さを √(CURVE_ACCEL × R) までにする(set curveaccel。0 で切る)
// 長い線やゆるい曲線は速いまま(見せる速さ)、顔の細かい線や小さな曲線は丁寧に描く
// 1500 なら R 3 mm で 67 mm/s、R 10 mm で 122 mm/s、R 25 mm 以上で 190 mm/s(共振の帯の上)以上
const float CURVE_ACCEL_MM_S2 = 1500.0f;

// ---- モーター ----
// 1 フルステップの分割数(1, 2, 4, 8, 16, 32, 64, 128 のどれか)
// 速さはフルステップ/秒で書いてあるので、ここを変えるだけでよい(L6470 の STEP_SEL も自動で合わせる)
// 上限: パルスは 20,000 回/秒まで(Stepper2Axis の MIN_PERIOD_US)。MAX_FULL_STEP_RATE × MICROSTEPS が超えないこと
const uint32_t MICROSTEPS = 64;
static_assert(MICROSTEPS >= 1 && MICROSTEPS <= 128 && (MICROSTEPS & (MICROSTEPS - 1)) == 0,
              "MICROSTEPS は 1〜128 の 2 のべき乗");
const float STEPS_PER_DEGREE = 200.0f * MICROSTEPS / 360.0f;   // 1.8° モーターの直結(マイクロステップ/度)
// 図の角度が増える向きと L6470 の正転が逆なら true にする
const bool INVERT_A = false;
const bool INVERT_B = true;   // 実機確認済み: B の正転は角度が減る向き

// ---- モーターの角度のむら(線の細かい波)の補正 ----
// マイクロステップの角度は均等でなく、2 フルステップ(3.6 度)などの周期でずれる。これが線の波になる
// 実際の角度 = 指令した角度 + Σ (COS[k] cos + SIN[k] sin)(2π × WAVE_HARMONIC[k] × θ / 7.2 度) [度]
// θ はホーミング後の角度(w で表示される値)。グリッドの写真 3 枚(corr7、8b、9)から当てはめた値
const int   WAVE_TERMS = 2;
const float WAVE_HARMONIC[WAVE_TERMS] = {2.0f, 4.0f};          // 7.2 度(4 フルステップ)の何倍の周波数か
const float WAVE_A_COS[WAVE_TERMS] = {-0.0312f,  0.0007f};
const float WAVE_A_SIN[WAVE_TERMS] = { 0.0207f, -0.0066f};
const float WAVE_B_COS[WAVE_TERMS] = { 0.0858f, -0.0158f};
const float WAVE_B_SIN[WAVE_TERMS] = {-0.0228f, -0.0228f};

// ---- 移動の速さ ----
const float MOVE_SPEED_MM_S    = 60.0f;     // g コマンドの標準の速さ [mm/s]
constexpr float MAX_FULL_STEP_RATE = 300.0f;    // 軸の速さの上限 [フルステップ/秒](= 90 rpm。set rate)
const float MIN_FULL_STEP_RATE = 1.25f;     // 軸の速さの下限 [フルステップ/秒]
const float MAX_STEP_RATE      = MAX_FULL_STEP_RATE * MICROSTEPS;   // [マイクロステップ/秒]
const float MIN_STEP_RATE      = MIN_FULL_STEP_RATE * MICROSTEPS;   // [マイクロステップ/秒]
static_assert(MAX_FULL_STEP_RATE * MICROSTEPS <= 20000.0f, "パルスが 20,000 回/秒を超える");
const float SEGMENT_MM         = 0.5f;      // 直線を分割する長さ [mm]
// 折れ線(msg の文字など)の曲がり角で落とす速さを決める量 [mm](大きいほど角を速く回るが、角が丸まる)
const float JUNCTION_DEVIATION_MM = 0.4f;   // 曲がり角で速さを保つ量 [mm](set jd。0.2 → 0.4 にして、曲がり角は丸まりすぎなかった)
// 折れ線で、モーターの回転が逆になる場所の速さ [mm/s](直線の移動は REVERSE_SPEED_MM_S)
const float POLYLINE_REVERSE_SPEED_MM_S = 60.0f;   // 線の途中でモーターの回る向きが変わる所の速さ [mm/s](set prev。15 → 30 → 60。60 はえるの絵で 82.5 → 79.0 秒、線の乱れは出なかった)
const int   MAX_PATH_POINTS    = 1500;      // 1 回の移動で使う点の上限
const float MOVE_ACCEL_MM_S2   = 3000.0f;    // 描くときのペン先の加速度の上限 [mm/s^2](set accel)。wt accel 2000 3000 4000 で比べ、2000 は直線の加速中に波打ち(共振の帯に長くいる)、3000 が一番まっすぐだった
const float TRAVEL_SPEED_MM_S  = 400.0f;     // ペンを上げて移動する速さ [mm/s](set travel)。250 → 400 で、引きずり線や描き始めのかぎは増えなかった
const float TRAVEL_ACCEL_MM_S2 = 8000.0f;    // ペンを上げて移動するときの加速度 [mm/s^2](set taccel)。3000 → 5000 → 8000 と上げ、ペンは落ちなかった
// 速く回すとモーターの逆起電力で電流が減り、トルクが落ちる。STCK では L6470 が補わないので、
// 速さに応じて KVAL を上げる: KVAL = KVAL_BASE + KVAL_PER_FULL_STEP × 速さ [フルステップ/秒](KVAL_MAX まで)
const uint8_t KVAL_BASE        = 0x60;       // 止まっているとき(Motors.cpp の初期値と同じにする)
const float   KVAL_PER_FULL_STEP = 0.0f;     // 0 なら上げない(set kvslope で試せる)
const uint8_t KVAL_MAX         = 0xA0;       // 上限(発熱に注意。set kvmax)
const int   SMOOTH_RADIUS      = 2;         // 速度をならす範囲(前後の点の数)。大きいほど滑らかで遅い。4 → 2(えるの絵で 93.5 → 82.5 秒、線の質は変わらず)
const float MIN_SPEED_MM_S     = 5.0f;      // 動き始めと止まる直前の速さ [mm/s]
const float REVERSE_SPEED_MM_S = 5.0f;      // モーターの回転が逆になる場所の速さ [mm/s]
// 1 フルステップでペン先がこれ以上動く場所では、比例して速さを落とす(y が小さい場所)
const float SENSITIVE_MM_PER_FULL_STEP = 2.4f;
const float SENSITIVE_MM_PER_STEP = SENSITIVE_MM_PER_FULL_STEP / MICROSTEPS;   // 1 マイクロステップあたり

// ---- キャリブレーション ----
const float CAL_SEARCH_SPEED   = 50.0f * MICROSTEPS;    // 境目を探す速さ(50 フルステップ/秒 = 90 度/秒)
const float CAL_MOVE_SPEED     = 100.0f * MICROSTEPS;   // 初期位置へ移動する速さ(100 フルステップ/秒)
const float CAL_HOLD_DEGREES_A = 90.0f;     // B のキャリブレーション中に A を保持する角度
// A のキャリブレーション中に B を保持する角度(励磁したまま動かさない)
// 45 度だと A が下へ振れたときにリンクが伸び切って B が反対側へ倒れるので、真上(90 度)にする
// 位置が分からないとき(最初の 1 回、失敗のあと)は、c の前に右の腕を手で真上に向けておく
const float CAL_HOLD_DEGREES_B = 90.0f;
const float CAL_HOME_DEGREES   = 45.0f;     // 最後に両軸が止まる初期位置の角度
const float CAL_MAX_SEARCH_DEG = 120.0f;    // 最初の境目を探す最大の移動量
const float CAL_MAX_WINDOW_DEG = 60.0f;     // 上側の境目からこの量まで下へ探す
const float CAL_MARGIN_DEG     = 1.5f;      // 反応範囲を抜けてから余分に進む量
// 原点出しは 2 段階: 速く(CAL_SEARCH_SPEED)境目の当たりをつけてから、外へ CAL_BACKOFF_DEG 戻り、
// CAL_FINE_SPEED でゆっくり近づき直した位置を境目とする
const float CAL_FINE_SPEED     = 6.25f * MICROSTEPS;    // 近づき直す速さ(6.25 フルステップ/秒 = 11 度/秒。1ms で約 0.01 度)
const float CAL_BACKOFF_DEG    = 3.0f;      // 近づき直す前に境目から戻る量 [度]
const int   CAL_FINE_REPEAT    = 3;         // ゆっくり近づき直す回数(見つかった位置の中央値をとる。1〜9)
