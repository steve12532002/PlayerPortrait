#pragma once

// 核心想法（為什麼便宜）：
//  1. 不用遊戲的渲染管線再畫一次場景，而是直接重用遊戲已經在 GPU 上的頂點/索引緩衝區與貼圖，
//     只把「主角 BSFaceGenNiNode 底下的幾個網格」用一個極簡著色器畫進 256x256 的小 RT。
//  2. 表情（FaceGen morph）由遊戲在 CPU 端寫進 BSDynamicTriShape::dynamicData，
//     我們只複製這份位置資料（頭部約 1~2 千個頂點 × 16 bytes），而且只有在內容改變時才上傳。
//  3. 臉部與裝備都在綁定姿勢（bind pose）的模型空間繪製，不需要做蒙皮，不受頭部轉動影響，永遠是正臉。
//     Skyrim 的頭部零件與身體/盔甲網格都存放在同一個角色模型空間，因此可以直接疊在一起。
//  4. 更新頻率受上限控制（預設 15 FPS），資料沒變就整個跳過；每一幀只付出一次 4 頂點貼圖合成。
class PortraitRenderer
{
public:
	static PortraitRenderer* GetSingleton()
	{
		static PortraitRenderer r;
		return &r;
	}

	bool Install();
	void OnPresent(IDXGISwapChain* a_swapChain);

	// 由設定選單每幀呼叫：選單開啟時即使遊戲暫停也顯示頭像，方便即時預覽調整結果
	void NotifyMenuOpen() { menuActiveUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(300); }

	// 熱鍵擷取期間停用切換，避免按下新熱鍵的同時切換顯示
	void SetHotkeyCaptureActive(bool a_active) { capturingHotkey_ = a_active; }

private:
	struct VertexFormat
	{
		std::uint64_t raw{ 0 };

		std::uint32_t Stride() const { return static_cast<std::uint32_t>(raw & 0xF) * 4; }
		std::uint32_t Offset(std::uint32_t a_attr) const { return static_cast<std::uint32_t>((raw >> (4 * a_attr + 2)) & 0x3C); }
		bool          Has(std::uint64_t a_flag) const { return ((raw >> 44) & a_flag) != 0; }
	};

	struct DrawItem
	{
		ID3D11Buffer*             staticVB{};
		ID3D11Buffer*             indexBuffer{};
		ID3D11Buffer*             positionVB{};  // 只有動態（有表情）的網格才有
		ID3D11InputLayout*        layout{};
		ID3D11ShaderResourceView* diffuse{};
		ID3D11ShaderResourceView* tintTex{};
		std::uint32_t             stride{};
		std::uint32_t             indexCount{};
		float                     tint[3]{ 1.0f, 1.0f, 1.0f };
		float                     alphaThreshold{ 0.0f };
		DirectX::XMFLOAT4X4       world{};
	};

	struct DynamicCache
	{
		ComPtr<ID3D11Buffer>   buffer;
		std::uint32_t          capacity{ 0 };
		std::vector<std::byte> cpuCopy;
		std::vector<std::byte> lastUploaded;
		std::uint64_t          lastSeenTick{ 0 };
	};

	PortraitRenderer() = default;

	bool CreateResources();
	bool CreateTargets(int a_size);
	bool HookPresent();
	bool ShouldShow();
	void HandleToggleKey();

	bool Collect(bool& a_changed);
	void GatherHiddenHair(RE::PlayerCharacter* a_player);
	void Visit(RE::NiAVObject* a_obj, bool a_inFace, std::uint64_t& a_signature, bool& a_dataChanged);
	void AddGeometry(RE::BSGeometry* a_geom, bool a_inFace, std::uint64_t& a_signature, bool& a_dataChanged);
	void UpdateFraming();
	void RenderPortrait();
	void Composite(IDXGISwapChain* a_swapChain);

	ID3D11InputLayout* GetLayout(bool a_dynamic, const VertexFormat& a_fmt);

	// 遊戲擁有的物件（不持有參考）
	ID3D11Device*        device_{};
	ID3D11DeviceContext* context_{};
	IDXGISwapChain*      swapChain_{};
	HWND                 window_{};

	// 我們自己的資源
	ComPtr<ID3D11VertexShader>       portraitVS_;
	ComPtr<ID3D11PixelShader>        portraitPS_;
	ComPtr<ID3DBlob>                 portraitVSBlob_;
	ComPtr<ID3D11VertexShader>       quadVS_;
	ComPtr<ID3D11PixelShader>        compositePS_;
	ComPtr<ID3D11Buffer>             drawCB_;
	ComPtr<ID3D11Buffer>             compositeCB_;
	ComPtr<ID3D11Texture2D>          colorTex_;
	ComPtr<ID3D11RenderTargetView>   colorRTV_;
	ComPtr<ID3D11ShaderResourceView> colorSRV_;
	ComPtr<ID3D11Texture2D>          depthTex_;
	ComPtr<ID3D11DepthStencilView>   depthDSV_;
	ComPtr<ID3D11ShaderResourceView> whiteSRV_;
	ComPtr<ID3D11SamplerState>       wrapSampler_;
	ComPtr<ID3D11SamplerState>       clampSampler_;
	ComPtr<ID3D11RasterizerState>    noCullRS_;
	ComPtr<ID3D11DepthStencilState>  depthOnDSS_;
	ComPtr<ID3D11DepthStencilState>  depthOffDSS_;
	ComPtr<ID3D11BlendState>         opaqueBS_;
	ComPtr<ID3D11BlendState>         alphaBS_;

	std::unordered_map<std::uint64_t, ComPtr<ID3D11InputLayout>> layouts_;
	std::unordered_map<const RE::BSGeometry*, DynamicCache>      dynCache_;
	std::vector<DrawItem>                                        items_;

	// 取景：以臉部網格的包圍盒決定，只在頭部零件組合改變時重算，避免表情造成畫面抖動
	const DynamicCache* faceSource_{};
	std::uint32_t       faceSourceVerts_{ 0 };
	DirectX::XMFLOAT4X4 faceSourceWorld_{};
	bool                framingValid_{ false };
	DirectX::XMFLOAT3   headCenter_{};
	float               headHeight_{ 0.0f };

	// 戴假髮時要隱藏的原本頭髮（頭部零件的 editorID = 臉部節點下的網格名稱）
	std::vector<std::string> hiddenHairNames_;

	// 診斷統計（每次 Collect 重設）
	struct CollectStats
	{
		bool          faceNodeFound{ false };
		std::uint32_t geometries{ 0 };
		std::uint32_t dynamic{ 0 };
		std::uint32_t withBuffers{ 0 };
		std::uint32_t noSkin{ 0 };
		std::uint32_t notTriShape{ 0 };
		std::uint32_t noBuffers{ 0 };
		std::uint32_t badFormat{ 0 };
		std::uint32_t noShader{ 0 };
		std::uint32_t badDynData{ 0 };
		std::uint32_t noLayout{ 0 };
		std::uint64_t lastBadDesc{ 0 };
		std::uint64_t lastDataSize{ 0 };
		std::uint64_t lastVertexCount{ 0 };
		const void*   lastDataPtr{ nullptr };
	} stats_;
	std::string hideReason_;

	std::uint64_t tick_{ 0 };
	std::uint64_t lastSignature_{ 0 };
	std::uint32_t lastRevision_{ 0 };
	int           currentRenderSize_{ 0 };
	bool          hasContent_{ false };
	bool          visible_{ true };
	bool          keyWasDown_{ false };
	bool          capturingHotkey_{ false };

	std::chrono::steady_clock::time_point lastUpdate_{};
	std::chrono::steady_clock::time_point menuActiveUntil_{};
};
