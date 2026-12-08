/*
 * Copyright (C) 2022 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause
 */

#pragma once

#if RESHADE_ADDON >= 2

class D3D12Device;

class DECLSPEC_UUID("2DCF7A2D-3824-4E6A-9F53-FE7C7D8B633D") D3D12PipelineLibrary final : public ID3D12PipelineLibrary1
{
	D3D12PipelineLibrary(D3D12Device *device, ID3D12PipelineLibrary *original);

	D3D12PipelineLibrary(const D3D12PipelineLibrary &) = delete;
	D3D12PipelineLibrary &operator=(const D3D12PipelineLibrary &) = delete;

public:
	static D3D12PipelineLibrary *wrap(D3D12Device *device, IUnknown *original, REFIID riid = __uuidof(ID3D12PipelineLibrary));

	static bool check_interface(REFIID riid, unsigned short &interface_version);
	bool check_and_upgrade_interface(REFIID riid);

	#pragma region IUnknown
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppvObj) override;
	ULONG   STDMETHODCALLTYPE AddRef() override;
	ULONG   STDMETHODCALLTYPE Release() override;
	#pragma endregion
	#pragma region ID3D12Object
	HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID guid, UINT *pDataSize, void *pData) override;
	HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID guid, UINT DataSize, const void *pData) override;
	HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID guid, const IUnknown *pData) override;
	HRESULT STDMETHODCALLTYPE SetName(LPCWSTR Name) override;
	#pragma endregion
	#pragma region ID3D12DeviceChild
	HRESULT STDMETHODCALLTYPE GetDevice(REFIID riid, void **ppvDevice) override;
	#pragma endregion
	#pragma region ID3D12PipelineLibrary
	HRESULT STDMETHODCALLTYPE StorePipeline(LPCWSTR pName, ID3D12PipelineState *pPipeline) override;
	HRESULT STDMETHODCALLTYPE LoadGraphicsPipeline(LPCWSTR pName, const D3D12_GRAPHICS_PIPELINE_STATE_DESC *pDesc, REFIID riid, void **ppPipelineState) override;
	HRESULT STDMETHODCALLTYPE LoadComputePipeline(LPCWSTR pName, const D3D12_COMPUTE_PIPELINE_STATE_DESC *pDesc, REFIID riid, void **ppPipelineState) override;
	SIZE_T  STDMETHODCALLTYPE GetSerializedSize() override;
	HRESULT STDMETHODCALLTYPE Serialize(void *pData, SIZE_T DataSizeInBytes) override;
	#pragma endregion
	#pragma region ID3D12PipelineLibrary1
	HRESULT STDMETHODCALLTYPE LoadPipeline(LPCWSTR pName, const D3D12_PIPELINE_STATE_STREAM_DESC *pDesc, REFIID riid, void **ppPipelineState) override;
	#pragma endregion

	ID3D12PipelineLibrary *_orig;
	LONG _ref = 1;
	unsigned short _interface_version = 0;

private:
	D3D12Device *const _device;
};

#endif
