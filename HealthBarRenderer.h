#pragma once

#include <d3d11.h>
#include <wrl/client.h>
#include <vector>

using Microsoft::WRL::ComPtr;

struct BarEntry;

struct BarVertex
{
	float x, y, z;
	float r, g, b, a;
};

class HealthBarRenderer
{
public:
	bool Initialize(ID3D11Device* device);
	void Shutdown();

	// Call per frame: generates quads and draws them all in one call.
	// Colors/sizes read from each BarEntry (profile-agnostic).
	void DrawBars(const std::vector<BarEntry>& bars, float screenW, float screenH);

	ID3D11DeviceContext* GetContext() const { return m_context; }

private:
	bool CompileShaders();
	bool CreateStateObjects();
	bool CreateBuffers();
	void EnsureBufferCapacity(int vertCount, int idxCount);
	void EnsureBarDepthBuffer(UINT width, UINT height, UINT sampleCount, UINT sampleQuality);

	ID3D11Device*        m_device  = nullptr;
	ID3D11DeviceContext* m_context = nullptr;

	ComPtr<ID3D11VertexShader>  m_vs;
	ComPtr<ID3D11PixelShader>   m_ps;
	ComPtr<ID3D11InputLayout>   m_inputLayout;
	ComPtr<ID3D11Buffer>  m_orthoCB;

	ComPtr<ID3D11BlendState>         m_blendState;
	ComPtr<ID3D11RasterizerState>    m_rasterState;
	ComPtr<ID3D11DepthStencilState>  m_dsState;

	// Private depth buffer for inter-bar occlusion (not the game's)
	ComPtr<ID3D11Texture2D>        m_barDepthTex;
	ComPtr<ID3D11DepthStencilView> m_barDSV;
	UINT m_dsvWidth = 0;
	UINT m_dsvHeight = 0;
	UINT m_dsvSampleCount = 0;

	ComPtr<ID3D11Buffer>  m_vb;
	ComPtr<ID3D11Buffer>  m_ib;
	int m_vbCapacity = 0;
	int m_ibCapacity = 0;
};
