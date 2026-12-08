# SnipasteHdrFix

修正 Windows 開啟 HDR 時，Snipaste（以及其他用 GDI `BitBlt` 截圖的軟體）截出來的畫面過曝、發白，或開了官方校正後反而發灰的問題。

放一個 `version.dll` 到 Snipaste 的資料夾即可生效，不用改 Snipaste 本體。

## 原理

HDR 開啟時，DWM 以 scRGB（FP16、線性、BT.709，1.0 = 80 nits）合成桌面，SDR 內容會被映射成
`scRGB = sRGB_EOTF(v) × (SDR 白點 nits / 80)`。

這個 DLL hook `gdi32!BitBlt`。當來源是螢幕時，先照常呼叫原本的 BitBlt，再把落在 HDR 螢幕上的區域換成：

1. 用 DXGI Desktop Duplication 以 `R16G16B16A16_FLOAT` 取得該螢幕的原始 scRGB 畫面
2. 用 compute shader **精確反轉**上面的映射（除以 Windows 設定的 SDR 白點，套分段 sRGB OETF）
3. 只有超過 SDR 白點的像素（真正的 HDR 高光）才做保色相的壓縮

所以網頁、bilibili 影片這類 SDR 內容截出來會和原始像素**逐位元相同**。

## 和 GEEKiDoS/bitblt-hdr（Snipaste 2.11 內建的校正）的差異

| 問題 | 原版 | 本專案 |
|---|---|---|
| 色調映射拐點在 0.8，純白 255 變 224，整體發灰（Snipaste/feedback#3809、#3710） | ✗ | 拐點在 1.0，SDR 內容逐位元還原 |
| 在 gamma 空間對每個通道做色調映射，HDR 高光色相偏移 | ✗ | 以最大通道保色相壓縮 |
| 只用預設 GPU，雙顯卡筆電或接在其他顯卡的螢幕截出全黑（#3630、bitblt-hdr#11 #14） | ✗ | 每張顯卡各自建 D3D11 device |
| 新建 duplication 的第一幀（`LastPresentTime == 0`）內容不可靠，時好時壞 | ✗ | 只採用真正 present 過的幀 |
| 畫面靜止時一直等新的 Present，截圖卡住 | ✗ | 主動觸發一次 DWM 合成（1×1、1/255 透明的視窗閃一下） |
| Desktop Duplication 常駐，DWM 每幀都要額外複製（影響遊戲 / MPO） | ✗ | 閒置 3 秒自動釋放 |
| 主螢幕左邊/上面還有螢幕時座標偏移 | — | 正確換算虛擬桌面座標 |
| 全部螢幕都重繪，SDR 螢幕也經過 shader | ✗ | 只處理 HDR 螢幕，SDR 螢幕維持原生結果 |
| 失敗時 | 可能黑屏 | 保留原生 BitBlt 的結果 |

## 安裝（Snipaste）

1. Snipaste 設定 → 截圖 → 行為：**關閉**「調整 HDR 顯示器上截圖的顏色」（否則 Snipaste 會走自己的內建校正）
2. 結束 Snipaste
3. 把 `version.dll` 複製到 `Snipaste.exe` 所在資料夾（例如 `C:\Program Files\Snipaste\`，需要系統管理員權限）
4. 重新啟動 Snipaste

移除：刪掉 `version.dll` 即可。

> `version.dll` 會把所有原本的 export 轉送到 `C:\Windows\System32\version.dll`。

## 設定（選用）

在 `version.dll` 旁邊放 `hdrfix.ini`：

```ini
[hdrfix]
enabled=1     ; 0 = 不 hook
log=0         ; 1 = 寫 hdrfix.log 到 DLL 旁邊
knee=1.0      ; 高光開始壓縮的位置（相對 SDR 白點）。1.0 = SDR 逐位元還原；
              ; 調低（例如 0.8）可保留更多 HDR 高光層次，但 SDR 亮部會被壓暗
desat=0.15    ; 高光往白色去飽和的強度
```

## 編譯

需要 Visual Studio（C++ 工作負載）與 Windows SDK：

```
build.cmd
```

輸出 `build\version.dll`（x64）和驗證程式 `build\hdrtest.exe`。

## 驗證

```
build\hdrtest.exe build\version.dll
```

在 HDR 螢幕上顯示已知 sRGB 值的測試圖（灰階、R/G/B 漸層、混色），分別測試冷啟動、靜止畫面、閒置釋放後重建、局部區域偏移，並比對截圖和原始像素。全部一致才會顯示 `PASS (bit-exact)`。

## 授權

MIT。內含 [MinHook](https://github.com/TsudaKageyu/minhook)（BSD 2-Clause）。概念參考 [GEEKiDoS/bitblt-hdr](https://github.com/GEEKiDoS/bitblt-hdr)（MIT）。
