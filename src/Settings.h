#pragma once

// 設定存放於 Data/SKSE/Plugins/PlayerPortrait.ini，
// 可在遊戲內透過 SKSE Menu Framework 即時調整並儲存。
struct Settings
{
	enum class Modifier : int
	{
		kNone = 0,
		kCtrl,
		kShift,
		kAlt
	};

	static Settings* GetSingleton()
	{
		static Settings s;
		return &s;
	}

	void Load();
	void Save() const;

	// 每次設定改變就 +1，渲染器據此強制重繪（不必等表情改變）
	void          MarkDirty() { ++revision; }
	std::uint32_t revision{ 1 };

	// [General]
	bool     enabled{ true };
	int      toggleKey{ 'V' };               // Windows 虛擬鍵碼
	Modifier toggleModifier{ Modifier::kCtrl };  // 預設 Ctrl + V
	bool     hideWhenPaused{ true };
	bool     chineseMenu{ false };           // 選單字型需支援中文才開啟
	bool     debugLog{ true };               // 診斷記錄（排查問題用）

	// [Appearance]
	bool          showEquipment{ true };     // 顯示身上的裝備（含身體）
	bool          hideHairWithWig{ true };   // 戴假髮時隱藏原本的頭髮
	std::uint32_t wigSlotMask{ (1u << (31 - 30)) | (1u << (41 - 30)) };  // 視為「假髮」的裝備欄位（30~61）

	// [Layout]
	float posX{ 0.015f };
	float posY{ 0.72f };
	float displaySize{ 170.0f };
	bool  circular{ true };
	float opacity{ 1.0f };
	float borderWidth{ 0.035f };
	float borderColor[3]{ 0.78f, 0.66f, 0.42f };
	float background[4]{ 0.05f, 0.05f, 0.06f, 0.85f };

	// [Performance]
	int   renderSize{ 256 };
	float updateFps{ 15.0f };
	bool  skipUnchanged{ true };

	// [Camera]
	float fovDeg{ 24.0f };
	float zoom{ 0.75f };         // 人物遠近（較小 = 拉遠，可看到肩膀與胸前裝備）
	float yawDeg{ 12.0f };
	float pitchDeg{ 4.0f };
	float verticalOffset{ -0.2f };

	// [Lighting]
	float lightYawDeg{ 35.0f };
	float lightPitchDeg{ 30.0f };
	float ambient{ 0.35f };
	float brightness{ 1.05f };   // 光照強度
};
