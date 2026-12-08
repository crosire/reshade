/*
 * Copyright (C) 2021 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause
 */

#pragma once

#if RESHADE_ADDON >= 2

#include "d3d12_device.hpp"

class DECLSPEC_UUID("8628AD68-6047-4D27-9D87-3E5F386E0231") D3D12DescriptorHeap final : public ID3D12DescriptorHeap
{
	D3D12DescriptorHeap(D3D12Device *device, ID3D12DescriptorHeap *original);
	~D3D12DescriptorHeap();

	D3D12DescriptorHeap(const D3D12DescriptorHeap &) = delete;
	D3D12DescriptorHeap &operator=(const D3D12DescriptorHeap &) = delete;

public:
	static D3D12DescriptorHeap *wrap(D3D12Device *device, IUnknown *original, REFIID riid = __uuidof(ID3D12DescriptorHeap));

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
	#pragma region ID3D12DescriptorHeap
	D3D12_DESCRIPTOR_HEAP_DESC  STDMETHODCALLTYPE GetDesc() override;
	D3D12_CPU_DESCRIPTOR_HANDLE STDMETHODCALLTYPE GetCPUDescriptorHandleForHeapStart() override;
	D3D12_GPU_DESCRIPTOR_HANDLE STDMETHODCALLTYPE GetGPUDescriptorHandleForHeapStart() override;
	#pragma endregion

	ID3D12DescriptorHeap *_orig;
	LONG _ref = 1;

private:
	D3D12Device *const _device;
	D3D12_CPU_DESCRIPTOR_HANDLE _internal_base_cpu_handle = { 0 };
};

#endif
