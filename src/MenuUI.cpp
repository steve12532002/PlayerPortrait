#include "MenuUI.h"

#include "PortraitRenderer.h"
#include "Settings.h"

// 由 SKSE Menu Framework 提供的單一標頭檔，請從其 GitHub 範例專案複製到 src/ 或 include 路徑。
// 本檔是唯一呼叫該框架的地方；若框架版本 API 有差異，只需修改這個檔案。
#include "SKSEMenuFramework.h"

namespace MenuUI
{
	namespace
	{
		// 框架預設字型多半沒有中文字形，所以預設使用英文標籤；
		// 若你的框架字型支援中文，可在 INI 設 bChineseMenu=1。
		const char* L(const char* a_en, const char* a_zh)
		{
			return Settings::GetSingleton()->chineseMenu ? a_zh : a_en;
		}

		// ---------------- 熱鍵擷取 ----------------
		bool                   g_capturing = false;
		std::array<bool, 256>  g_prevDown{};

		bool IsModifierOrMouse(int a_vk)
		{
			switch (a_vk) {
			case VK_LBUTTON: case VK_RBUTTON: case VK_MBUTTON: case VK_XBUTTON1: case VK_XBUTTON2: case VK_CANCEL:
			case VK_SHIFT: case VK_CONTROL: case VK_MENU:
			case VK_LSHIFT: case VK_RSHIFT: case VK_LCONTROL: case VK_RCONTROL: case VK_LMENU: case VK_RMENU:
			case VK_LWIN: case VK_RWIN:
				return true;
			default:
				return false;
			}
		}

		void SnapshotKeys()
		{
			for (int vk = 0; vk < 256; ++vk) {
				g_prevDown[vk] = (::GetAsyncKeyState(vk) & 0x8000) != 0;
			}
		}

		// 回傳 true 表示擷取結束（成功或取消）
		bool PollCapture()
		{
			auto settings = Settings::GetSingleton();
			for (int vk = 1; vk < 256; ++vk) {
				const bool down = (::GetAsyncKeyState(vk) & 0x8000) != 0;
				const bool pressed = down && !g_prevDown[vk];
				g_prevDown[vk] = down;
				if (!pressed || IsModifierOrMouse(vk)) {
					continue;
				}
				if (vk == VK_ESCAPE) {
					return true;  // 取消
				}

				// 按下當下有按著的副按鍵一併記錄：例如按住 Ctrl 再按 V → Ctrl + V
				const bool ctrl = (::GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
				const bool shift = (::GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
				const bool alt = (::GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
				settings->toggleKey = vk;
				settings->toggleModifier = ctrl  ? Settings::Modifier::kCtrl :
				                           shift ? Settings::Modifier::kShift :
				                           alt   ? Settings::Modifier::kAlt :
				                                   Settings::Modifier::kNone;
				return true;
			}
			return false;
		}

		std::string KeyName(int a_vk)
		{
			if (a_vk <= 0) {
				return "None";
			}
			UINT scan = ::MapVirtualKeyA(static_cast<UINT>(a_vk), MAPVK_VK_TO_VSC);
			// 方向鍵、Insert/Delete、Home/End、PageUp/Down 等需要「擴充鍵」位元才會得到正確名稱
			switch (a_vk) {
			case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
			case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
			case VK_DIVIDE: case VK_NUMLOCK:
				scan |= 0x100;
				break;
			default:
				break;
			}
			char buf[64]{};
			if (::GetKeyNameTextA(static_cast<LONG>(scan << 16), buf, sizeof(buf)) > 0) {
				return buf;
			}
			return std::format("0x{:02X}", a_vk);
		}

		std::string HotkeyLabel()
		{
			const auto settings = Settings::GetSingleton();
			static constexpr const char* mods[]{ "", "Ctrl + ", "Shift + ", "Alt + " };
			return std::string(mods[static_cast<int>(settings->toggleModifier)]) + KeyName(settings->toggleKey);
		}

		// ---------------- 小工具：改動即標記重繪 ----------------
		bool Changed(bool a_changed)
		{
			if (a_changed) {
				Settings::GetSingleton()->MarkDirty();
			}
			return a_changed;
		}

		void __stdcall RenderSettings()
		{
			using namespace ImGuiMCP;

			auto settings = Settings::GetSingleton();
			auto renderer = PortraitRenderer::GetSingleton();
			renderer->NotifyMenuOpen();  // 選單開著時強制顯示頭像以便預覽

			// ===== 一般 =====
			SeparatorText(L("General", "一般"));
			Changed(Checkbox(L("Enabled", "啟用"), &settings->enabled));
			Changed(Checkbox(L("Hide when game is paused", "遊戲暫停時隱藏"), &settings->hideWhenPaused));

			// 熱鍵：可自由設定主按鍵 + 副按鍵
			Text("%s: %s", L("Toggle hotkey", "顯示熱鍵"), HotkeyLabel().c_str());
			if (g_capturing) {
				Text("%s", L(">> Press the new key combination (Esc to cancel) <<", ">> 請按下新的按鍵組合（Esc 取消）<<"));
				if (PollCapture()) {
					g_capturing = false;
					renderer->SetHotkeyCaptureActive(false);
				}
			} else if (Button(L("Set hotkey...", "設定熱鍵…"))) {
				g_capturing = true;
				renderer->SetHotkeyCaptureActive(true);
				SnapshotKeys();  // 忽略按下按鈕前就已按住的鍵
			}

			static const char* modsEn[]{ "None", "Ctrl", "Shift", "Alt" };
			static const char* modsZh[]{ "無", "Ctrl", "Shift", "Alt" };
			int mod = static_cast<int>(settings->toggleModifier);
			if (Combo(L("Modifier key", "副按鍵"), &mod, settings->chineseMenu ? modsZh : modsEn, 4)) {
				settings->toggleModifier = static_cast<Settings::Modifier>(mod);
			}

			// ===== 外觀 =====
			SeparatorText(L("Appearance", "外觀"));
			Changed(Checkbox(L("Show equipment", "顯示身上裝備"), &settings->showEquipment));
			Changed(Checkbox(L("Hide own hair when wearing a wig", "戴假髮時隱藏原本頭髮"), &settings->hideHairWithWig));

			if (TreeNode(L("Wig slots", "假髮使用的裝備欄位"))) {
				TextWrapped("%s", L("An item worn in any checked slot counts as a wig (default 31 Hair, 41 Long Hair).",
										"勾選的欄位只要有穿東西就視為戴假髮（預設 31 頭髮、41 長髮）。"));
				for (int slot = 30; slot <= 61; ++slot) {
					const std::uint32_t bit = 1u << (slot - 30);
					bool                on = (settings->wigSlotMask & bit) != 0;
					if ((slot - 30) % 8 != 0) {
						SameLine();
					}
					const std::string label = std::to_string(slot);
					if (Changed(Checkbox(label.c_str(), &on))) {
						settings->wigSlotMask = on ? (settings->wigSlotMask | bit) : (settings->wigSlotMask & ~bit);
					}
				}
				TreePop();
			}

			// ===== 大小與位置 =====
			SeparatorText(L("Size & Position", "大小與位置"));
			Changed(SliderFloat(L("Size (px @1080p)", "大小（1080p 像素）"), &settings->displaySize, 64.0f, 512.0f, "%.0f"));
			Changed(SliderFloat(L("Position X", "水平位置"), &settings->posX, 0.0f, 1.0f, "%.3f"));
			Changed(SliderFloat(L("Position Y", "垂直位置"), &settings->posY, 0.0f, 1.0f, "%.3f"));
			Changed(Checkbox(L("Circular", "圓形"), &settings->circular));
			Changed(SliderFloat(L("Opacity", "不透明度"), &settings->opacity, 0.1f, 1.0f, "%.2f"));
			Changed(SliderFloat(L("Border width", "邊框寬度"), &settings->borderWidth, 0.0f, 0.15f, "%.3f"));
			Changed(ColorEdit3(L("Border color", "邊框顏色"), settings->borderColor));
			Changed(ColorEdit4(L("Background", "背景"), settings->background));

			// ===== 鏡頭（人物遠近） =====
			SeparatorText(L("Camera", "鏡頭"));
			Changed(SliderFloat(L("Distance (zoom)", "人物遠近（縮放）"), &settings->zoom, 0.2f, 3.0f, "%.2f"));
			Changed(SliderFloat(L("Vertical offset", "上下取景"), &settings->verticalOffset, -2.0f, 1.0f, "%.2f"));
			Changed(SliderFloat(L("Yaw", "水平角度"), &settings->yawDeg, -180.0f, 180.0f, "%.0f"));
			Changed(SliderFloat(L("Pitch", "俯仰角度"), &settings->pitchDeg, -45.0f, 45.0f, "%.0f"));
			Changed(SliderFloat(L("Field of view", "視野角"), &settings->fovDeg, 10.0f, 60.0f, "%.0f"));

			// ===== 光照 =====
			SeparatorText(L("Lighting", "光照"));
			Changed(SliderFloat(L("Brightness", "光照強度"), &settings->brightness, 0.2f, 2.5f, "%.2f"));
			Changed(SliderFloat(L("Ambient", "環境光"), &settings->ambient, 0.0f, 1.0f, "%.2f"));
			Changed(SliderFloat(L("Light yaw", "光源水平角"), &settings->lightYawDeg, -180.0f, 180.0f, "%.0f"));
			Changed(SliderFloat(L("Light pitch", "光源高度角"), &settings->lightPitchDeg, -60.0f, 89.0f, "%.0f"));

			// ===== 效能 =====
			SeparatorText(L("Performance", "效能"));
			Changed(SliderFloat(L("Update rate (FPS)", "更新頻率（FPS）"), &settings->updateFps, 1.0f, 60.0f, "%.0f"));
			static const int   sizes[]{ 128, 192, 256, 384, 512 };
			static const char* sizeLabels[]{ "128", "192", "256", "384", "512" };
			int sizeIndex = 2;
			for (int i = 0; i < 5; ++i) {
				if (sizes[i] == settings->renderSize) {
					sizeIndex = i;
				}
			}
			if (Combo(L("Render resolution", "渲染解析度"), &sizeIndex, sizeLabels, 5)) {
				settings->renderSize = sizes[sizeIndex];
				settings->MarkDirty();
			}
			Changed(Checkbox(L("Skip redraw when unchanged", "內容未變時不重繪"), &settings->skipUnchanged));
			Changed(Checkbox(L("Chinese menu labels (needs CJK font)", "中文選單（需字型支援）"), &settings->chineseMenu));

			// ===== 儲存 =====
			Separator();
			if (Button(L("Save", "儲存"))) {
				settings->Save();
			}
			SameLine();
			if (Button(L("Reload from INI", "從 INI 重新載入"))) {
				settings->Load();
			}
		}
	}

	void Register()
	{
		if (!SKSEMenuFramework::IsInstalled()) {
			logger::info("SKSE Menu Framework not installed; in-game settings unavailable (INI still works)");
			return;
		}
		SKSEMenuFramework::SetSection("Player Portrait");
		SKSEMenuFramework::AddSectionItem("Settings", RenderSettings);
		logger::info("Registered SKSE Menu Framework page");
	}
}
