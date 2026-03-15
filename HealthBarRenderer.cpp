#include <mq/Plugin.h>
#include "HealthBarRenderer.h"
#include "MQ2HealthBars.h"

#include <d3dcompiler.h>
#pragma comment(lib, "d3dcompiler")

//----------------------------------------------------------------------------
// Inline HLSL shaders
//----------------------------------------------------------------------------

static const char s_vsSource[] = R"(
cbuffer OrthoConstants : register(b0) {
    float screenW;
    float screenH;
    float2 _pad;
};

struct VSIn {
    float3 pos   : POSITION;
    float4 color : COLOR;
};

struct VSOut {
    float4 pos   : SV_Position;
    float4 color : COLOR;
};

VSOut main(VSIn input) {
    VSOut output;
    output.pos.x = (input.pos.x / screenW) * 2.0 - 1.0;
    output.pos.y = 1.0 - (input.pos.y / screenH) * 2.0;
    output.pos.z = input.pos.z;
    output.pos.w = 1.0;
    output.color = input.color;
    return output;
}
)";

static const char s_psSource[] = R"(
struct PSIn {
    float4 pos   : SV_Position;
    float4 color : COLOR;
};

float4 main(PSIn input) : SV_Target {
    return input.color;
}
)";

//----------------------------------------------------------------------------
// Ortho constant buffer layout
//----------------------------------------------------------------------------
struct OrthoCBData
{
	float screenW;
	float screenH;
	float _pad[2];
};

//----------------------------------------------------------------------------
// HealthBarRenderer implementation
//----------------------------------------------------------------------------

bool HealthBarRenderer::Initialize(ID3D11Device* device)
{
	m_device = device;
	m_device->GetImmediateContext(&m_context);
	if (!m_context)
		return false;

	if (!CompileShaders())  return false;
	if (!CreateStateObjects()) return false;
	if (!CreateBuffers())   return false;

	return true;
}

void HealthBarRenderer::Shutdown()
{
	m_vs.Reset();
	m_ps.Reset();
	m_inputLayout.Reset();
	m_orthoCB.Reset();
	m_blendState.Reset();
	m_rasterState.Reset();
	m_dsState.Reset();
	m_barDepthTex.Reset();
	m_barDSV.Reset();
	m_dsvWidth = 0;
	m_dsvHeight = 0;
	m_dsvSampleCount = 0;
	m_vb.Reset();
	m_ib.Reset();
	m_vbCapacity = 0;
	m_ibCapacity = 0;

	if (m_context) { m_context->Release(); m_context = nullptr; }
	m_device = nullptr;
}

bool HealthBarRenderer::CompileShaders()
{
	HRESULT hr;
	ComPtr<ID3DBlob> vsBlob, psBlob, errBlob;

	hr = D3DCompile(s_vsSource, sizeof(s_vsSource), "HealthBarVS", nullptr, nullptr,
	                "main", "vs_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &vsBlob, &errBlob);
	if (FAILED(hr))
	{
		if (errBlob)
			WriteChatf("\ar[MQ2HealthBars]\ax VS compile error: %s", (char*)errBlob->GetBufferPointer());
		return false;
	}

	hr = D3DCompile(s_psSource, sizeof(s_psSource), "HealthBarPS", nullptr, nullptr,
	                "main", "ps_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &psBlob, &errBlob);
	if (FAILED(hr))
	{
		if (errBlob)
			WriteChatf("\ar[MQ2HealthBars]\ax PS compile error: %s", (char*)errBlob->GetBufferPointer());
		return false;
	}

	hr = m_device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &m_vs);
	if (FAILED(hr)) return false;

	hr = m_device->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &m_ps);
	if (FAILED(hr)) return false;

	D3D11_INPUT_ELEMENT_DESC layout[] = {
		{ "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,                            D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT,  0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
	};
	hr = m_device->CreateInputLayout(layout, 2, vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), &m_inputLayout);
	if (FAILED(hr)) return false;

	D3D11_BUFFER_DESC cbDesc = {};
	cbDesc.ByteWidth      = sizeof(OrthoCBData);
	cbDesc.Usage           = D3D11_USAGE_DYNAMIC;
	cbDesc.BindFlags       = D3D11_BIND_CONSTANT_BUFFER;
	cbDesc.CPUAccessFlags  = D3D11_CPU_ACCESS_WRITE;
	hr = m_device->CreateBuffer(&cbDesc, nullptr, &m_orthoCB);
	if (FAILED(hr)) return false;

	return true;
}

bool HealthBarRenderer::CreateStateObjects()
{
	HRESULT hr;

	D3D11_BLEND_DESC blendDesc = {};
	blendDesc.RenderTarget[0].BlendEnable    = TRUE;
	blendDesc.RenderTarget[0].SrcBlend       = D3D11_BLEND_SRC_ALPHA;
	blendDesc.RenderTarget[0].DestBlend      = D3D11_BLEND_INV_SRC_ALPHA;
	blendDesc.RenderTarget[0].BlendOp        = D3D11_BLEND_OP_ADD;
	blendDesc.RenderTarget[0].SrcBlendAlpha  = D3D11_BLEND_ZERO;
	blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
	blendDesc.RenderTarget[0].BlendOpAlpha   = D3D11_BLEND_OP_ADD;
	blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED
	                                                | D3D11_COLOR_WRITE_ENABLE_GREEN
	                                                | D3D11_COLOR_WRITE_ENABLE_BLUE;
	hr = m_device->CreateBlendState(&blendDesc, &m_blendState);
	if (FAILED(hr)) return false;

	D3D11_RASTERIZER_DESC rasterDesc = {};
	rasterDesc.FillMode = D3D11_FILL_SOLID;
	rasterDesc.CullMode = D3D11_CULL_NONE;
	rasterDesc.DepthClipEnable = TRUE;
	hr = m_device->CreateRasterizerState(&rasterDesc, &m_rasterState);
	if (FAILED(hr)) return false;

	// Depth test ON + write ON — uses our private DSV for inter-bar occlusion
	D3D11_DEPTH_STENCIL_DESC dsDesc = {};
	dsDesc.DepthEnable    = TRUE;
	dsDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
	dsDesc.DepthFunc      = D3D11_COMPARISON_LESS_EQUAL;
	dsDesc.StencilEnable  = FALSE;
	hr = m_device->CreateDepthStencilState(&dsDesc, &m_dsState);
	if (FAILED(hr)) return false;

	return true;
}

bool HealthBarRenderer::CreateBuffers()
{
	m_vbCapacity = 512;
	m_ibCapacity = 768;

	D3D11_BUFFER_DESC vbDesc = {};
	vbDesc.ByteWidth      = m_vbCapacity * sizeof(BarVertex);
	vbDesc.Usage           = D3D11_USAGE_DYNAMIC;
	vbDesc.BindFlags       = D3D11_BIND_VERTEX_BUFFER;
	vbDesc.CPUAccessFlags  = D3D11_CPU_ACCESS_WRITE;
	if (FAILED(m_device->CreateBuffer(&vbDesc, nullptr, &m_vb)))
		return false;

	D3D11_BUFFER_DESC ibDesc = {};
	ibDesc.ByteWidth      = m_ibCapacity * sizeof(uint32_t);
	ibDesc.Usage           = D3D11_USAGE_DYNAMIC;
	ibDesc.BindFlags       = D3D11_BIND_INDEX_BUFFER;
	ibDesc.CPUAccessFlags  = D3D11_CPU_ACCESS_WRITE;
	if (FAILED(m_device->CreateBuffer(&ibDesc, nullptr, &m_ib)))
		return false;

	return true;
}

void HealthBarRenderer::EnsureBufferCapacity(int vertCount, int idxCount)
{
	if (vertCount > m_vbCapacity)
	{
		m_vb.Reset();
		m_vbCapacity = vertCount * 2;
		D3D11_BUFFER_DESC desc = {};
		desc.ByteWidth     = m_vbCapacity * sizeof(BarVertex);
		desc.Usage          = D3D11_USAGE_DYNAMIC;
		desc.BindFlags      = D3D11_BIND_VERTEX_BUFFER;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		m_device->CreateBuffer(&desc, nullptr, &m_vb);
	}

	if (idxCount > m_ibCapacity)
	{
		m_ib.Reset();
		m_ibCapacity = idxCount * 2;
		D3D11_BUFFER_DESC desc = {};
		desc.ByteWidth     = m_ibCapacity * sizeof(uint32_t);
		desc.Usage          = D3D11_USAGE_DYNAMIC;
		desc.BindFlags      = D3D11_BIND_INDEX_BUFFER;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		m_device->CreateBuffer(&desc, nullptr, &m_ib);
	}
}

//----------------------------------------------------------------------------
// Private depth buffer for inter-bar occlusion
//----------------------------------------------------------------------------

void HealthBarRenderer::EnsureBarDepthBuffer(UINT width, UINT height, UINT sampleCount, UINT sampleQuality)
{
	if (m_dsvWidth == width && m_dsvHeight == height && m_dsvSampleCount == sampleCount && m_barDSV)
		return;

	m_barDepthTex.Reset();
	m_barDSV.Reset();

	D3D11_TEXTURE2D_DESC texDesc = {};
	texDesc.Width              = width;
	texDesc.Height             = height;
	texDesc.MipLevels          = 1;
	texDesc.ArraySize          = 1;
	texDesc.Format             = DXGI_FORMAT_D32_FLOAT;
	texDesc.SampleDesc.Count   = sampleCount;
	texDesc.SampleDesc.Quality = sampleQuality;
	texDesc.Usage              = D3D11_USAGE_DEFAULT;
	texDesc.BindFlags          = D3D11_BIND_DEPTH_STENCIL;

	if (FAILED(m_device->CreateTexture2D(&texDesc, nullptr, &m_barDepthTex)))
		return;

	if (FAILED(m_device->CreateDepthStencilView(m_barDepthTex.Get(), nullptr, &m_barDSV)))
	{
		m_barDepthTex.Reset();
		return;
	}

	m_dsvWidth = width;
	m_dsvHeight = height;
	m_dsvSampleCount = sampleCount;
}

//----------------------------------------------------------------------------
// Quad helpers
//----------------------------------------------------------------------------

static void PushQuad(std::vector<BarVertex>& verts, std::vector<uint32_t>& indices,
                     float x0, float y0, float x1, float y1, float z,
                     float r, float g, float b, float a)
{
	uint32_t base = (uint32_t)verts.size();
	verts.push_back({ x0, y0, z,  r, g, b, a });
	verts.push_back({ x1, y0, z,  r, g, b, a });
	verts.push_back({ x1, y1, z,  r, g, b, a });
	verts.push_back({ x0, y1, z,  r, g, b, a });
	indices.push_back(base);
	indices.push_back(base + 1);
	indices.push_back(base + 2);
	indices.push_back(base);
	indices.push_back(base + 2);
	indices.push_back(base + 3);
}

static void PushGradientQuad(std::vector<BarVertex>& verts, std::vector<uint32_t>& indices,
                             float x0, float y0, float x1, float y1, float z,
                             float r0, float g0, float b0,   // left color
                             float r1, float g1, float b1,   // right color
                             float a)
{
	uint32_t base = (uint32_t)verts.size();
	verts.push_back({ x0, y0, z, r0, g0, b0, a });  // top-left
	verts.push_back({ x1, y0, z, r1, g1, b1, a });  // top-right
	verts.push_back({ x1, y1, z, r1, g1, b1, a });  // bottom-right
	verts.push_back({ x0, y1, z, r0, g0, b0, a });  // bottom-left
	indices.push_back(base);
	indices.push_back(base + 1);
	indices.push_back(base + 2);
	indices.push_back(base);
	indices.push_back(base + 2);
	indices.push_back(base + 3);
}

//----------------------------------------------------------------------------
// DrawBars - reads all visual params from each BarEntry
//----------------------------------------------------------------------------

void HealthBarRenderer::DrawBars(const std::vector<BarEntry>& bars, float screenW, float screenH)
{
	if (bars.empty() || !m_context)
		return;

	std::vector<BarVertex>  verts;
	std::vector<uint32_t>   indices;
	verts.reserve(bars.size() * 12);
	indices.reserve(bars.size() * 18);

	for (const auto& bar : bars)
	{
		if (!bar.showHealthBar)
			continue;

		float bw = bar.screenWidth;
		float bh = bar.screenHeight;
		float cx = bar.screenX;
		float cy = bar.screenY;
		float x0 = cx - bw * 0.5f;
		float y0 = cy - bh * 0.5f;
		float border = (float)bar.borderSize;
		float z = bar.depthZ;

		// Background
		PushQuad(verts, indices, x0, y0, x0 + bw, y0 + bh, z,
		         bar.bgR, bar.bgG, bar.bgB, bar.bgOpacity);

		// Border — draw as 4 edge strips so interior stays transparent
		if (border > 0.0f)
		{
			float borderAlpha = std::max(bar.fillOpacity, bar.bgOpacity);
			float bx0 = x0 - border, by0 = y0 - border;
			float bx1 = x0 + bw + border, by1 = y0 + bh + border;
			PushQuad(verts, indices, bx0, by0, bx1, y0, z,
			         bar.borderR, bar.borderG, bar.borderB, borderAlpha);
			PushQuad(verts, indices, bx0, y0 + bh, bx1, by1, z,
			         bar.borderR, bar.borderG, bar.borderB, borderAlpha);
			PushQuad(verts, indices, bx0, y0, x0, y0 + bh, z,
			         bar.borderR, bar.borderG, bar.borderB, borderAlpha);
			PushQuad(verts, indices, x0 + bw, y0, bx1, y0 + bh, z,
			         bar.borderR, bar.borderG, bar.borderB, borderAlpha);
		}

		// Fill
		float fillW = bw * bar.displayHpPct;
		if (fillW > 0.5f)
		{
			if (bar.useGradient)
			{
				PushGradientQuad(verts, indices, x0, y0, x0 + fillW, y0 + bh, z,
				                 bar.gradientR0, bar.gradientG0, bar.gradientB0,
				                 bar.gradientR1, bar.gradientG1, bar.gradientB1,
				                 bar.fillOpacity);
			}
			else
			{
				PushQuad(verts, indices, x0, y0, x0 + fillW, y0 + bh, z,
				         bar.fillR, bar.fillG, bar.fillB, bar.fillOpacity);
			}
		}
	}

	if (verts.empty())
		return;

	int vertCount = (int)verts.size();
	int idxCount  = (int)indices.size();
	EnsureBufferCapacity(vertCount, idxCount);

	if (!m_vb || !m_ib)
		return;

	// Get game's render targets and DSV
	ID3D11RenderTargetView* rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
	ID3D11DepthStencilView* gameDSV = nullptr;
	m_context->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, &gameDSV);

	// Query RT sample desc to match our depth buffer
	UINT sampleCount = 1, sampleQuality = 0;
	if (rtvs[0])
	{
		ID3D11Resource* rtvRes = nullptr;
		rtvs[0]->GetResource(&rtvRes);
		if (rtvRes)
		{
			D3D11_TEXTURE2D_DESC rtvDesc = {};
			static_cast<ID3D11Texture2D*>(rtvRes)->GetDesc(&rtvDesc);
			sampleCount = rtvDesc.SampleDesc.Count;
			sampleQuality = rtvDesc.SampleDesc.Quality;
			rtvRes->Release();
		}
	}

	D3D11_VIEWPORT gameVP = {};
	UINT numVP = 1;
	m_context->RSGetViewports(&numVP, &gameVP);

	// Create/resize our private depth buffer and clear it
	EnsureBarDepthBuffer((UINT)gameVP.Width, (UINT)gameVP.Height, sampleCount, sampleQuality);

	if (m_barDSV)
	{
		m_context->ClearDepthStencilView(m_barDSV.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
		m_context->OMSetRenderTargets(1, &rtvs[0], m_barDSV.Get());
	}
	else
	{
		m_context->OMSetRenderTargets(1, &rtvs[0], nullptr);
	}

	// Release refs from OMGetRenderTargets
	for (int i = 0; i < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; i++)
		if (rtvs[i]) rtvs[i]->Release();

	D3D11_MAPPED_SUBRESOURCE mapped;
	if (FAILED(m_context->Map(m_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
		goto restore_dsv;
	memcpy(mapped.pData, verts.data(), vertCount * sizeof(BarVertex));
	m_context->Unmap(m_vb.Get(), 0);

	if (FAILED(m_context->Map(m_ib.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
		goto restore_dsv;
	memcpy(mapped.pData, indices.data(), idxCount * sizeof(uint32_t));
	m_context->Unmap(m_ib.Get(), 0);

	{
		D3D11_MAPPED_SUBRESOURCE cbMapped;
		if (FAILED(m_context->Map(m_orthoCB.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &cbMapped)))
			goto restore_dsv;
		OrthoCBData* cb = (OrthoCBData*)cbMapped.pData;
		cb->screenW = gameVP.Width;
		cb->screenH = gameVP.Height;
		cb->_pad[0] = 0; cb->_pad[1] = 0;
		m_context->Unmap(m_orthoCB.Get(), 0);
	}

	{
		UINT stride = sizeof(BarVertex);
		UINT offset = 0;
		m_context->IASetVertexBuffers(0, 1, m_vb.GetAddressOf(), &stride, &offset);
		m_context->IASetIndexBuffer(m_ib.Get(), DXGI_FORMAT_R32_UINT, 0);
		m_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		m_context->IASetInputLayout(m_inputLayout.Get());

		m_context->VSSetShader(m_vs.Get(), nullptr, 0);
		m_context->VSSetConstantBuffers(0, 1, m_orthoCB.GetAddressOf());
		m_context->PSSetShader(m_ps.Get(), nullptr, 0);

		float blendFactor[4] = { 0, 0, 0, 0 };
		m_context->OMSetBlendState(m_blendState.Get(), blendFactor, 0xFFFFFFFF);
		m_context->RSSetState(m_rasterState.Get());
		m_context->OMSetDepthStencilState(m_dsState.Get(), 0);

		m_context->HSSetShader(nullptr, nullptr, 0);
		m_context->DSSetShader(nullptr, nullptr, 0);

		m_context->DrawIndexed(idxCount, 0, 0);
	}

restore_dsv:
	// Restore the game's DSV so subsequent rendering (sprites, ImGui) is unaffected
	{
		ID3D11RenderTargetView* curRTV = nullptr;
		m_context->OMGetRenderTargets(1, &curRTV, nullptr);
		m_context->OMSetRenderTargets(1, &curRTV, gameDSV);
		if (curRTV) curRTV->Release();
	}
	if (gameDSV) gameDSV->Release();
}
