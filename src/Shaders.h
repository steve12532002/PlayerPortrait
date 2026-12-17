#pragma once

// 執行期以 D3DCompile 編譯（d3dcompiler_47.dll 為 Windows 內建），只在初始化時編譯一次。

// ---------------------------------------------------------------------------
// 頭像離屏渲染：極簡前向光照（Half-Lambert + 環境光），單一方向光，無陰影
// ---------------------------------------------------------------------------
inline constexpr const char* kPortraitHLSL = R"(
cbuffer DrawCB : register(b0)
{
	row_major float4x4 gWorldViewProj;
	row_major float4x4 gWorld;
	float4 gTint;      // rgb = 髮色/膚色乘色
	float4 gParams;    // x = alpha 門檻, y = 有臉部 tint 貼圖, z = 環境光, w = 亮度
	float4 gLightDir;  // xyz = 光線行進方向（模型空間）
};

Texture2D    gDiffuse : register(t0);
Texture2D    gTintTex : register(t1);
SamplerState gSamp    : register(s0);

struct VSIn
{
	float4 pos : POSITION;
	float2 uv  : TEXCOORD0;
	float4 nrm : NORMAL;
};

struct VSOut
{
	float4 pos : SV_Position;
	float2 uv  : TEXCOORD0;
	float3 n   : NORMAL;
};

VSOut VSMain(VSIn i)
{
	VSOut o;
	float4 p = float4(i.pos.xyz, 1.0);   // w 分量存的是 bitangent.x，必須丟棄
	o.pos = mul(p, gWorldViewProj);
	o.n   = mul(i.nrm.xyz * 2.0 - 1.0, (float3x3)gWorld);
	o.uv  = i.uv;
	return o;
}

float3 Overlay(float3 base, float3 blend)
{
	float3 lo = 2.0 * base * blend;
	float3 hi = 1.0 - 2.0 * (1.0 - base) * (1.0 - blend);
	return lerp(lo, hi, step(0.5, base));
}

float4 PSMain(VSOut i, bool front : SV_IsFrontFace) : SV_Target
{
	float4 albedo = gDiffuse.Sample(gSamp, i.uv);
	clip(albedo.a - gParams.x);

	if (gParams.y > 0.5)
		albedo.rgb = Overlay(albedo.rgb, gTintTex.Sample(gSamp, i.uv).rgb);

	albedo.rgb *= gTint.rgb;

	float3 n = normalize(i.n);
	n = front ? n : -n;
	float hl = saturate(dot(n, -gLightDir.xyz) * 0.5 + 0.5);
	float light = gParams.z + (1.0 - gParams.z) * hl * hl;

	return float4(saturate(albedo.rgb * light * gParams.w), 1.0);
}
)";

// ---------------------------------------------------------------------------
// 合成到後緩衝區：一個 4 頂點三角帶，圓形遮罩 + 邊框 + 背景，全在像素著色器完成
// ---------------------------------------------------------------------------
inline constexpr const char* kCompositeHLSL = R"(
cbuffer CompositeCB : register(b0)
{
	float4 gBackground;  // rgba
	float4 gBorder;      // rgb, a = 邊框寬度（半徑比例）
	float4 gParams;      // x = 圓形, y = 不透明度
};

Texture2D    gPortrait : register(t0);
SamplerState gLinear   : register(s0);

struct QOut
{
	float4 pos : SV_Position;
	float2 uv  : TEXCOORD0;
};

QOut VSQuad(uint id : SV_VertexID)
{
	QOut o;
	float2 uv = float2(id & 1, id >> 1);
	o.uv  = uv;
	o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
	return o;
}

float4 PSComposite(QOut i) : SV_Target
{
	float4 p = gPortrait.Sample(gLinear, i.uv);
	float3 col = lerp(gBackground.rgb, p.rgb, p.a);
	float  a   = lerp(gBackground.a, 1.0, p.a);

	float d;
	if (gParams.x > 0.5)
		d = length(i.uv - 0.5) * 2.0;                       // 0 中心 → 1 邊緣
	else
		d = max(abs(i.uv.x - 0.5), abs(i.uv.y - 0.5)) * 2.0;

	float aa   = max(fwidth(d), 1e-4);
	float mask = 1.0 - smoothstep(1.0 - aa, 1.0, d);
	float ring = smoothstep(1.0 - gBorder.a - aa, 1.0 - gBorder.a, d);

	col = lerp(col, gBorder.rgb, ring);
	a   = lerp(a, 1.0, ring) * mask * gParams.y;
	return float4(col, a);
}
)";
