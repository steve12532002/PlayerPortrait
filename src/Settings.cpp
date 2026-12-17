#include "Settings.h"

namespace
{
	constexpr const char* kPath = "Data\\SKSE\\Plugins\\PlayerPortrait.ini";

	std::string ReadRaw(const char* a_section, const char* a_key)
	{
		char buf[64]{};
		::GetPrivateProfileStringA(a_section, a_key, "", buf, sizeof(buf), kPath);
		return buf;
	}

	float ReadFloat(const char* a_section, const char* a_key, float a_default)
	{
		const auto s = ReadRaw(a_section, a_key);
		if (s.empty()) {
			return a_default;
		}
		char*       end = nullptr;
		const float v = std::strtof(s.c_str(), &end);
		return end != s.c_str() ? v : a_default;
	}

	long long ReadInt(const char* a_section, const char* a_key, long long a_default)
	{
		const auto s = ReadRaw(a_section, a_key);
		return s.empty() ? a_default : std::strtoll(s.c_str(), nullptr, 0);  // 支援 0x 開頭
	}

	bool ReadBool(const char* a_section, const char* a_key, bool a_default)
	{
		return ReadInt(a_section, a_key, a_default ? 1 : 0) != 0;
	}

	void ReadColor(const char* a_section, const char* a_prefix, float* a_out, int a_count)
	{
		static constexpr const char* suffix[4]{ "R", "G", "B", "A" };
		for (int i = 0; i < a_count; ++i) {
			const std::string key = std::string(a_prefix) + suffix[i];
			a_out[i] = ReadFloat(a_section, key.c_str(), a_out[i]);
		}
	}

	void Write(const char* a_section, const char* a_key, const std::string& a_value)
	{
		::WritePrivateProfileStringA(a_section, a_key, a_value.c_str(), kPath);
	}
	void WriteFloat(const char* a_section, const char* a_key, float a_value) { Write(a_section, a_key, std::format("{:.4f}", a_value)); }
	void WriteInt(const char* a_section, const char* a_key, long long a_value) { Write(a_section, a_key, std::to_string(a_value)); }
	void WriteHex(const char* a_section, const char* a_key, std::uint32_t a_value) { Write(a_section, a_key, std::format("0x{:X}", a_value)); }
	void WriteBool(const char* a_section, const char* a_key, bool a_value) { Write(a_section, a_key, a_value ? "1" : "0"); }

	void WriteColor(const char* a_section, const char* a_prefix, const float* a_in, int a_count)
	{
		static constexpr const char* suffix[4]{ "R", "G", "B", "A" };
		for (int i = 0; i < a_count; ++i) {
			const std::string key = std::string(a_prefix) + suffix[i];
			WriteFloat(a_section, key.c_str(), a_in[i]);
		}
	}
}

void Settings::Load()
{
	enabled = ReadBool("General", "bEnabled", enabled);
	toggleKey = static_cast<int>(ReadInt("General", "iToggleKey", toggleKey));
	toggleModifier = static_cast<Modifier>(std::clamp<long long>(ReadInt("General", "iToggleModifier", static_cast<int>(toggleModifier)), 0, 3));
	hideWhenPaused = ReadBool("General", "bHideWhenPaused", hideWhenPaused);
	chineseMenu = ReadBool("General", "bChineseMenu", chineseMenu);
	debugLog = ReadBool("General", "bDebugLog", debugLog);

	showEquipment = ReadBool("Appearance", "bShowEquipment", showEquipment);
	hideHairWithWig = ReadBool("Appearance", "bHideHairWithWig", hideHairWithWig);
	wigSlotMask = static_cast<std::uint32_t>(ReadInt("Appearance", "iWigSlotMask", wigSlotMask));

	posX = ReadFloat("Layout", "fPosX", posX);
	posY = ReadFloat("Layout", "fPosY", posY);
	displaySize = ReadFloat("Layout", "fDisplaySize", displaySize);
	circular = ReadBool("Layout", "bCircular", circular);
	opacity = ReadFloat("Layout", "fOpacity", opacity);
	borderWidth = ReadFloat("Layout", "fBorderWidth", borderWidth);
	ReadColor("Layout", "fBorder", borderColor, 3);
	ReadColor("Layout", "fBackground", background, 4);

	renderSize = static_cast<int>(std::clamp<long long>(ReadInt("Performance", "iRenderSize", renderSize), 64, 1024));
	updateFps = std::clamp(ReadFloat("Performance", "fUpdateFPS", updateFps), 1.0f, 60.0f);
	skipUnchanged = ReadBool("Performance", "bSkipUnchanged", skipUnchanged);

	fovDeg = ReadFloat("Camera", "fFOV", fovDeg);
	zoom = std::max(0.1f, ReadFloat("Camera", "fZoom", zoom));
	yawDeg = ReadFloat("Camera", "fYaw", yawDeg);
	pitchDeg = ReadFloat("Camera", "fPitch", pitchDeg);
	verticalOffset = ReadFloat("Camera", "fVerticalOffset", verticalOffset);

	lightYawDeg = ReadFloat("Lighting", "fLightYaw", lightYawDeg);
	lightPitchDeg = ReadFloat("Lighting", "fLightPitch", lightPitchDeg);
	ambient = std::clamp(ReadFloat("Lighting", "fAmbient", ambient), 0.0f, 1.0f);
	brightness = ReadFloat("Lighting", "fBrightness", brightness);

	MarkDirty();
	logger::info("Settings loaded: render {}px @ {} fps, display {}px", renderSize, updateFps, displaySize);
}

void Settings::Save() const
{
	WriteBool("General", "bEnabled", enabled);
	WriteHex("General", "iToggleKey", static_cast<std::uint32_t>(toggleKey));
	WriteInt("General", "iToggleModifier", static_cast<int>(toggleModifier));
	WriteBool("General", "bHideWhenPaused", hideWhenPaused);
	WriteBool("General", "bChineseMenu", chineseMenu);
	WriteBool("General", "bDebugLog", debugLog);

	WriteBool("Appearance", "bShowEquipment", showEquipment);
	WriteBool("Appearance", "bHideHairWithWig", hideHairWithWig);
	WriteHex("Appearance", "iWigSlotMask", wigSlotMask);

	WriteFloat("Layout", "fPosX", posX);
	WriteFloat("Layout", "fPosY", posY);
	WriteFloat("Layout", "fDisplaySize", displaySize);
	WriteBool("Layout", "bCircular", circular);
	WriteFloat("Layout", "fOpacity", opacity);
	WriteFloat("Layout", "fBorderWidth", borderWidth);
	WriteColor("Layout", "fBorder", borderColor, 3);
	WriteColor("Layout", "fBackground", background, 4);

	WriteInt("Performance", "iRenderSize", renderSize);
	WriteFloat("Performance", "fUpdateFPS", updateFps);
	WriteBool("Performance", "bSkipUnchanged", skipUnchanged);

	WriteFloat("Camera", "fFOV", fovDeg);
	WriteFloat("Camera", "fZoom", zoom);
	WriteFloat("Camera", "fYaw", yawDeg);
	WriteFloat("Camera", "fPitch", pitchDeg);
	WriteFloat("Camera", "fVerticalOffset", verticalOffset);

	WriteFloat("Lighting", "fLightYaw", lightYawDeg);
	WriteFloat("Lighting", "fLightPitch", lightPitchDeg);
	WriteFloat("Lighting", "fAmbient", ambient);
	WriteFloat("Lighting", "fBrightness", brightness);

	logger::info("Settings saved");
}
