# IE Recomp エンジン 3DS：イナズマイレブン3

[![Build](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml)
[![Tests](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml)
[![ライセンス：MIT](https://img.shields.io/badge/license-MIT-blue.svg)](../../LICENSE)
[![Discord](https://img.shields.io/badge/Discord-IE%20Recomp-5865F2?logo=discord&logoColor=white)](https://discord.gg/wWQhqh8KJU)

🌐 [English](../../README.md) · [Français](../../README.fr.md) · [Italiano](README.it.md) · **日本語** · [Español](README.es.md) · [Deutsch](README.de.md)

<p align="center">
  <img src="../media/compare-ie3-future-3ds.webp" width="240" alt="ニンテンドー3DSの未来の通り：上画面（400×240）に2Dマップ、下画面（320×240）に3Dフィールド">
  <img src="../media/compare-ie3-future-recomp.webp" width="513" alt="IE Recomp 3DSの同じシーン：くっきりした3D解像度×2・ワイドスクリーン16:9と小画面マップ">
  <br><sub><b>左：</b>ニンテンドー3DS（×1、実機と同じ上下2画面）。<b>右：</b>移植版の同じシーン（3D解像度×2、シャープなピクセルテクスチャ、ワイドスクリーン16:9＋小画面）。</sub>
</p>

ニンテンドー3DS の **イナズマイレブン3**（欧州版：*Team Ogre Attacks!*［ジ・オーガ］、*Bomb Blast*［ボンバー］、*Lightning Bolt*［スパーク］）を、**静的リコンパイル**によって PC にネイティブ移植するエンジンです。ゲームの ARM コード（本体および CRO モジュール）をあらかじめ C 言語へ変換して PC 向けにコンパイルし、3DS のシステムサービス、GPU（PICA200）、サウンド（DSP）を再実装しています。エミュレーターや 3DS ファームウェアは不要です。

このリポジトリは IE Recomp プロジェクトの 3DS エンジンです。**遊ぶには [IE Recomp ランチャー](https://github.com/NassCT/ie-recomp/releases/latest)（[リポジトリ](https://github.com/NassCT/ie-recomp)）を使用してください。** ニンテンドーDS 版（イナズマイレブン1・2）には専用のエンジンがあります。

> [!IMPORTANT]
> **ゲーム本体は含まれていません。** このリポジトリにはゲームのデータもコードも一切入っていません。所有しているカートリッジの復号済みダンプを用意すると、PC 上で展開・リコンパイル・ビルドされます。非営利のファンプロジェクトであり、レベルファイブおよび任天堂とは一切関係ありません。

<p align="center">
  <img src="../media/compare-ie3-ch1-3ds.webp" width="185" alt="第1章（円堂の通り）のニンテンドー3DS実機解像度（×1）">
  <img src="../media/compare-ie3-ch1-recomp.webp" width="575" alt="IE Recomp 3DSの第1章（円堂の通り）：ハイブリッド画面レイアウトで3D解像度×2・16:9と5:3マップを並べて表示">
  <br><sub>第1章（円堂の通り）：ニンテンドー3DS（×1）と移植版の<b>ハイブリッド</b>画面レイアウト（3D解像度×2、シャープなピクセルテクスチャ、16:9の下画面と5:3マップを並列表示）。</sub>
</p>

> [!NOTE]
> **プレビュー（`0.1.0`、未公開）。** **欧州版 6 カートリッジすべて**（`EN / FR / DE` 版・`EN / ES / IT` 版）で、レベルファイブのロゴ、各国語タイトル画面、はじめから、名前入力、セーブデータ初期化、第1章冒頭シーンまで DSP 音声付きで実機ダンプ動作を確認済みです。外部の `shared_font.bin` は不要です（メモリ内で合成するクリーンルーム SIL OFL 1.1 フォントを搭載）。*Team Ogre Attacks!*（`EN / FR / DE` 版）のストーリーは最初から最終章の第10章の途中までプレイ済みですが、最後まではまだ確認していません。
>
> 実装済みの主な機能：
> - **映像と PICA200：** 探索・試合中の下画面 3D と必殺技・ムービー時の上画面 3D 自動昇格に対応する動的 **ワイドスクリーン**（`自動`、`16:10`、`16:9`、`21:9`、`オフ`、2D メニューは 4:3 中央と正確なタッチ座標を維持）、既定でくっきりしたピクセルテクスチャ（`smooth_textures = false`）、常駐バッファと Early-Z 不透明シェーダーを備えた Vulkan / **Metal MSL 2.3** GPU シェーダー、高速ブロック ETC1 とビット完全一致ソフトウェアフォールバック、固定（`×1`〜`×4`）および動的 `自動` の **3D解像度**、内蔵 3D ベンチマーク（`--benchmark`）、`30`/`60` fps 上限、`LCD` 画面フィルター、単画面表示で黒画面を自動で隠す移動可能な **小画面**、**第2ウィンドウモード**。
> - **音声・ランタイム・快適機能：** 有界 PCM16 ストリーミング復号と 4 点 Catmull-Rom DSP リサンプリング、クリック音のない適応型 `AudioPacer`（起動時 67 ms 維持・オーバーフローフェード）、GSP VBlank IRQ 統合、CRO 間接呼び出しキャッシュとロック外 GSP/Y2R 転送、×2〜×10 の **早送り**（`R2` / `Tab` 長押し、`F2` 切替）、非同期 **`F12` PNG スクリーンショット**。
> - **ポーズメニューと操作：** DS 版同等の 2 列コントローラー操作（`LB`/`RB` 切替・確認ダイアログ付き）と各項目ヘルプを備えた **6 言語ポーズメニュー**（EN / FR / IT / JA / ES / DE）、**対話型 3DS コントローラー図**、キーボード・コントローラーの複数割り当て。
> - **実績・Discord・MOD：** 10 Hz RAM 監視と 4-CRC32 セーブデータ検証（`ina3{O,B,S}_save.dat`）・アトミック JSON 保存・任意の RecompLauncher `RL_SESSION` 連携を備えた 6 言語 **20 実績（335 pt）**、ローカル IPC による常時有効の Discord Rich Presence（タイトル画面、プロローグ／第1〜10章と現在地、4対4バトル・11対11試合のリアルタイムスコア、クレジット、クリア後）、**HD テクスチャパック**と RomFS MOD 対応（`hd/textures/`、`textures/`、`[mods] enabled`）、6 エディションすべてのランチャー CLI/INI 連携（`ie3*.ini`）、キット生成（`tools/kit.py`）。

## 対応ダンプ（確認済み欧州版 6 カートリッジ）

| カートリッジ表記（対応版） | 地域・言語 | 製品コード | Title ID | 状態 |
|---|---|---|---|---|
| Inazuma Eleven 3: Team Ogre Attacks!（ジ・オーガ） | EUR · EN / FR / DE | `CTR-P-AXGP` | `00040000000F7F00` | **プレビュー**（ストーリーは第10章の途中まで確認、最後までは未確認） |
| Inazuma Eleven 3: Team Ogre Attacks!（ジ・オーガ） | EUR · EN / ES / IT | `CTR-P-AXGZ` | `00040000000F8000` | **プレビュー**（第1章冒頭まで確認済み） |
| Inazuma Eleven 3: Bomb Blast（ボンバー） | EUR · EN / FR / DE | `CTR-P-AXBP` | `00040000000F7B00` | **プレビュー**（第1章冒頭まで確認済み） |
| Inazuma Eleven 3: Bomb Blast（ボンバー） | EUR · EN / ES / IT | `CTR-P-AXBZ` | `00040000000F7C00` | **プレビュー**（第1章冒頭まで確認済み） |
| Inazuma Eleven 3: Lightning Bolt（スパーク） | EUR · EN / FR / DE | `CTR-P-AXSP` | `00040000000F7D00` | **プレビュー**（第1章冒頭まで確認済み） |
| Inazuma Eleven 3: Lightning Bolt（スパーク） | EUR · EN / ES / IT | `CTR-P-AXSZ` | `00040000000F7E00` | **プレビュー**（第1章冒頭まで確認済み） |

各カートリッジは選択した言語のオリジナルタイトルを使用します。確認済み SHA-1 ハッシュは [`config/ie3_eur/dumps.json`](../../config/ie3_eur/dumps.json)、6 エディションの構造比較は [`docs/EDITIONS-IE3.md`](../EDITIONS-IE3.md)、セーブデータ仕様と固定 RAM アドレスは [`docs/IE3-SAVE.md`](../IE3-SAVE.md)、HD テクスチャパックと MOD ガイドは [`docs/MODS.md`](../MODS.md)、ゲームデータ（選手の能力値、必殺技、チーム、ランダマイザー付き `tools/ie3_data.py`）は [`docs/IE3-DATA.md`](../IE3-DATA.md) にまとめています。

所有カートリッジからのダンプ手順：
1. GodMode9 でカートリッジをダンプします（*Dump cart (trimmed)*）。
2. 暗号化されている場合は復号します（*Decrypt file*）。
3. `dump/` に配置します。

## ビルドと操作

必要なツール：Rust、CMake 3.24+、Ninja、C/C++ コンパイラー（Clang、GCC、または MSVC）、SDL3。ビルド手順と詳細な操作一覧は英語の [README](../../README.md#controls) および [`docs/development/DEVELOPMENT.md`](../development/DEVELOPMENT.md) を参照してください。

主なショートカット：ポーズメニュー `Esc`、早送り `Tab` / `R2`（長押し）または `F2`、画面を入れ替え `F4`、フルスクリーン `F11`、スクリーンショット `F12`。

## クレジットと法的表記

- [Clockwork](https://github.com/watchmakerers/clockwork)（watchmakerers、MIT）：静的リコンパイラー、ダンプ展開ツール、ランタイムの基盤。
- [Zakuro](https://github.com/fearkov/zakuro)（fearkov、MIT）：C++ に移植した CRO モジュールローダーおよび `ldr:ro` サービス。
- [ctrnative](https://github.com/zeranemesis/ctrnative)（zeranemesis、MIT）：*Inazuma Eleven 3* の CRO モジュール実行に関する参照。
- [SDL3](https://libsdl.org)（zlib ライセンス）、[Dear ImGui](https://github.com/ocornut/imgui)（MIT）、およびプロジェクトの出発点となった matheus2x に感謝します。

エンジン本体のコードは [MIT ライセンス](../../LICENSE) です（サードパーティ一覧は [`THIRD_PARTY.md`](../../THIRD_PARTY.md)）。*イナズマイレブン* およびそのキャラクターの権利は株式会社レベルファイブに帰属します。プレイには正当なソフトが必要であり、生成されたリコンパイル成果物は個人利用に限られます。
