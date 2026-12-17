# PlayerPortrait：主角即時頭像（SKSE 外掛）

在 HUD 角落顯示主角的**即時頭像**。表情、眨眼、對話口型、RaceMenu 捏臉、換髮型，以及**身上穿的裝備**（盔甲、頭盔、披風、飾品、假髮）都會即時反映出來。

- 戴假髮時自動隱藏角色原本的頭髮，只顯示假髮（可自訂哪些裝備欄位算假髮）
- 大小、位置、人物遠近、鏡頭角度、光照強弱都能在遊戲內 **SKSE Menu Framework** 即時調整並儲存
- 顯示熱鍵可自由設定主按鍵與副按鍵（預設 **Ctrl + V**）
適用 Skyrim SE / AE / VR，使用 CommonLibSSE-NG 建置。

---

## 為什麼開銷低

| 做法 | 效果 |
|---|---|
| **不重畫場景**：只畫 `BSFaceGenNiNodeSkinned` 底下的幾個網格（頭、眼、眉、髮、鬍子），而且直接沿用遊戲已在 GPU 上的頂點緩衝、索引緩衝和貼圖 | 不額外佔用 VRAM，也不需要重新載入貼圖 |
| **只上傳表情資料**：FaceGen 表情由遊戲在 CPU 寫入 `BSDynamicTriShape::dynamicData`，外掛只複製這份位置資料（頭部約 1~2 千個頂點 × 16 B ≈ 30 KB） | 每次更新的 CPU 工作在微秒等級 |
| **內容沒變就不重繪**：用 `memcmp` 比對位置資料，再用雜湊比對零件組合、貼圖和髮色 | 角色面無表情時 GPU 幾乎不做事 |
| **限制更新頻率**：預設最多每秒 15 次 | 就算表情一直在變，負擔也有上限 |
| **小尺寸渲染目標**：256² 的 RT 加上極簡光照（Half-Lambert，沒有陰影和後處理） | 一次更新大約只有十幾個 draw call，數萬個三角形 |
| **不做蒙皮**：在綁定姿勢空間繪製 | 省掉骨骼計算，而且頭像永遠是正臉，不會跟著主角轉頭亂晃 |
| **每幀只做一次合成**：一個 4 頂點的三角帶，圓形遮罩和邊框都在像素著色器裡算 | 每幀成本可以忽略 |

預期開銷大約是：GPU 每次更新 < 0.1 ms，每幀合成約 0.01 ms，CPU 每次更新 < 0.05 ms。

---

## 建置

需要：Visual Studio 2022（C++ 桌面開發）、CMake 3.24+、Ninja、vcpkg（設定 `VCPKG_ROOT` 環境變數）。

0. 確認 `include/SKSEMenuFramework.h` 已放好（從 SKSE Menu Framework 的 GitHub 範例專案複製）。
1. 在 `vcpkg-configuration.json` 的兩個 `baseline` 欄位填入最新的 commit SHA：
   ```
   git ls-remote https://github.com/microsoft/vcpkg HEAD
   git ls-remote https://gitlab.com/colorglass/vcpkg-colorglass HEAD
   ```
2. 在 x64 Native Tools Command Prompt 中執行：
   ```
   cmake --preset release
   cmake --build --preset release
   ```
3. 產生的檔案是 `build/release/PlayerPortrait.dll`。如果設定了 `SKYRIM_MOD_DIR`（例如 MO2 的 mods 資料夾），建置完會自動複製過去。

> 你也可以把 `src/` 直接放進現成的 CommonLibSSE-NG 範本專案（例如 CharmedBaryon 的 CommonLibSSE-NG template）裡編譯。

## 安裝

```
Data/SKSE/Plugins/PlayerPortrait.dll
Data/SKSE/Plugins/PlayerPortrait.ini
```
需要 SKSE64，以及對應遊戲版本的 Address Library。
遊戲內設定需要 **SKSE Menu Framework**（選用；沒裝的話仍可用 INI 設定）。

---

## 設定

### 遊戲內（SKSE Menu Framework）
按 F1（框架預設）→ **Player Portrait → Settings**。選單開著時頭像會強制顯示，拖動滑桿就能即時看到效果；調好後按 **Save** 寫回 INI。

| 分類 | 可調整項目 |
|---|---|
| 一般 | 啟用、暫停時隱藏、**顯示熱鍵**（按「Set hotkey...」後直接按下想要的組合，例如按住 Ctrl 再按 V；Esc 取消）、副按鍵（無 / Ctrl / Shift / Alt） |
| 外觀 | 顯示身上裝備、戴假髮時隱藏原本頭髮、假髮使用的裝備欄位（30~61 勾選） |
| 大小與位置 | 大小、水平/垂直位置、圓形或方形、不透明度、邊框寬度與顏色、背景色 |
| 鏡頭 | **人物遠近**、上下取景、水平角度、俯仰角度、視野角 |
| 光照 | **光照強度**、環境光、光源水平角、光源高度角 |
| 效能 | 更新頻率、渲染解析度、內容未變時不重繪 |

> 選單預設使用英文標籤，因為框架的預設字型多半沒有中文字形。如果你的字型支援中文，勾選最下方的「Chinese menu labels」即可切換。

### INI（PlayerPortrait.ini）
所有項目都對應 INI 中的一行，沒有安裝 SKSE Menu Framework 時也能直接編輯。

### 假髮判定
只要「假髮欄位」中任何一欄有穿東西，就把角色原本的頭髮（含髮際線等附屬零件）隱藏。預設欄位是 31（Hair）和 41（Long Hair）。如果你的假髮模組用的是其他欄位（常見的有 43、44、57），在選單裡勾選那一欄即可。頭盔也會佔 31 欄，此時隱藏頭髮正好符合遊戲本身的行為。

---

## 程式結構

```
src/
  main.cpp              SKSE 進入點，在 kDataLoaded 時初始化
  Settings.*            讀取 INI（Win32 API，沒有額外相依）
  PortraitRenderer.*    核心：收集臉部與裝備網格、假髮判定、上傳表情、離屏渲染、合成到螢幕
  MenuUI.*              SKSE Menu Framework 設定頁與熱鍵擷取（唯一呼叫該框架的檔案）
  Shaders.h             HLSL（執行時以 d3dcompiler_47 編譯一次）
  StateBackup.h         完整備份並還原 D3D11 狀態，避免和 ENB、ReShade 衝突
```

運作流程：Hook `IDXGISwapChain::Present`（vtable 第 8 項），每次呼叫時：
1. 檢查是否該顯示（載入畫面、主選單、HUD 關閉、暫停時不顯示）
2. 到了更新時間（或設定剛改過）時：走訪主角第三人稱模型，收集臉部與有蒙皮的裝備網格，複製表情資料，有變化才繪製到 RT
3. 把 RT 合成到後緩衝區的指定位置

---

## 已知限制與注意事項

- **還沒有實際編譯測試過。** CommonLibSSE-NG 不同版本的成員名稱略有差異，最可能需要調整的地方有：
  - `NiSourceTexture::rendererTexture->resourceView`（`GetSRV()`）
  - `BSGraphics::Renderer::GetRuntimeData()` 中的 `forwarder`、`context`、`renderWindows[0].swapChain`
  - `BSDynamicTriShape` 的 `dynamicData`、`dataSize`、`lock`
  - `BSLightingShaderMaterialFacegen::tintTexture`、`...HairTint::tintColor`
  - `Actor::GetWornArmor(BipedObjectSlot)`、`TESNPC::GetCurrentHeadPartByType`、`BGSHeadPart::extraParts`
  - SKSE Menu Framework：`ImGuiMCP::` 函式名稱（如 `SeparatorText`、`Combo`、`ColorEdit3`）依框架版本可能不同，全部集中在 `MenuUI.cpp`
- **裝備以綁定姿勢呈現**：為了省資源不做骨骼計算，所以身體是 Skyrim 的基準姿勢（雙臂向兩側張開）。胸像取景下手臂大多在畫面外，但把「人物遠近」拉得很遠時會看到。
- 背上的武器、盾牌、箭袋這類沒有蒙皮、直接掛在骨骼上的物件不會顯示。
- 會發光的裝備部位（使用 BSEffectShader 的網格）不會顯示。
- **眼球不會轉動**：眼睛靠骨骼旋轉，綁定姿勢渲染不包含這部分。表情與眼皮的 morph 都會正常顯示。
- **HDT-SMP / CBPC 頭髮物理不會反映**，頭髮會顯示成靜止的造型。
- 光照是簡化版本，沒有次表面散射、鏡面反射或環境光遮蔽，目的是在小尺寸下用最少成本得到乾淨的畫面。
- 使用部分自訂頂點格式的頭部零件（例如沒有法線的網格）會被略過。
- 頭像繪製在所有 UI 之上。如果和其他 HUD 模組重疊，請調整 `fPosX` / `fPosY`。
