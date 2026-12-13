# <img src="docs/images/icon.png" width="48" align="absmiddle" alt=""> super-imposer

[日本語](README.md) | [English](README.en.md)

[![super-imposer (Windows)](https://github.com/renatus-novus-x/super-imposer/actions/workflows/build-windows.yml/badge.svg?branch=main)](https://github.com/renatus-novus-x/super-imposer/actions/workflows/build-windows.yml) [![super-imposer (macOS)](https://github.com/renatus-novus-x/super-imposer/actions/workflows/build-macos.yml/badge.svg?branch=main)](https://github.com/renatus-novus-x/super-imposer/actions/workflows/build-macos.yml) [![super-imposer (Linux)](https://github.com/renatus-novus-x/super-imposer/actions/workflows/build-linux.yml/badge.svg?branch=main)](https://github.com/renatus-novus-x/super-imposer/actions/workflows/build-linux.yml)

![super-imposer](docs/images/teaser.png)

2つのウィンドウを1つに重ねる：エミュレータのウィンドウともう1つのアプリのウィンドウを取り込み、それぞれ描画部分だけを切り取り、キー色の透明化で合成します。X68000 のスーパーインポーズ表示をソフトウェアで再現する試みです。

Windows、macOS、Linux（X11）の3プラットフォームに対応し、それぞれ実機で動作確認済みです。引数なしで起動すると、窓の一覧とライブプレビューから前景／背景の2つの窓を選べる設定 GUI が開きます。背景に使える地球デモ窓 demo_earth も同梱しています。[Releases](https://github.com/renatus-novus-x/super-imposer/releases) から各プラットフォーム向けの zip を入手できます（macOS 向けは arm64 と x86_64 の両方で動く universal binary です）。

## 概要

実機の X68000 では、スーパーインポーズは専用カラーディスプレイテレビの機能でした。テレビやビデオの入力映像にコンピュータ画面を重ねて表示するもので、コンピュータ画面の背景色を黒にしておくと、その背景部分に入力映像が映ります（X68000 XVI 取扱説明書「テレビコントロール、スーパーインポーズ」）。現代のエミュレータに相当する機能は十分ではなく、OBS のような汎用ツールでもウィンドウ合成はできますが、このような用途には機能が過剰です。

super-imposer は、エミュレータに一切手を入れず、この体験をソフトウェアで再現します。

1. エミュレータのウィンドウの**描画部分だけ**を取り込む（前景）。
2. もう1つのアプリのウィンドウの**描画部分だけ**を取り込む（背景）。
3. 2つの画面を合成し、2つの表示モードのどちらかで表示する：前景の描画部分にぴったり重なる**貼り付きオーバーレイ**（本命。管理すべき窓が増えない）、または**独立出力ウィンドウ**。

```
[ エミュレータの窓 ] --取り込み+切り取り--+
                                            +--> [ 前景に貼り付くオーバーレイ ]
[ もう1つの窓     ] --取り込み+切り取り--+    または [ 独立出力ウィンドウ ]
```

設定画面では、選択中の2つの窓のライブプレビューを見ながら選べます。切り取り範囲は黄色の破線枠で示し、プレビュー上をドラッグして指定できます（ダブルクリックで全体に戻ります）。YouTube などの動画サイトの窓を選ぶと、動画部分だけを自動で切り取るよう試みます。前景の抜き色で透明になる部分を市松模様で示す表示は、詳細設定のチェックボックスで有効化できます（既定はオフ）。

## デモ

XEiJ 上のゲーム画面（前景）を、地球を描くデモ窓 demo_earth（背景）の上に重ねた合成例です。前景の黒がキー色で透明になります。demo_earth は 4:3 の窓です。背景の明るさは super-imposer 側の設定 GUI（詳細設定「背景の明るさ」）または `--bg-brightness 0.0`〜`1.0` で調整できます。背景に YouTube などの動画窓を置いて、昔のようにテレビを見ながら Human68k で作業する、といった使い方でも、背景を暗くして前景を見やすくできます。

![合成結果](docs/images/demo-composite.gif)

| 前景 | 背景 |
|---|---|
| ![前景](docs/images/demo-source-a.gif) | ![背景](docs/images/demo-source-b.gif) |

デモ映像のゲーム画面は『グラディウス』（コナミ）のものです。権利は権利者に帰属します。スーパーインポーズの実演として引用しています。

## 想定する使い方

- 前景：XEiJ、WebX68k、XM6 TypeG などの X68000 エミュレータ。どんな窓でもソースにできるため、openMSX などの MSX エミュレータでも使えます。
- 背景：動画プレイヤー、カメラのプレビュー、ブラウザ、別のエミュレータなど、任意のアプリのウィンドウ。
- 典型的な構成：外部映像を全面に表示し、エミュレータの画面をキー色だけ透明にして上に重ねる、実機のスーパーインポーズと同じ重ね方です。

## チュートリアル

スクリーンショット付きの手順は [docs/tutorial.md](docs/tutorial.md) を参照してください。前景に XEiJ、背景に同梱の demo_earth を使って、窓の選択から合成開始までを説明しています。

同じ手順を収録した字幕付き動画（約68秒）です。Human68k の起動画面から合成開始までを等倍速で見られます。

https://github.com/user-attachments/assets/876de267-0ff9-4c9f-953d-ff6f54d3eb13

## ビルドと実行

### Windows

Visual Studio 2022 用のソリューションが `win/` にあります。GLFW の公式バイナリパッケージ（glfw-3.3.10.bin.WIN64）を `win/` の中に展開してから：

```bat
msbuild win\super-imposer.sln /p:Configuration=Release /p:Platform=x64
    -> win\x64\Release\super-imposer.exe / demo_earth_win.exe
```

GLFW の場所は `win/Directory.Build.props` の `GLFW_DIR` で変更できます。MinGW でのクロスコンパイル用に `win/Makefile.mingw` もあります。

```bat
demo_earth_win.exe
super-imposer.exe
```

### macOS

```sh
brew install glfw
make -C mac                 # -> mac/super-imposer-mac / mac/demo_earth_mac
./mac/demo_earth_mac &      # デモ窓：宇宙から見た地球（固定パイプライン OpenGL）
./mac/super-imposer-mac
```

起動時に、不足している許可があれば説明ダイアログを表示し、システム設定の該当画面を開けます。必要な許可は2つです。「画面収録」（窓の一覧表示と取り込みに使用。許可しないと窓の一覧とプレビューが取得できません。許可した後はプログラムを再起動してください）と「アクセシビリティ」（背景窓を前景窓の下に回す機能に使用）です。どちらも「システム設定 → プライバシーとセキュリティ」の各項目で `super-imposer-mac` を有効にしてください。

### Linux（X11）

依存パッケージ（Debian/Ubuntu の例）：`libglfw3-dev libxcomposite-dev libx11-dev libxext-dev libgl1-mesa-dev`

```sh
make GLFW_PREFIX=/usr XCOMP_PREFIX=/usr   # -> super-imposer / demo_earth
./demo_earth &                             # デモ窓：宇宙から見た地球（固定パイプライン OpenGL）
./super-imposer                            # 設定 GUI が開く
```

### GUI モード（引数なし）

引数なしで起動すると設定 GUI が開きます。開いている窓の一覧から前景と背景の窓を選び、「合成を開始」を押すと合成が始まります。各リストには検索欄があり、タイトルやプロセス名で窓を絞り込めます。右側には選択中の2つの窓のライブプレビューが表示され、切り取り範囲は黄色の破線枠で示されます。切り取り範囲・キー色・表示方式などの設定は「詳細設定」の中に入っていて、開くまで表示されません。XEiJ・XM6 TypeG・pix68k・ix68k・MPX68k の窓や WebX68k（ブラウザ、全画面表示でも通常表示でも）を選ぶと、ゲスト画面だけを切り取る範囲が初期値として自動で入ります（手で変更した後は上書きされません）。前景の抜き色で透明になる部分を市松模様で示す表示も、詳細設定のチェックボックスで有効化できます（既定はオフ）。合成中も設定窓は残り、「停止」で選択画面に戻ります。引数を1つでも付けると、従来どおり即座に合成を始めます（下表）。GUI は日本語／英語の両対応で、上部の「言語」メニューから切り替えられます（初期状態では OS の表示言語に従います）。設定窓のタイトルとメニューバーの右端にはバージョンが表示され、起動しているビルドを確認できます（コマンドラインでは `--version` でも表示されます）。日本語フォント（M PLUS 1p、SIL Open Font License 1.1）はプログラムに組み込まれているため、フォントファイルを用意する必要はありません。

### 自動切り取り

設定 GUI で次の窓を選ぶと、絵の部分だけを切り取る範囲が初期値として自動で入ります（手で変更した後は上書きされません。ずれていたらプレビュー上のドラッグで直してください）。

- **X68000 エミュレータ**：XEiJ、WebX68k（ブラウザ、全画面表示でも通常表示でも）、XM6 TypeG、pix68k、ix68k、MPX68K。メニューやステータスバー、ソフトウェアキーボードなどを除き、ゲスト画面だけを切り取ります
- **動画サイト**：YouTube、Vimeo、Twitch、Netflix、Prime Video、Hulu、TVer、ABEMA、ニコニコ。ブラウザのアドレスバーやコメント欄などを除き、動画部分だけを切り取るよう推定します（DRM 保護された動画は黒く取り込まれる場合があります）

### 背景窓を前景窓の下に重ねる

背景に動画窓などを置くと、合成結果と元の窓で同じ絵が画面を二重に占有します。最小化すると取り込みが止まってしまうため、その代わりに、設定 GUI の詳細設定「開始時に背景窓を前景窓の下に重ねる」（コマンドラインでは `--tuck-bg`、既定オフ）を有効にすると、合成開始時に背景窓を前景窓の左上へ移動して最背面へ送り、下に隠します。取り込みは止まりません。背景窓が前景窓より大きい場合は、はみ出した部分が見えます。macOS では「アクセシビリティ」の許可が必要です（起動時に説明と設定画面への案内を表示します）。

![背景窓を前景窓の下に重ねる](docs/images/tuck-bg.png)

### 起動オプション（3プラットフォーム共通）

| オプション | 意味 | 既定値 |
|---|---|---|
| `--title-a STR` / `--title-b STR` | タイトルの部分一致でソース窓を選ぶ | `XEiJ` / `EARTH (demo)` |
| `--crop-a X,Y,W,H` / `--crop-b X,Y,W,H` | 切り取り範囲（クライアント左上からの位置と大きさ。W/H が 0 なら端まで） | A は上端28を除く、B は全体 |
| `--key RRGGBB` | キー色（前景レイヤで透明になる色） | `000000`（黒） |
| `--window` | 貼り付きオーバーレイではなく独立出力ウィンドウにする | オーバーレイ |
| `--aspect fit\|stretch` | 解像度・アスペクト比が合わない場合の合わせ方。`fit`＝アスペクト比を保ち黒帯、`stretch`＝引き伸ばし | `fit` |
| `--bg-brightness N` | 背景の明るさ（0.0〜1.0） | `1.0` |
| `--tuck-bg` | 開始時に背景窓を前景窓の下に重ねる（左上を揃えて最背面へ。同じ絵が画面を二重に占有しないため。macOS ではアクセシビリティの許可が必要） | オフ |
| `--capture auto\|wgc\|print`（Windows のみ） | 取り込みバックエンド。`wgc`＝Windows Graphics Capture、`print`＝PrintWindow、`auto`＝wgc を試し、だめなら print | `auto` |
| `--version` | バージョンとビルド日時を表示して終了 | ― |
| `--help` | 使い方を表示して終了 | ― |

### 解像度とアスペクト比の合わせ方

前景と背景の解像度が違う場合は、両方とも出力サイズへスケールして合わせます。アスペクト比（縦横比）まで違う場合の扱いは、設定 GUI の詳細設定「アスペクト比」または `--aspect` オプションで選べます。

![fit と stretch の違い](docs/images/aspect.png)

- **`fit`（既定・黒帯）**：アスペクト比を保ったまま出力に収まる最大サイズへスケールし、中央に置きます。余った部分は背景が見え、背景が無い（閉じられた）場合は黒帯になります。背景レイヤ自体は出力を埋めるよう切り取って拡大されるため、通常は黒帯ではなく背景がそのまま見えます。絵が歪まないので、通常はこちらがおすすめです。
- **`stretch`（引き伸ばし）**：アスペクト比を変えて出力いっぱいに引き伸ばします。余白は出ませんが、絵が横長・縦長に歪みます。

なお貼り付きオーバーレイでは出力サイズ＝前景の切り取りサイズなので前景は常に等倍で、この設定が効くのは主に独立出力ウィンドウをリサイズしたときと、背景側の合わせ方です。

## 仕様と開発状況

version 1 の仕様、プロトタイプの範囲、動作確認の状況、ロードマップは [docs/spec.md](docs/spec.md) にまとめています。

## 実はエミュレータ以外でも

あくまで X68000 のスーパーインポーズの再現が目的ですが、仕組みは「黒背景の窓の黒を透明にして後ろの窓を見せる」だけなので、前景はエミュレータに限りません。黒背景のエディタやターミナルで作業しながら、背景に YouTube などの動画を流す、といった使い方もできます。ここまで読んでくださった方への、ささやかなおまけです。

## アイコンのクレジット

アプリアイコンの地球は、[Solar System Scope](https://www.solarsystemscope.com/textures/) の
地球テクスチャ（昼・夜・雲）を加工したものです。元のテクスチャは
[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) で提供されています。
球への投影、光の計算、色調整、切り抜きを行い、独自の窓枠とドット絵を重ねています。

## 謝辞

本プロジェクトの開発（ビルド、エミュレータでの検証、ドキュメント整備）には、Meta のパーソナル AI エージェント Muse を活用しています。

パーソナルエージェントに興味があれば、こちらから Muse を試せます： https://muse.ai/join （参加後48時間以内に「設定」のコード入力で **RARMB6** を使うと、あなたと私の両方にボーナストークンが付きます）
