#pragma once

// SKSE Menu Framework 整合（遊戲內按 F1 開啟，或從 ESC 選單的「SKSE FRAMEWORK」進入）
namespace MenuUI
{
	// 在 SKSEPluginLoad 中呼叫；若玩家沒有安裝 SKSE Menu Framework 則自動略過
	void Register();
}
