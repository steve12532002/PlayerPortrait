#pragma once

// 在 Present 前插入繪製時，備份並還原我們會動到的所有 D3D11 狀態，
// 以免干擾 ENB / ReShade / 其他覆蓋層。做法與 Dear ImGui 的 DX11 後端相同。
class D3D11StateBackup
{
public:
	explicit D3D11StateBackup(ID3D11DeviceContext* a_ctx) :
		ctx(a_ctx)
	{
		scissorCount = viewportCount = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
		ctx->RSGetScissorRects(&scissorCount, scissors);
		ctx->RSGetViewports(&viewportCount, viewports);
		ctx->RSGetState(&rs);
		ctx->OMGetBlendState(&blend, blendFactor, &sampleMask);
		ctx->OMGetDepthStencilState(&dss, &stencilRef);
		ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, &dsv);
		ctx->PSGetShaderResources(0, 2, psSRV);
		ctx->PSGetSamplers(0, 1, &psSampler);
		psInstCount = vsInstCount = gsInstCount = 256;
		ctx->PSGetShader(&ps, psInst, &psInstCount);
		ctx->VSGetShader(&vs, vsInst, &vsInstCount);
		ctx->GSGetShader(&gs, gsInst, &gsInstCount);
		ctx->HSGetShader(&hs, nullptr, nullptr);
		ctx->DSGetShader(&ds, nullptr, nullptr);
		ctx->VSGetConstantBuffers(0, 1, &vsCB);
		ctx->PSGetConstantBuffers(0, 1, &psCB);
		ctx->IAGetPrimitiveTopology(&topology);
		ctx->IAGetIndexBuffer(&ib, &ibFormat, &ibOffset);
		ctx->IAGetVertexBuffers(0, 2, vb, vbStride, vbOffset);
		ctx->IAGetInputLayout(&layout);
	}

	~D3D11StateBackup()
	{
		ctx->RSSetScissorRects(scissorCount, scissors);
		ctx->RSSetViewports(viewportCount, viewports);
		ctx->RSSetState(rs);
		ctx->OMSetBlendState(blend, blendFactor, sampleMask);
		ctx->OMSetDepthStencilState(dss, stencilRef);
		ctx->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, dsv);
		ctx->PSSetShaderResources(0, 2, psSRV);
		ctx->PSSetSamplers(0, 1, &psSampler);
		ctx->PSSetShader(ps, psInst, psInstCount);
		ctx->VSSetShader(vs, vsInst, vsInstCount);
		ctx->GSSetShader(gs, gsInst, gsInstCount);
		ctx->HSSetShader(hs, nullptr, 0);
		ctx->DSSetShader(ds, nullptr, 0);
		ctx->VSSetConstantBuffers(0, 1, &vsCB);
		ctx->PSSetConstantBuffers(0, 1, &psCB);
		ctx->IASetPrimitiveTopology(topology);
		ctx->IASetIndexBuffer(ib, ibFormat, ibOffset);
		ctx->IASetVertexBuffers(0, 2, vb, vbStride, vbOffset);
		ctx->IASetInputLayout(layout);

		auto release = [](auto*& p) { if (p) { p->Release(); p = nullptr; } };
		release(rs); release(blend); release(dss); release(dsv);
		for (auto& r : rtvs) release(r);
		for (auto& s : psSRV) release(s);
		release(psSampler); release(ps); release(vs); release(gs); release(hs); release(ds);
		for (UINT i = 0; i < psInstCount; ++i) release(psInst[i]);
		for (UINT i = 0; i < vsInstCount; ++i) release(vsInst[i]);
		for (UINT i = 0; i < gsInstCount; ++i) release(gsInst[i]);
		release(vsCB); release(psCB); release(ib);
		for (auto& b : vb) release(b);
		release(layout);
	}

	D3D11StateBackup(const D3D11StateBackup&) = delete;
	D3D11StateBackup& operator=(const D3D11StateBackup&) = delete;

private:
	ID3D11DeviceContext* ctx;

	UINT                      scissorCount, viewportCount;
	D3D11_RECT                scissors[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
	D3D11_VIEWPORT            viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
	ID3D11RasterizerState*    rs{};
	ID3D11BlendState*         blend{};
	FLOAT                     blendFactor[4]{};
	UINT                      sampleMask{};
	ID3D11DepthStencilState*  dss{};
	UINT                      stencilRef{};
	ID3D11RenderTargetView*   rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
	ID3D11DepthStencilView*   dsv{};
	ID3D11ShaderResourceView* psSRV[2]{};
	ID3D11SamplerState*       psSampler{};
	ID3D11PixelShader*        ps{};
	ID3D11VertexShader*       vs{};
	ID3D11GeometryShader*     gs{};
	ID3D11HullShader*         hs{};
	ID3D11DomainShader*       ds{};
	ID3D11ClassInstance*      psInst[256]{};
	ID3D11ClassInstance*      vsInst[256]{};
	ID3D11ClassInstance*      gsInst[256]{};
	UINT                      psInstCount, vsInstCount, gsInstCount;
	ID3D11Buffer*             vsCB{};
	ID3D11Buffer*             psCB{};
	D3D11_PRIMITIVE_TOPOLOGY  topology{};
	ID3D11Buffer*             ib{};
	DXGI_FORMAT               ibFormat{};
	UINT                      ibOffset{};
	ID3D11Buffer*             vb[2]{};
	UINT                      vbStride[2]{};
	UINT                      vbOffset[2]{};
	ID3D11InputLayout*        layout{};
};
