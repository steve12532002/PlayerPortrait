#include "PortraitRenderer.h"

#include "Settings.h"
#include "Shaders.h"
#include "StateBackup.h"

using namespace DirectX;

// ---------------------------------------------------------------------------
// 診斷記錄：每個項目最多每 5 秒記一次，總共最多 300 行，避免記錄檔膨脹
// ---------------------------------------------------------------------------
namespace Diag
{
	inline std::unordered_map<std::string, std::chrono::steady_clock::time_point> g_last;
	inline int g_lines = 0;

	template <class... Args>
	void Log(const std::string& a_key, std::format_string<Args...> a_fmt, Args&&... a_args)
	{
		if (!Settings::GetSingleton()->debugLog || g_lines >= 300) {
			return;
		}
		const auto now = std::chrono::steady_clock::now();
		auto it = g_last.find(a_key);
		if (it != g_last.end() && now - it->second < std::chrono::seconds(5)) {
			return;
		}
		g_last[a_key] = now;
		++g_lines;
		logger::info("[diag:{}] {}", a_key, std::format(a_fmt, std::forward<Args>(a_args)...));
	}
}

namespace
{
	// ---- BSGraphics 頂點描述（Skyrim SE/AE 的 64-bit vertexDesc） ----
	constexpr std::uint32_t VA_POSITION = 0;
	constexpr std::uint32_t VA_TEXCOORD0 = 1;
	constexpr std::uint32_t VA_NORMAL = 3;

	constexpr std::uint64_t VF_UV = 1ull << 1;
	constexpr std::uint64_t VF_NORMAL = 1ull << 3;
	constexpr std::uint64_t VF_FULLPREC = 1ull << 10;

	constexpr std::uint32_t kDynamicStride = 16;  // dynamicData 每個頂點：float4（xyz + bitangent.x）

	struct alignas(16) DrawConstants
	{
		XMFLOAT4X4 worldViewProj;
		XMFLOAT4X4 world;
		XMFLOAT4   tint;
		XMFLOAT4   params;
		XMFLOAT4   lightDir;
	};

	struct alignas(16) CompositeConstants
	{
		XMFLOAT4 background;
		XMFLOAT4 border;
		XMFLOAT4 params;
	};

	// ---- Present hook ----
	using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
	PresentFn g_originalPresent = nullptr;

	HRESULT STDMETHODCALLTYPE HookedPresent(IDXGISwapChain* a_swapChain, UINT a_syncInterval, UINT a_flags)
	{
		static bool first = true;
		if (first) {
			first = false;
			logger::info("First Present call received (swapchain {:p})", static_cast<void*>(a_swapChain));
		}
		if ((a_flags & DXGI_PRESENT_TEST) == 0) {
			PortraitRenderer::GetSingleton()->OnPresent(a_swapChain);
		}
		return g_originalPresent(a_swapChain, a_syncInterval, a_flags);
	}

	// ---- 小工具 ----
	bool Compile(const char* a_src, const char* a_entry, const char* a_target, ComPtr<ID3DBlob>& a_out)
	{
		ComPtr<ID3DBlob> errors;
		const HRESULT hr = ::D3DCompile(a_src, std::strlen(a_src), nullptr, nullptr, nullptr, a_entry, a_target,
			D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, a_out.ReleaseAndGetAddressOf(), errors.GetAddressOf());
		if (FAILED(hr)) {
			logger::error("Shader {} compile failed: {}", a_entry,
				errors ? static_cast<const char*>(errors->GetBufferPointer()) : "unknown");
			return false;
		}
		return true;
	}

	// BSGraphics::Texture 在部分 CommonLib 版本只有前置宣告，因此直接依其記憶體配置讀取：
	//   +0x00 ID3D11Texture2D*  texture
	//   +0x08 std::uint64_t     unk08
	//   +0x10 ID3D11ShaderResourceView* resourceView
	ID3D11ShaderResourceView* GetSRV(RE::NiSourceTexture* a_tex)
	{
		if (!a_tex || !a_tex->rendererTexture) {
			return nullptr;
		}
		auto raw = reinterpret_cast<void* const*>(a_tex->rendererTexture);
		return static_cast<ID3D11ShaderResourceView*>(raw[2]);
	}

	// ---- 跨 CommonLib 版本取得渲染器資料 ----
	// 新版：renderer->GetRuntimeData()；舊版：renderer->data 或 Renderer::GetRendererData()
	template <class R>
	auto* GetRendererData(R* a_renderer)
	{
		if constexpr (requires { a_renderer->GetRuntimeData(); }) {
			return &a_renderer->GetRuntimeData();
		} else if constexpr (requires { a_renderer->data; }) {
			return &a_renderer->data;
		} else {
			return R::GetRendererData();
		}
	}

	template <class D>
	void* GetDevicePtr(D* a_data)
	{
		if constexpr (requires { a_data->forwarder; }) {
			return reinterpret_cast<void*>(a_data->forwarder);
		} else {
			return reinterpret_cast<void*>(a_data->device);
		}
	}

	// NiTransform（行向量 v' = R·v·s + t）→ DirectXMath 列向量矩陣
	XMFLOAT4X4 ToMatrix(const RE::NiTransform& a_t)
	{
		const auto& r = a_t.rotate.entry;
		const float s = a_t.scale;
		return XMFLOAT4X4(
			r[0][0] * s, r[1][0] * s, r[2][0] * s, 0.0f,
			r[0][1] * s, r[1][1] * s, r[2][1] * s, 0.0f,
			r[0][2] * s, r[1][2] * s, r[2][2] * s, 0.0f,
			a_t.translate.x, a_t.translate.y, a_t.translate.z, 1.0f);
	}

	void Mix(std::uint64_t& a_hash, std::uint64_t a_value)
	{
		a_hash ^= a_value;
		a_hash *= 1099511628211ull;
	}

	void MixPtr(std::uint64_t& a_hash, const void* a_ptr) { Mix(a_hash, reinterpret_cast<std::uintptr_t>(a_ptr)); }
	void MixFloat(std::uint64_t& a_hash, float a_value) { Mix(a_hash, std::bit_cast<std::uint32_t>(a_value)); }
}

// ===========================================================================
// 初始化
// ===========================================================================
bool PortraitRenderer::Install()
{
	auto renderer = RE::BSGraphics::Renderer::GetSingleton();
	if (!renderer) {
		logger::error("BSGraphics::Renderer not available");
		return false;
	}

	auto data = GetRendererData(renderer);
	if (!data) {
		logger::error("Renderer data not available");
		return false;
	}
	device_ = static_cast<ID3D11Device*>(GetDevicePtr(data));
	context_ = reinterpret_cast<ID3D11DeviceContext*>(data->context);
	swapChain_ = reinterpret_cast<IDXGISwapChain*>(data->renderWindows[0].swapChain);

	if (!device_ || !context_ || !swapChain_) {
		logger::error("D3D11 device/context/swapchain missing");
		return false;
	}

	DXGI_SWAP_CHAIN_DESC scDesc{};
	if (SUCCEEDED(swapChain_->GetDesc(&scDesc))) {
		window_ = scDesc.OutputWindow;
		logger::info("Swapchain {:p}: {}x{} format {} buffers {} windowed {}",
			static_cast<void*>(swapChain_), scDesc.BufferDesc.Width, scDesc.BufferDesc.Height,
			static_cast<int>(scDesc.BufferDesc.Format), scDesc.BufferCount, scDesc.Windowed);
	}

	if (!CreateResources()) {
		return false;
	}
	return HookPresent();
}

bool PortraitRenderer::CreateResources()
{
	const auto settings = Settings::GetSingleton();

	// --- 著色器 ---
	ComPtr<ID3DBlob> blob;
	if (!Compile(kPortraitHLSL, "VSMain", "vs_5_0", portraitVSBlob_) ||
		FAILED(device_->CreateVertexShader(portraitVSBlob_->GetBufferPointer(), portraitVSBlob_->GetBufferSize(), nullptr, portraitVS_.GetAddressOf()))) {
		return false;
	}
	if (!Compile(kPortraitHLSL, "PSMain", "ps_5_0", blob) ||
		FAILED(device_->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, portraitPS_.GetAddressOf()))) {
		return false;
	}
	if (!Compile(kCompositeHLSL, "VSQuad", "vs_5_0", blob) ||
		FAILED(device_->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, quadVS_.GetAddressOf()))) {
		return false;
	}
	if (!Compile(kCompositeHLSL, "PSComposite", "ps_5_0", blob) ||
		FAILED(device_->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, compositePS_.GetAddressOf()))) {
		return false;
	}

	// --- 常數緩衝區 ---
	D3D11_BUFFER_DESC cbDesc{};
	cbDesc.Usage = D3D11_USAGE_DYNAMIC;
	cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	cbDesc.ByteWidth = sizeof(DrawConstants);
	if (FAILED(device_->CreateBuffer(&cbDesc, nullptr, drawCB_.GetAddressOf()))) {
		return false;
	}
	cbDesc.ByteWidth = sizeof(CompositeConstants);
	if (FAILED(device_->CreateBuffer(&cbDesc, nullptr, compositeCB_.GetAddressOf()))) {
		return false;
	}

	if (!CreateTargets(settings->renderSize)) {
		return false;
	}

	// --- 1x1 白色貼圖（缺貼圖時的後備） ---
	{
		const std::uint32_t white = 0xFFFFFFFF;
		D3D11_TEXTURE2D_DESC wd{};
		wd.Width = wd.Height = wd.MipLevels = wd.ArraySize = 1;
		wd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		wd.SampleDesc.Count = 1;
		wd.Usage = D3D11_USAGE_IMMUTABLE;
		wd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		D3D11_SUBRESOURCE_DATA init{ &white, 4, 4 };
		ComPtr<ID3D11Texture2D> tex;
		if (FAILED(device_->CreateTexture2D(&wd, &init, tex.GetAddressOf())) ||
			FAILED(device_->CreateShaderResourceView(tex.Get(), nullptr, whiteSRV_.GetAddressOf()))) {
			return false;
		}
	}

	// --- 固定狀態物件 ---
	D3D11_SAMPLER_DESC sd{};
	sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
	sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
	sd.MaxLOD = D3D11_FLOAT32_MAX;
	device_->CreateSamplerState(&sd, wrapSampler_.GetAddressOf());
	sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	device_->CreateSamplerState(&sd, clampSampler_.GetAddressOf());

	D3D11_RASTERIZER_DESC rd{};
	rd.FillMode = D3D11_FILL_SOLID;
	rd.CullMode = D3D11_CULL_NONE;  // 頭髮等雙面網格；正反面在 PS 用 SV_IsFrontFace 處理
	rd.DepthClipEnable = TRUE;
	device_->CreateRasterizerState(&rd, noCullRS_.GetAddressOf());

	D3D11_DEPTH_STENCIL_DESC dd{};
	dd.DepthEnable = TRUE;
	dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
	dd.DepthFunc = D3D11_COMPARISON_LESS;
	device_->CreateDepthStencilState(&dd, depthOnDSS_.GetAddressOf());
	dd.DepthEnable = FALSE;
	dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
	device_->CreateDepthStencilState(&dd, depthOffDSS_.GetAddressOf());

	D3D11_BLEND_DESC bd{};
	bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
	device_->CreateBlendState(&bd, opaqueBS_.GetAddressOf());
	bd.RenderTarget[0].BlendEnable = TRUE;
	bd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
	bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
	bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
	bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
	bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
	bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
	device_->CreateBlendState(&bd, alphaBS_.GetAddressOf());

	return wrapSampler_ && clampSampler_ && noCullRS_ && depthOnDSS_ && depthOffDSS_ && opaqueBS_ && alphaBS_;
}

// 離屏 RT（顏色 + 深度），只有 size² 大小；在選單中修改渲染解析度時會重建
bool PortraitRenderer::CreateTargets(int a_size)
{
	colorSRV_.Reset();
	colorRTV_.Reset();
	colorTex_.Reset();
	depthDSV_.Reset();
	depthTex_.Reset();

	const UINT           size = static_cast<UINT>(a_size);
	D3D11_TEXTURE2D_DESC td{};
	td.Width = td.Height = size;
	td.MipLevels = td.ArraySize = 1;
	td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_DEFAULT;
	td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
	if (FAILED(device_->CreateTexture2D(&td, nullptr, colorTex_.GetAddressOf())) ||
		FAILED(device_->CreateRenderTargetView(colorTex_.Get(), nullptr, colorRTV_.GetAddressOf())) ||
		FAILED(device_->CreateShaderResourceView(colorTex_.Get(), nullptr, colorSRV_.GetAddressOf()))) {
		return false;
	}
	td.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
	td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
	if (FAILED(device_->CreateTexture2D(&td, nullptr, depthTex_.GetAddressOf())) ||
		FAILED(device_->CreateDepthStencilView(depthTex_.Get(), nullptr, depthDSV_.GetAddressOf()))) {
		return false;
	}

	currentRenderSize_ = a_size;
	hasContent_ = false;
	return true;
}

bool PortraitRenderer::HookPresent()
{
	auto vtable = *reinterpret_cast<std::uintptr_t**>(swapChain_);
	constexpr std::size_t kPresentIndex = 8;

	DWORD oldProtect{};
	if (!::VirtualProtect(&vtable[kPresentIndex], sizeof(std::uintptr_t), PAGE_EXECUTE_READWRITE, &oldProtect)) {
		logger::error("VirtualProtect failed on swapchain vtable");
		return false;
	}
	g_originalPresent = reinterpret_cast<PresentFn>(vtable[kPresentIndex]);
	vtable[kPresentIndex] = reinterpret_cast<std::uintptr_t>(&HookedPresent);
	::VirtualProtect(&vtable[kPresentIndex], sizeof(std::uintptr_t), oldProtect, &oldProtect);

	logger::info("Present hooked");
	return true;
}

ID3D11InputLayout* PortraitRenderer::GetLayout(bool a_dynamic, const VertexFormat& a_fmt)
{
	const bool          fullPrec = a_fmt.Has(VF_FULLPREC);
	const std::uint32_t posOff = a_fmt.Offset(VA_POSITION);
	const std::uint32_t uvOff = a_fmt.Offset(VA_TEXCOORD0);
	const std::uint32_t nrmOff = a_fmt.Offset(VA_NORMAL);

	const std::uint64_t key = (static_cast<std::uint64_t>(a_dynamic) << 40) | (static_cast<std::uint64_t>(fullPrec) << 32) |
	                          (posOff << 16) | (uvOff << 8) | nrmOff;

	if (auto it = layouts_.find(key); it != layouts_.end()) {
		return it->second.Get();
	}

	// 動態網格：slot0 = 我們上傳的 float4 位置；靜態網格：位置直接取遊戲的 VB（slot1）
	D3D11_INPUT_ELEMENT_DESC elems[3]{};
	elems[0] = { "POSITION", 0,
		a_dynamic ? DXGI_FORMAT_R32G32B32A32_FLOAT : (fullPrec ? DXGI_FORMAT_R32G32B32_FLOAT : DXGI_FORMAT_R16G16B16A16_FLOAT),
		a_dynamic ? 0u : 1u, a_dynamic ? 0u : posOff, D3D11_INPUT_PER_VERTEX_DATA, 0 };
	elems[1] = { "TEXCOORD", 0, DXGI_FORMAT_R16G16_FLOAT, 1, uvOff, D3D11_INPUT_PER_VERTEX_DATA, 0 };
	elems[2] = { "NORMAL", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 1, nrmOff, D3D11_INPUT_PER_VERTEX_DATA, 0 };

	ComPtr<ID3D11InputLayout> layout;
	if (FAILED(device_->CreateInputLayout(elems, 3, portraitVSBlob_->GetBufferPointer(), portraitVSBlob_->GetBufferSize(), layout.GetAddressOf()))) {
		logger::warn("CreateInputLayout failed (dyn={}, full={})", a_dynamic, fullPrec);
		return nullptr;
	}
	auto* raw = layout.Get();
	layouts_.emplace(key, std::move(layout));
	return raw;
}

// ===========================================================================
// 每幀
// ===========================================================================
void PortraitRenderer::HandleToggleKey()
{
	const auto settings = Settings::GetSingleton();
	const int  key = settings->toggleKey;
	if (key <= 0 || capturingHotkey_) {
		keyWasDown_ = true;  // 擷取結束後需先放開按鍵才會再觸發
		return;
	}

	const bool down = (::GetAsyncKeyState(key) & 0x8000) != 0;
	if (down && !keyWasDown_ && ::GetForegroundWindow() == window_) {
		const bool ctrl = (::GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
		const bool shift = (::GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
		const bool alt = (::GetAsyncKeyState(VK_MENU) & 0x8000) != 0;

		// 副按鍵必須完全符合：設為 Ctrl+V 時，單按 V 或 Ctrl+Shift+V 都不會觸發
		bool match = false;
		switch (settings->toggleModifier) {
		case Settings::Modifier::kNone:  match = !ctrl && !shift && !alt; break;
		case Settings::Modifier::kCtrl:  match = ctrl && !shift && !alt; break;
		case Settings::Modifier::kShift: match = !ctrl && shift && !alt; break;
		case Settings::Modifier::kAlt:   match = !ctrl && !shift && alt; break;
		}
		if (match) {
			visible_ = !visible_;
		}
	}
	keyWasDown_ = down;
}

bool PortraitRenderer::ShouldShow()
{
	auto ui = RE::UI::GetSingleton();
	auto player = RE::PlayerCharacter::GetSingleton();
	if (!ui || !player || !player->Is3DLoaded()) {
		hideReason_ = "player 3D not loaded";
		return false;
	}

	static const RE::BSFixedString loadingMenu{ RE::LoadingMenu::MENU_NAME };
	static const RE::BSFixedString mainMenu{ RE::MainMenu::MENU_NAME };
	static const RE::BSFixedString hudMenu{ RE::HUDMenu::MENU_NAME };

	if (ui->IsMenuOpen(loadingMenu) || ui->IsMenuOpen(mainMenu)) {
		hideReason_ = "loading/main menu open";
		return false;
	}
	// 設定選單開啟中：強制顯示以便即時預覽
	if (std::chrono::steady_clock::now() < menuActiveUntil_) {
		return true;
	}
	if (!ui->IsMenuOpen(hudMenu)) {
		hideReason_ = "HUD menu not open";
		return false;
	}
	if (Settings::GetSingleton()->hideWhenPaused && ui->GameIsPaused()) {
		hideReason_ = "game paused";
		return false;
	}
	return true;
}

void PortraitRenderer::OnPresent(IDXGISwapChain* a_swapChain)
{
	if (a_swapChain != swapChain_) {
		Diag::Log("swapchain", "Present on a different swapchain {:p} (ours {:p}) - skipped",
			static_cast<void*>(a_swapChain), static_cast<void*>(swapChain_));
		return;
	}

	const auto settings = Settings::GetSingleton();
	if (!settings->enabled) {
		Diag::Log("state", "disabled in settings");
		return;
	}

	HandleToggleKey();
	const bool previewing = std::chrono::steady_clock::now() < menuActiveUntil_;
	if (!visible_ && !previewing) {
		Diag::Log("state", "hidden by hotkey (press the toggle hotkey to show)");
		return;
	}
	if (!ShouldShow()) {
		Diag::Log("state", "not shown: {}", hideReason_);
		return;
	}
	Diag::Log("state", "showing (previewing={}, hasContent={})", previewing, hasContent_);

	D3D11StateBackup backup(context_);

	// 在選單裡改了渲染解析度 → 重建 RT
	if (settings->renderSize != currentRenderSize_ && !CreateTargets(settings->renderSize)) {
		return;
	}

	// 設定改變（取景、光照、裝備顯示…）→ 立即重繪，不等更新間隔
	const bool settingsChanged = settings->revision != lastRevision_;
	lastRevision_ = settings->revision;

	// 1) 低頻率更新：預設最多 15 次/秒，且資料沒變時不重繪
	const auto now = std::chrono::steady_clock::now();
	const auto interval = std::chrono::duration<float>(1.0f / settings->updateFps);
	if (settingsChanged || now - lastUpdate_ >= interval) {
		lastUpdate_ = now;

		bool changed = false;
		if (Collect(changed)) {
			if (!framingValid_) {
				UpdateFraming();
			}
			if (framingValid_ && (changed || settingsChanged || !hasContent_ || !settings->skipUnchanged)) {
				RenderPortrait();
				hasContent_ = true;
			}
		}
	}

	// 2) 每幀：只做一次極小的貼圖合成（4 個頂點）
	if (hasContent_) {
		Composite(a_swapChain);
	}
}

// ===========================================================================
// 收集主角網格：臉部（含表情）＋身上裝備
// ===========================================================================
namespace
{
	bool EqualsNoCase(const char* a_lhs, const std::string& a_rhs)
	{
		return a_lhs && ::_stricmp(a_lhs, a_rhs.c_str()) == 0;
	}
}

// 戴假髮時，找出「角色原本的頭髮」對應的網格名稱。
// 臉部節點下每個網格都以頭部零件的 editorID 命名（遊戲為了 FaceGen 會保留這個字串）。
void PortraitRenderer::GatherHiddenHair(RE::PlayerCharacter* a_player)
{
	hiddenHairNames_.clear();

	const auto settings = Settings::GetSingleton();
	if (!settings->hideHairWithWig || settings->wigSlotMask == 0) {
		return;
	}

	// 任一個「假髮欄位」有穿東西 → 視為戴假髮
	bool wigWorn = false;
	for (std::uint32_t bit = 0; bit < 32 && !wigWorn; ++bit) {
		if (settings->wigSlotMask & (1u << bit)) {
			const auto slot = static_cast<RE::BGSBipedObjectForm::BipedObjectSlot>(1u << bit);
			wigWorn = a_player->GetWornArmor(slot) != nullptr;
		}
	}
	if (!wigWorn) {
		return;
	}

	auto npc = a_player->GetActorBase();
	auto hair = npc ? npc->GetCurrentHeadPartByType(RE::BGSHeadPart::HeadPartType::kHair) : nullptr;
	if (!hair) {
		return;
	}

	auto addPart = [&](RE::BGSHeadPart* a_part) {
		if (a_part && !a_part->formEditorID.empty()) {
			hiddenHairNames_.emplace_back(a_part->formEditorID.c_str());
		}
	};
	addPart(hair);
	for (auto extra : hair->extraParts) {  // 髮際線等附屬零件一起隱藏
		addPart(extra);
	}
}

bool PortraitRenderer::Collect(bool& a_changed)
{
	items_.clear();
	faceSource_ = nullptr;
	faceSourceVerts_ = 0;
	stats_ = {};
	++tick_;

	auto player = RE::PlayerCharacter::GetSingleton();
	auto root = player ? player->Get3D1(false) : nullptr;  // 一律取第三人稱模型，第一人稱時也有臉與裝備
	auto rootNode = root ? root->AsNode() : nullptr;
	if (!rootNode) {
		Diag::Log("collect", "no third-person root node");
		return false;
	}

	GatherHiddenHair(player);

	std::uint64_t signature = 1469598103934665603ull;
	bool          dataChanged = false;

	// 根節點本身不檢查隱藏旗標：第一人稱時整個第三人稱模型會被隱藏，但我們仍要畫
	for (auto& child : rootNode->GetChildren()) {
		Visit(child.get(), false, signature, dataChanged);
	}

	// 清掉這次沒出現的動態快取（換頭盔、換髮型、RaceMenu 等）
	for (auto it = dynCache_.begin(); it != dynCache_.end();) {
		it = (it->second.lastSeenTick != tick_) ? dynCache_.erase(it) : std::next(it);
	}

	const bool setChanged = signature != lastSignature_;
	lastSignature_ = signature;
	if (setChanged) {
		framingValid_ = false;
	}

	a_changed = setChanged || dataChanged;

	Diag::Log("collect",
		"faceNode={} geoms={} withBuffers={} items={} dynamic={} faceVerts={} | skipped: noSkin={} notTriShape={} noBuffers={} format={} noShader={} dynData={} layout={} | hiddenHair={}",
		stats_.faceNodeFound, stats_.geometries, stats_.withBuffers, items_.size(), stats_.dynamic, faceSourceVerts_,
		stats_.noSkin, stats_.notTriShape, stats_.noBuffers, stats_.badFormat, stats_.noShader, stats_.badDynData,
		stats_.noLayout, hiddenHairNames_.size());
	if (stats_.badDynData > 0) {
		Diag::Log("dyndata", "dynamic data rejected: dataSize={} vertexCount={} expected={} ptr={}",
			stats_.lastDataSize, stats_.lastVertexCount, stats_.lastVertexCount * 16, stats_.lastDataPtr);
	}
	if (stats_.badFormat > 0) {
		Diag::Log("format", "vertex format rejected: desc=0x{:016X}", stats_.lastBadDesc);
	}

	return !items_.empty() && faceSource_ != nullptr;
}

void PortraitRenderer::Visit(RE::NiAVObject* a_obj, bool a_inFace, std::uint64_t& a_signature, bool& a_dataChanged)
{
	if (!a_obj || a_obj->GetFlags().any(RE::NiAVObject::Flag::kHidden)) {
		return;  // 被隱藏的節點（例如頭盔蓋住的頭髮）整棵子樹略過
	}

	if (auto geom = a_obj->AsGeometry()) {
		AddGeometry(geom, a_inFace, a_signature, a_dataChanged);
		return;
	}

	auto node = a_obj->AsNode();
	if (!node) {
		return;
	}

	static const RE::BSFixedString faceNodeName{ "BSFaceGenNiNodeSkinned" };
	const bool inFace = a_inFace || node->name == faceNodeName;
	if (!a_inFace && inFace) {
		stats_.faceNodeFound = true;
	}

	// 不顯示裝備時：臉部節點以外只往下找子節點（臉部節點不一定是根的直接子節點），不畫任何網格
	if (!inFace && !Settings::GetSingleton()->showEquipment) {
		for (auto& child : node->GetChildren()) {
			if (auto childNode = child ? child->AsNode() : nullptr) {
				Visit(childNode, false, a_signature, a_dataChanged);
			}
		}
		return;
	}

	for (auto& child : node->GetChildren()) {
		Visit(child.get(), inFace, a_signature, a_dataChanged);
	}
}

void PortraitRenderer::AddGeometry(RE::BSGeometry* a_geom, bool a_inFace, std::uint64_t& a_signature, bool& a_dataChanged)
{
	if (!a_geom) {
		return;
	}
	++stats_.geometries;

	auto& geomData = a_geom->GetGeometryRuntimeData();

	if (a_inFace) {
		// 戴假髮 → 跳過原本的頭髮
		for (const auto& name : hiddenHairNames_) {
			if (EqualsNoCase(a_geom->name.c_str(), name)) {
				return;
			}
		}
	} else {
		if (!Settings::GetSingleton()->showEquipment) {
			return;
		}
		// 裝備/身體：只畫有蒙皮的網格。它們的頂點存放在綁定姿勢的模型空間，可以和頭部直接對齊。
		// 沒有蒙皮的物件（背上的武器、箭袋等）掛在動畫骨骼上，位置無法在綁定姿勢下還原，略過。
		if (!geomData.skinInstance) {
			++stats_.noSkin;
			return;
		}
	}

	auto triShape = netimmerse_cast<RE::BSTriShape*>(a_geom);
	if (!triShape) {
		++stats_.notTriShape;
		return;
	}

	// --- 取得 GPU 緩衝區 ---
	// 沒有蒙皮的網格：緩衝區在 BSGeometry::rendererData。
	// 有蒙皮的網格（臉、身體、裝備）：rendererData 為空，緩衝區放在 NiSkinPartition 的每個分區裡，
	// 各分區有自己的索引緩衝區，頂點緩衝區則共用整個網格的頂點。
	struct BufferRange
	{
		ID3D11Buffer* vb;
		ID3D11Buffer* ib;
		std::uint32_t indexCount;
	};
	std::array<BufferRange, 32> ranges{};
	std::size_t                 rangeCount = 0;

	VertexFormat fmt;
	static_assert(sizeof(geomData.vertexDesc) == sizeof(std::uint64_t));
	std::memcpy(&fmt.raw, &geomData.vertexDesc, sizeof(std::uint64_t));

	auto&         triData = triShape->GetTrishapeRuntimeData();
	std::uint32_t vertexCount = triData.vertexCount;

	if (auto rendererData = geomData.rendererData; rendererData && rendererData->vertexBuffer && rendererData->indexBuffer) {
		ranges[rangeCount++] = {
			reinterpret_cast<ID3D11Buffer*>(rendererData->vertexBuffer),
			reinterpret_cast<ID3D11Buffer*>(rendererData->indexBuffer),
			static_cast<std::uint32_t>(triData.triangleCount) * 3
		};
	} else if (geomData.skinInstance && geomData.skinInstance->skinPartition) {
		auto skinPartition = geomData.skinInstance->skinPartition.get();
		auto partitions = skinPartition->partitions.data();
		const std::uint32_t count = std::min<std::uint32_t>(skinPartition->numPartitions, static_cast<std::uint32_t>(ranges.size()));
		for (std::uint32_t i = 0; partitions && i < count; ++i) {
			const auto& part = partitions[i];
			auto        buff = part.buffData;
			if (!buff || !buff->vertexBuffer || !buff->indexBuffer || part.triangles == 0) {
				continue;
			}
			if (rangeCount == 0) {
				std::uint64_t desc = 0;
				std::memcpy(&desc, &buff->vertexDesc, sizeof(desc));
				if (desc != 0) {
					fmt.raw = desc;  // 分區的頂點格式才是實際 GPU 緩衝區的格式
				}
			}
			ranges[rangeCount++] = {
				reinterpret_cast<ID3D11Buffer*>(buff->vertexBuffer),
				reinterpret_cast<ID3D11Buffer*>(buff->indexBuffer),
				static_cast<std::uint32_t>(part.triangles) * 3
			};
		}
		if (vertexCount == 0) {
			vertexCount = skinPartition->vertexCount;
		}
	}

	if (rangeCount == 0) {
		++stats_.noBuffers;
		return;
	}
	++stats_.withBuffers;

	if (!fmt.Has(VF_UV) || !fmt.Has(VF_NORMAL) || fmt.Stride() == 0) {
		++stats_.badFormat;
		stats_.lastBadDesc = fmt.raw;
		return;
	}
	if (vertexCount == 0) {
		return;
	}

	// --- 材質 ---
	auto shaderProp = netimmerse_cast<RE::BSLightingShaderProperty*>(geomData.properties[RE::BSGeometry::States::kEffect].get());
	if (!shaderProp || !shaderProp->material) {
		++stats_.noShader;
		return;
	}
	auto material = static_cast<RE::BSLightingShaderMaterialBase*>(shaderProp->material);

	DrawItem item;
	item.stride = fmt.Stride();
	item.diffuse = GetSRV(material->diffuseTexture.get());
	// 有蒙皮的網格在遊戲中忽略自身節點變換（由骨骼決定位置），綁定姿勢下直接使用模型空間座標
	if (geomData.skinInstance) {
		XMStoreFloat4x4(&item.world, XMMatrixIdentity());
	} else {
		item.world = ToMatrix(a_geom->local);
	}

	switch (material->GetFeature()) {
	case RE::BSShaderMaterial::Feature::kFaceGen:
		{
			auto fg = static_cast<RE::BSLightingShaderMaterialFacegen*>(material);
			item.tintTex = GetSRV(fg->tintTexture.get());
		}
		break;
	case RE::BSShaderMaterial::Feature::kFaceGenRGBTint:
		{
			auto c = static_cast<RE::BSLightingShaderMaterialFacegenTint*>(material)->tintColor;
			item.tint[0] = c.red, item.tint[1] = c.green, item.tint[2] = c.blue;
		}
		break;
	case RE::BSShaderMaterial::Feature::kHairTint:
		{
			auto c = static_cast<RE::BSLightingShaderMaterialHairTint*>(material)->tintColor;
			item.tint[0] = c.red, item.tint[1] = c.green, item.tint[2] = c.blue;
		}
		break;
	default:
		break;
	}

	if (auto alphaProp = netimmerse_cast<RE::NiAlphaProperty*>(geomData.properties[RE::BSGeometry::States::kProperty].get())) {
		if (alphaProp->GetAlphaTesting()) {
			item.alphaThreshold = alphaProp->alphaThreshold / 255.0f;
		} else if (alphaProp->GetAlphaBlending()) {
			item.alphaThreshold = 0.35f;  // 以 alpha test 近似半透明（頭髮/睫毛），省去排序
		}
	}

	// --- 動態網格（臉部 morph / 表情）：複製 CPU 位置資料，變了才上傳 ---
	const bool dynamic = netimmerse_cast<RE::BSDynamicTriShape*>(a_geom) != nullptr;
	if (dynamic) {
		auto  dyn = static_cast<RE::BSDynamicTriShape*>(a_geom);
		auto& dynData = dyn->GetDynamicTrishapeRuntimeData();
		const std::uint32_t bytes = vertexCount * kDynamicStride;

		auto& cache = dynCache_[a_geom];
		cache.lastSeenTick = tick_;
		cache.cpuCopy.resize(bytes);
		{
			RE::BSSpinLockGuard guard(dynData.lock);
			if (!dynData.dynamicData || dynData.dataSize < bytes) {
				++stats_.badDynData;
				stats_.lastDataSize = dynData.dataSize;
				stats_.lastVertexCount = vertexCount;
				stats_.lastDataPtr = dynData.dynamicData;
				return;
			}
			++stats_.dynamic;
			std::memcpy(cache.cpuCopy.data(), dynData.dynamicData, bytes);
		}

		if (!cache.buffer || cache.capacity < bytes) {
			D3D11_BUFFER_DESC bd{};
			bd.ByteWidth = bytes;
			bd.Usage = D3D11_USAGE_DYNAMIC;
			bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
			bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
			cache.buffer.Reset();
			if (FAILED(device_->CreateBuffer(&bd, nullptr, cache.buffer.GetAddressOf()))) {
				return;
			}
			cache.capacity = bytes;
			cache.lastUploaded.clear();
		}

		if (cache.lastUploaded != cache.cpuCopy) {  // ~幾十 KB 的 memcmp，微秒等級
			D3D11_MAPPED_SUBRESOURCE mapped{};
			if (SUCCEEDED(context_->Map(cache.buffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
				std::memcpy(mapped.pData, cache.cpuCopy.data(), bytes);
				context_->Unmap(cache.buffer.Get(), 0);
				cache.lastUploaded = cache.cpuCopy;
				a_dataChanged = true;
			}
		}

		item.positionVB = cache.buffer.Get();

		// 頂點最多的動態網格 = 頭部本體，用來取景
		if (vertexCount > faceSourceVerts_) {
			faceSourceVerts_ = vertexCount;
			faceSource_ = &cache;
			faceSourceWorld_ = item.world;
		}
	}

	item.layout = GetLayout(dynamic, fmt);
	if (!item.layout) {
		++stats_.noLayout;
		return;
	}

	MixPtr(a_signature, a_geom);
	Mix(a_signature, rangeCount);
	MixPtr(a_signature, item.diffuse);
	MixPtr(a_signature, item.tintTex);
	MixFloat(a_signature, item.tint[0]);
	MixFloat(a_signature, item.tint[1]);
	MixFloat(a_signature, item.tint[2]);

	// 每個分區各畫一次（共用材質、位置緩衝區與世界矩陣）
	for (std::size_t i = 0; i < rangeCount; ++i) {
		DrawItem part = item;
		part.staticVB = ranges[i].vb;
		part.indexBuffer = ranges[i].ib;
		part.indexCount = ranges[i].indexCount;
		items_.push_back(part);
	}
}

void PortraitRenderer::UpdateFraming()
{
	if (!faceSource_ || faceSource_->cpuCopy.empty()) {
		Diag::Log("framing", "no face mesh data for framing");
		return;
	}

	const auto  world = XMLoadFloat4x4(&faceSourceWorld_);
	const auto* data = reinterpret_cast<const float*>(faceSource_->cpuCopy.data());
	const auto  count = faceSource_->cpuCopy.size() / kDynamicStride;

	XMVECTOR vmin = XMVectorReplicate(FLT_MAX);
	XMVECTOR vmax = XMVectorReplicate(-FLT_MAX);
	for (std::size_t i = 0; i < count; ++i) {
		const XMVECTOR p = XMVector3Transform(XMVectorSet(data[i * 4], data[i * 4 + 1], data[i * 4 + 2], 1.0f), world);
		vmin = XMVectorMin(vmin, p);
		vmax = XMVectorMax(vmax, p);
	}

	XMStoreFloat3(&headCenter_, XMVectorScale(XMVectorAdd(vmin, vmax), 0.5f));
	XMFLOAT3 ext;
	XMStoreFloat3(&ext, XMVectorSubtract(vmax, vmin));
	headHeight_ = std::max({ ext.z, ext.x, 1.0f });
	framingValid_ = true;
	Diag::Log("framing", "head center=({:.1f},{:.1f},{:.1f}) extent=({:.1f},{:.1f},{:.1f})",
		headCenter_.x, headCenter_.y, headCenter_.z, ext.x, ext.y, ext.z);
}

// ===========================================================================
// 離屏渲染頭像
// ===========================================================================
void PortraitRenderer::RenderPortrait()
{
	const auto settings = Settings::GetSingleton();
	const float size = static_cast<float>(settings->renderSize);

	// --- 相機：Skyrim 為 Z-up，角色面向 +Y；相機放在臉前方看向頭部中心 ---
	const float fov = XMConvertToRadians(settings->fovDeg);
	const float dist = (headHeight_ * 0.62f) / std::tan(fov * 0.5f) / settings->zoom;
	const float yaw = XMConvertToRadians(settings->yawDeg);
	const float pitch = XMConvertToRadians(settings->pitchDeg);

	const XMVECTOR target = XMVectorSet(headCenter_.x, headCenter_.y, headCenter_.z + settings->verticalOffset * headHeight_, 1.0f);
	const XMVECTOR offset = XMVectorSet(
		std::sin(yaw) * std::cos(pitch) * dist,
		std::cos(yaw) * std::cos(pitch) * dist,
		std::sin(pitch) * dist, 0.0f);
	const XMVECTOR eye = XMVectorAdd(target, offset);

	const XMMATRIX view = XMMatrixLookAtRH(eye, target, XMVectorSet(0, 0, 1, 0));
	const XMMATRIX proj = XMMatrixPerspectiveFovRH(fov, 1.0f, dist * 0.25f, dist * 3.0f);
	const XMMATRIX viewProj = XMMatrixMultiply(view, proj);

	// 光源方向（相對於相機方位，讓光永遠從觀看者左上方打過來）
	const float lyaw = yaw + XMConvertToRadians(settings->lightYawDeg);
	const float lpitch = XMConvertToRadians(settings->lightPitchDeg);
	const XMFLOAT4 lightDir(
		-std::sin(lyaw) * std::cos(lpitch),
		-std::cos(lyaw) * std::cos(lpitch),
		-std::sin(lpitch), 0.0f);

	// --- 管線狀態 ---
	const float clear[4]{ 0.0f, 0.0f, 0.0f, 0.0f };
	context_->ClearRenderTargetView(colorRTV_.Get(), clear);
	context_->ClearDepthStencilView(depthDSV_.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);

	ID3D11RenderTargetView* rtv = colorRTV_.Get();
	context_->OMSetRenderTargets(1, &rtv, depthDSV_.Get());
	context_->OMSetBlendState(opaqueBS_.Get(), nullptr, 0xFFFFFFFF);
	context_->OMSetDepthStencilState(depthOnDSS_.Get(), 0);

	const D3D11_VIEWPORT vp{ 0.0f, 0.0f, size, size, 0.0f, 1.0f };
	context_->RSSetViewports(1, &vp);
	context_->RSSetState(noCullRS_.Get());

	context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	context_->VSSetShader(portraitVS_.Get(), nullptr, 0);
	context_->PSSetShader(portraitPS_.Get(), nullptr, 0);
	context_->GSSetShader(nullptr, nullptr, 0);
	context_->HSSetShader(nullptr, nullptr, 0);
	context_->DSSetShader(nullptr, nullptr, 0);

	ID3D11Buffer* cb = drawCB_.Get();
	context_->VSSetConstantBuffers(0, 1, &cb);
	context_->PSSetConstantBuffers(0, 1, &cb);
	ID3D11SamplerState* samp = wrapSampler_.Get();
	context_->PSSetSamplers(0, 1, &samp);

	Diag::Log("render", "rendering {} meshes into {}x{} target", items_.size(), settings->renderSize, settings->renderSize);

	for (const auto& item : items_) {
		const XMMATRIX world = XMLoadFloat4x4(&item.world);

		D3D11_MAPPED_SUBRESOURCE mapped{};
		if (FAILED(context_->Map(drawCB_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
			continue;
		}
		auto* c = static_cast<DrawConstants*>(mapped.pData);
		XMStoreFloat4x4(&c->worldViewProj, XMMatrixMultiply(world, viewProj));
		c->world = item.world;
		c->tint = XMFLOAT4(item.tint[0], item.tint[1], item.tint[2], 1.0f);
		c->params = XMFLOAT4(item.alphaThreshold, item.tintTex ? 1.0f : 0.0f, settings->ambient, settings->brightness);
		c->lightDir = lightDir;
		context_->Unmap(drawCB_.Get(), 0);

		ID3D11Buffer* vbs[2]{ item.positionVB, item.staticVB };
		UINT          strides[2]{ kDynamicStride, item.stride };
		UINT          offsets[2]{ 0, 0 };
		context_->IASetVertexBuffers(0, 2, vbs, strides, offsets);
		context_->IASetIndexBuffer(item.indexBuffer, DXGI_FORMAT_R16_UINT, 0);
		context_->IASetInputLayout(item.layout);

		ID3D11ShaderResourceView* srvs[2]{
			item.diffuse ? item.diffuse : whiteSRV_.Get(),
			item.tintTex ? item.tintTex : whiteSRV_.Get()
		};
		context_->PSSetShaderResources(0, 2, srvs);

		context_->DrawIndexed(item.indexCount, 0, 0);
	}

	// 解除綁定，避免 colorSRV_ 在合成時同時作為 RT
	ID3D11RenderTargetView* nullRTV = nullptr;
	context_->OMSetRenderTargets(1, &nullRTV, nullptr);
}

// ===========================================================================
// 合成到螢幕
// ===========================================================================
void PortraitRenderer::Composite(IDXGISwapChain* a_swapChain)
{
	const auto settings = Settings::GetSingleton();

	// 每幀取得並釋放後緩衝區參考，避免阻擋 ResizeBuffers（成本極低）
	ComPtr<ID3D11Texture2D> backBuffer;
	if (const HRESULT hr = a_swapChain->GetBuffer(0, IID_PPV_ARGS(backBuffer.GetAddressOf())); FAILED(hr)) {
		Diag::Log("composite", "GetBuffer failed hr=0x{:08X}", static_cast<std::uint32_t>(hr));
		return;
	}
	D3D11_TEXTURE2D_DESC bbDesc{};
	backBuffer->GetDesc(&bbDesc);

	ComPtr<ID3D11RenderTargetView> bbRTV;
	if (const HRESULT hr = device_->CreateRenderTargetView(backBuffer.Get(), nullptr, bbRTV.GetAddressOf()); FAILED(hr)) {
		// 後緩衝區可能是 TYPELESS 格式，改用明確的格式再試一次
		D3D11_RENDER_TARGET_VIEW_DESC rtvDesc{};
		rtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
		rtvDesc.Format = bbDesc.Format == DXGI_FORMAT_R10G10B10A2_TYPELESS ? DXGI_FORMAT_R10G10B10A2_UNORM :
		                 bbDesc.Format == DXGI_FORMAT_B8G8R8A8_TYPELESS   ? DXGI_FORMAT_B8G8R8A8_UNORM :
		                                                                   DXGI_FORMAT_R8G8B8A8_UNORM;
		if (const HRESULT hr2 = device_->CreateRenderTargetView(backBuffer.Get(), &rtvDesc, bbRTV.GetAddressOf()); FAILED(hr2)) {
			Diag::Log("composite", "CreateRenderTargetView failed hr=0x{:08X}/0x{:08X} format={}",
				static_cast<std::uint32_t>(hr), static_cast<std::uint32_t>(hr2), static_cast<int>(bbDesc.Format));
			return;
		}
	}

	const float scale = static_cast<float>(bbDesc.Height) / 1080.0f;
	Diag::Log("composite", "backbuffer {}x{} format={} -> drawing portrait at ({:.0f},{:.0f}) size {:.0f}",
		bbDesc.Width, bbDesc.Height, static_cast<int>(bbDesc.Format),
		settings->posX * bbDesc.Width, settings->posY * bbDesc.Height, std::round(settings->displaySize * scale));
	const float px = std::round(settings->displaySize * scale);
	const D3D11_VIEWPORT vp{
		std::round(settings->posX * bbDesc.Width),
		std::round(settings->posY * bbDesc.Height),
		px, px, 0.0f, 1.0f
	};

	D3D11_MAPPED_SUBRESOURCE mapped{};
	if (FAILED(context_->Map(compositeCB_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
		return;
	}
	auto* c = static_cast<CompositeConstants*>(mapped.pData);
	c->background = XMFLOAT4(settings->background);
	c->border = XMFLOAT4(settings->borderColor[0], settings->borderColor[1], settings->borderColor[2], settings->borderWidth);
	c->params = XMFLOAT4(settings->circular ? 1.0f : 0.0f, settings->opacity, 0.0f, 0.0f);
	context_->Unmap(compositeCB_.Get(), 0);

	ID3D11RenderTargetView* rtv = bbRTV.Get();
	context_->OMSetRenderTargets(1, &rtv, nullptr);
	context_->OMSetBlendState(alphaBS_.Get(), nullptr, 0xFFFFFFFF);
	context_->OMSetDepthStencilState(depthOffDSS_.Get(), 0);
	context_->RSSetViewports(1, &vp);
	context_->RSSetState(noCullRS_.Get());

	context_->IASetInputLayout(nullptr);
	context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
	ID3D11Buffer* nullVB[2]{};
	UINT          zero[2]{};
	context_->IASetVertexBuffers(0, 2, nullVB, zero, zero);

	context_->VSSetShader(quadVS_.Get(), nullptr, 0);
	context_->PSSetShader(compositePS_.Get(), nullptr, 0);
	context_->GSSetShader(nullptr, nullptr, 0);
	context_->HSSetShader(nullptr, nullptr, 0);
	context_->DSSetShader(nullptr, nullptr, 0);

	ID3D11Buffer* cb = compositeCB_.Get();
	context_->PSSetConstantBuffers(0, 1, &cb);
	ID3D11ShaderResourceView* srv = colorSRV_.Get();
	context_->PSSetShaderResources(0, 1, &srv);
	ID3D11SamplerState* samp = clampSampler_.Get();
	context_->PSSetSamplers(0, 1, &samp);

	context_->Draw(4, 0);

	ID3D11ShaderResourceView* nullSRV = nullptr;
	context_->PSSetShaderResources(0, 1, &nullSRV);
}
