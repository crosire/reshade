/*
 * Copyright (C) 2014 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause OR MIT
 */

#include "d3d12_device.hpp"
#include "dxgi/dxgi_adapter.hpp"
#include "dll_log.hpp" // Include late to get 'hr_to_string' helper function
#include "hook_manager.hpp"
#if RESHADE_ADDON
#include "addon_manager.hpp"
#endif

std::recursive_mutex g_dxgi_adapter_mutex;

extern thread_local bool g_in_dxgi_runtime;

extern bool is_windows7();

static bool is_warp_adapter (IUnknown *pAdapter)
{
	if (pAdapter == nullptr)
		return false;

	static LUID warp_luid {};

	const std::unique_lock<std::recursive_mutex> lock(g_dxgi_adapter_mutex);

	if (warp_luid.HighPart == 0x0 && warp_luid.LowPart == warp_luid.HighPart)
	{
		com_ptr<IDXGIFactory4> factory;
		com_ptr<IDXGIAdapter1> warp_adapter;

		auto CreateDXGIFactory2_orig = reinterpret_cast<decltype(&CreateDXGIFactory2)>(GetProcAddress(GetModuleHandleW(L"dxgi.dll"), "CreateDXGIFactory2"));
		if (reshade::hooks::is_hooked(CreateDXGIFactory2_orig))
			CreateDXGIFactory2_orig = reshade::hooks::call<decltype(&CreateDXGIFactory2)>(nullptr, CreateDXGIFactory2_orig);
		assert(CreateDXGIFactory2_orig != nullptr || is_windows7());

		if (com_ptr<IDXGIFactory4> factory4;
			CreateDXGIFactory2_orig != nullptr && SUCCEEDED(CreateDXGIFactory2_orig(0, IID_PPV_ARGS(&factory4))) &&
			                                      SUCCEEDED(factory4->EnumWarpAdapter(IID_PPV_ARGS(&warp_adapter))))
		{
			DXGI_ADAPTER_DESC1 desc1 {};
			warp_adapter->GetDesc1(&desc1);

			warp_luid = desc1.AdapterLuid;
		}

		else
		{
			// Unknown Warp LUID, assume everything is hardware
			warp_luid.HighPart = -1;
			warp_luid.LowPart  = -1;
		}   
	}

	com_ptr<IDXGIAdapter1> adapter;
	if (SUCCEEDED(pAdapter->QueryInterface(&adapter)))
	{
		DXGI_ADAPTER_DESC1 desc1 {};
		adapter->GetDesc1(&desc1);

		return std::memcmp(&warp_luid, &desc1.AdapterLuid, sizeof(LUID)) == 0;
	}

	// Not a Warp adapter if it does not implement IDXGIAdapter1
	return false;
}

extern "C" HRESULT WINAPI D3D12CreateDevice(IUnknown *pAdapter, D3D_FEATURE_LEVEL MinimumFeatureLevel, REFIID riid, void **ppDevice)
{
	const auto trampoline = reshade::hooks::call(D3D12CreateDevice);

	// Pass on unmodified in case this called from within 'Direct3DCreate9', which indicates that the D3D9 runtime is trying to create an internal device for D3D9on12, which should not be hooked
	if (g_in_dxgi_runtime)
		return trampoline(pAdapter, MinimumFeatureLevel, riid, ppDevice);

	// Create device proxy unless this is a software adapter
	if (is_warp_adapter(pAdapter))
	{
		reshade::log::message(reshade::log::level::warning, "Skipping device because the d3d12 adapter type is Warp.");

		return trampoline(pAdapter, MinimumFeatureLevel, riid, ppDevice);
	}

	// Need to lock during device creation to ensure an existing device proxy cannot be destroyed before it may be returned again (since Direct3D 12 devices are singletons per adapter)
	const std::unique_lock<std::recursive_mutex> lock(g_dxgi_adapter_mutex);

	reshade::log::message(
		reshade::log::level::info,
		"Redirecting D3D12CreateDevice(pAdapter = %p, MinimumFeatureLevel = %x, riid = %s, ppDevice = %p) ...",
		pAdapter, MinimumFeatureLevel, reshade::log::iid_to_string(riid).c_str(), ppDevice);

	com_ptr<DXGIAdapter> adapter_proxy;
	if (pAdapter &&
		SUCCEEDED(pAdapter->QueryInterface(&adapter_proxy)))
		pAdapter = adapter_proxy->_orig;

#if RESHADE_ADDON >= 2
	if (ppDevice != nullptr)
	{
		reshade::load_addons();

		uint32_t api_version = static_cast<uint32_t>(MinimumFeatureLevel);
		if (reshade::invoke_addon_event<reshade::addon_event::create_device>(reshade::api::device_api::d3d12, api_version))
		{
			MinimumFeatureLevel = static_cast<D3D_FEATURE_LEVEL>(api_version);
		}
	}
#endif

	// NVIDIA Ansel creates a D3D11 device internally, so to avoid hooking that, set the flag that forces 'D3D11CreateDevice' to return early
	g_in_dxgi_runtime = true;
	const HRESULT hr = trampoline(pAdapter, MinimumFeatureLevel, riid, ppDevice);
	g_in_dxgi_runtime = false;

	// Skip calls that only check feature level support
	if (ppDevice == nullptr)
	{
		return hr;
	}

	if (FAILED(hr))
	{
#if RESHADE_ADDON >= 2
		reshade::unload_addons();
#endif

		reshade::log::message(reshade::log::level::warning, "D3D12CreateDevice failed with error code %s.", reshade::log::hr_to_string(hr).c_str());
		return hr;
	}

	D3D12Device *device_proxy = D3D12Device::wrap(static_cast<IUnknown *>(*ppDevice), riid);

#if RESHADE_ADDON >= 2
	// Device proxy was created at this point, which increased the add-on manager reference count, so can release the reference added above again
	reshade::unload_addons();
#endif

	if (device_proxy != nullptr)
	{
#if RESHADE_VERBOSE_LOG
		reshade::log::message(
			reshade::log::level::debug,
			"Returning ID3D12Device%hu object %p (%p).",
			device_proxy->_interface_version, device_proxy, device_proxy->_orig);
#endif
		*ppDevice = device_proxy;
	}

	return hr;
}

extern "C" HRESULT WINAPI D3D12GetDebugInterface(REFIID riid, void **ppvDebug)
{
	return reshade::hooks::call(D3D12GetDebugInterface)(riid, ppvDebug);
}

extern "C" HRESULT WINAPI D3D12CreateRootSignatureDeserializer(LPCVOID pSrcData, SIZE_T SrcDataSizeInBytes, REFIID pRootSignatureDeserializerInterface, void **ppRootSignatureDeserializer)
{
	return reshade::hooks::call(D3D12CreateRootSignatureDeserializer)(pSrcData, SrcDataSizeInBytes, pRootSignatureDeserializerInterface, ppRootSignatureDeserializer);
}

extern "C" HRESULT WINAPI D3D12CreateVersionedRootSignatureDeserializer(LPCVOID pSrcData, SIZE_T SrcDataSizeInBytes, REFIID pRootSignatureDeserializerInterface, void **ppRootSignatureDeserializer)
{
	return reshade::hooks::call(D3D12CreateVersionedRootSignatureDeserializer)(pSrcData, SrcDataSizeInBytes, pRootSignatureDeserializerInterface, ppRootSignatureDeserializer);
}

extern "C" HRESULT WINAPI D3D12EnableExperimentalFeatures(UINT NumFeatures, const IID *pIIDs, void *pConfigurationStructs, UINT *pConfigurationStructSizes)
{
	return reshade::hooks::call(D3D12EnableExperimentalFeatures)(NumFeatures, pIIDs, pConfigurationStructs, pConfigurationStructSizes);
}

extern "C" HRESULT WINAPI D3D12GetInterface(REFCLSID rclsid, REFIID riid, void **ppvDebug)
{
	return reshade::hooks::call(D3D12GetInterface)(rclsid, riid, ppvDebug);
}

extern "C" HRESULT WINAPI D3D12SerializeRootSignature(const D3D12_ROOT_SIGNATURE_DESC *pRootSignature, D3D_ROOT_SIGNATURE_VERSION Version, ID3DBlob **ppBlob, ID3DBlob **ppErrorBlob)
{
	return reshade::hooks::call(D3D12SerializeRootSignature)(pRootSignature, Version, ppBlob, ppErrorBlob);
}

extern "C" HRESULT WINAPI D3D12SerializeVersionedRootSignature(const D3D12_VERSIONED_ROOT_SIGNATURE_DESC *pRootSignature, ID3DBlob **ppBlob, ID3DBlob **ppErrorBlob)
{
	return reshade::hooks::call(D3D12SerializeVersionedRootSignature)(pRootSignature, ppBlob, ppErrorBlob);
}
