/*
 * Copyright (C) 2014 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause OR MIT
 */

#include "d3d10_device.hpp"
#include "dxgi/dxgi_factory.hpp"
#include "dxgi/dxgi_adapter.hpp"
#include "dll_log.hpp" // Include late to get 'hr_to_string' helper function
#include "hook_manager.hpp"
#if RESHADE_ADDON
#include "addon_manager.hpp"
#endif

extern thread_local bool g_in_dxgi_runtime;

extern "C" HRESULT WINAPI D3D10CreateDevice(IDXGIAdapter *pAdapter, D3D10_DRIVER_TYPE DriverType, HMODULE Software, UINT Flags, UINT SDKVersion, ID3D10Device **ppDevice)
{
	if (g_in_dxgi_runtime)
		return reshade::hooks::call(D3D10CreateDevice)(pAdapter, DriverType, Software, Flags, SDKVersion, ppDevice);

	reshade::log::message(
		reshade::log::level::info,
		"Redirecting D3D10CreateDevice(pAdapter = %p, DriverType = %d, Software = %p, Flags = %#x, SDKVersion = %u, ppDevice = %p) ...",
		pAdapter, DriverType, Software, Flags, SDKVersion, ppDevice);
	reshade::log::message(reshade::log::level::info, "> Passing on to D3D10CreateDeviceAndSwapChain1.");

	// Initialize export hooks when installed as 'd3d10.dll' first, to ensure other 'D3D10*' entry points below resolve to those, instead of function hooks for 'd3d10_1.dll'
	reshade::hooks::ensure_export_module_loaded();

	// Only 'd3d10.dll' is guaranteed to be loaded at this point, but the 'D3D10CreateDeviceAndSwapChain1' entry point is in 'd3d10_1.dll', so load that now to make sure hooks can be resolved
	LoadLibraryW(L"d3d10_1.dll");

	// Upgrade to feature level 10.1, since 10.0 did not allow copying between depth-stencil resources
	// See https://docs.microsoft.com/windows/win32/api/d3d10/nf-d3d10-id3d10device-copyresource
	return D3D10CreateDeviceAndSwapChain1(pAdapter, DriverType, Software, Flags, D3D10_FEATURE_LEVEL_10_1, D3D10_1_SDK_VERSION, nullptr, nullptr, reinterpret_cast<ID3D10Device1 **>(ppDevice));
}

extern "C" HRESULT WINAPI D3D10CreateDevice1(IDXGIAdapter *pAdapter, D3D10_DRIVER_TYPE DriverType, HMODULE Software, UINT Flags, D3D10_FEATURE_LEVEL1 HardwareLevel, UINT SDKVersion, ID3D10Device1 **ppDevice)
{
	if (g_in_dxgi_runtime)
		return reshade::hooks::call(D3D10CreateDevice1)(pAdapter, DriverType, Software, Flags, HardwareLevel, SDKVersion, ppDevice);

	reshade::log::message(
		reshade::log::level::info,
		"Redirecting D3D10CreateDevice1(pAdapter = %p, DriverType = %d, Software = %p, Flags = %#x, HardwareLevel = %x, SDKVersion = %u, ppDevice = %p) ...",
		pAdapter, DriverType, Software, Flags, HardwareLevel, SDKVersion, ppDevice);
	reshade::log::message(reshade::log::level::info, "> Passing on to D3D10CreateDeviceAndSwapChain1:");

	return D3D10CreateDeviceAndSwapChain1(pAdapter, DriverType, Software, Flags, HardwareLevel, SDKVersion, nullptr, nullptr, ppDevice);
}

extern "C" HRESULT WINAPI D3D10CreateDeviceAndSwapChain(IDXGIAdapter *pAdapter, D3D10_DRIVER_TYPE DriverType, HMODULE Software, UINT Flags, UINT SDKVersion, DXGI_SWAP_CHAIN_DESC *pSwapChainDesc, IDXGISwapChain **ppSwapChain, ID3D10Device **ppDevice)
{
	if (g_in_dxgi_runtime)
		return reshade::hooks::call(D3D10CreateDeviceAndSwapChain)(pAdapter, DriverType, Software, Flags, SDKVersion, pSwapChainDesc, ppSwapChain, ppDevice);

	reshade::log::message(
		reshade::log::level::info,
		"Redirecting D3D10CreateDeviceAndSwapChain(pAdapter = %p, DriverType = %d, Software = %p, Flags = %#x, SDKVersion = %u, pSwapChainDesc = %p, ppSwapChain = %p, ppDevice = %p) ...",
		pAdapter, DriverType, Software, Flags, SDKVersion, pSwapChainDesc, ppSwapChain, ppDevice);
	reshade::log::message(reshade::log::level::info, "> Passing on to D3D10CreateDeviceAndSwapChain1.");

	reshade::hooks::ensure_export_module_loaded();

	LoadLibraryW(L"d3d10_1.dll");

	return D3D10CreateDeviceAndSwapChain1(pAdapter, DriverType, Software, Flags, D3D10_FEATURE_LEVEL_10_1, D3D10_1_SDK_VERSION, pSwapChainDesc, ppSwapChain, reinterpret_cast<ID3D10Device1 **>(ppDevice));
}

extern "C" HRESULT WINAPI D3D10CreateDeviceAndSwapChain1(IDXGIAdapter *pAdapter, D3D10_DRIVER_TYPE DriverType, HMODULE Software, UINT Flags, D3D10_FEATURE_LEVEL1 HardwareLevel, UINT SDKVersion, DXGI_SWAP_CHAIN_DESC *pSwapChainDesc, IDXGISwapChain **ppSwapChain, ID3D10Device1 **ppDevice)
{
	const auto trampoline = reshade::hooks::call(D3D10CreateDeviceAndSwapChain1);

	// Pass on unmodified in case this called from within 'CDXGISwapChain::EnsureChildDeviceInternal', which indicates that the DXGI runtime is trying to create an internal device, which should not be hooked
	if (g_in_dxgi_runtime)
		return trampoline(pAdapter, DriverType, Software, Flags, HardwareLevel, SDKVersion, pSwapChainDesc, ppSwapChain, ppDevice);

	reshade::log::message(
		reshade::log::level::info,
		"Redirecting D3D10CreateDeviceAndSwapChain1(pAdapter = %p, DriverType = %d, Software = %p, Flags = %#x, HardwareLevel = %x, SDKVersion = %u, pSwapChainDesc = %p, ppSwapChain = %p, ppDevice = %p) ...",
		pAdapter, DriverType, Software, Flags, HardwareLevel, SDKVersion, pSwapChainDesc, ppSwapChain, ppDevice);

	com_ptr<DXGIAdapter> adapter_proxy;
	if (pAdapter &&
		SUCCEEDED(pAdapter->QueryInterface(&adapter_proxy)))
		pAdapter = adapter_proxy->_orig;

#ifndef NDEBUG
	// Remove flag that prevents turning on the debug layer
	Flags &= ~D3D10_CREATE_DEVICE_PREVENT_ALTERING_LAYER_SETTINGS_FROM_REGISTRY;
#endif

#if RESHADE_ADDON >= 2
	if (ppDevice != nullptr)
	{
		reshade::load_addons();

		uint32_t api_version = static_cast<uint32_t>(HardwareLevel);
		if (reshade::invoke_addon_event<reshade::addon_event::create_device>(reshade::api::device_api::d3d10, api_version))
		{
			HardwareLevel = static_cast<D3D10_FEATURE_LEVEL1>(api_version);
		}
	}
#endif

	// This may call 'D3D11CreateDeviceAndSwapChain' internally, so to avoid duplicated hooks, set the flag that forces it to return early
	g_in_dxgi_runtime = true;
	HRESULT hr = trampoline(pAdapter, DriverType, Software, Flags, HardwareLevel, SDKVersion, nullptr, nullptr, ppDevice);
	g_in_dxgi_runtime = false;

	// Skip calls that only check feature level support
	if (ppDevice == nullptr)
	{
		assert(ppSwapChain == nullptr);
		return hr;
	}

	if (FAILED(hr))
	{
#if RESHADE_ADDON >= 2
		reshade::unload_addons();
#endif

		reshade::log::message(reshade::log::level::warning, "D3D10CreateDeviceAndSwapChain1 failed with error code %s.", reshade::log::hr_to_string(hr).c_str());
		return hr;
	}

	ID3D10Device1 *&device = *ppDevice;
	// Query for the DXGI device since we need to reference it in the proxy device
	com_ptr<IDXGIDevice1> dxgi_device;
	hr = device->QueryInterface(&dxgi_device);
	assert(SUCCEEDED(hr));

	com_ptr<IDXGIFactory> factory;
	com_ptr<IDXGIAdapter> adapter;
	if (adapter_proxy == nullptr)
	{
		// Fall back to the same adapter as the device if it was not explicitly specified in the argument list
		hr = dxgi_device->GetAdapter(&adapter);
		assert(SUCCEEDED(hr)); // Lets just assume this works =)
		hr = adapter->GetParent(IID_PPV_ARGS(&factory));
		assert(SUCCEEDED(hr));

		// Only create proxy factory when not using vtable hooking for 'IDXGIFactory::CreateSwapChain'
		if (!reshade::hooks::is_hooked(reshade::hooks::vtable_from_instance(factory.get()) + 10))
		{
			factory = com_ptr<IDXGIFactory>(DXGIFactory::wrap(factory.release()), true);
			adapter = com_ptr<IDXGIAdapter>(DXGIAdapter::wrap(factory.get(), adapter.release()), true);
		}
	}
	else
	{
		hr = adapter_proxy->GetParent(IID_PPV_ARGS(&factory));
		assert(SUCCEEDED(hr));

		adapter = std::move(reinterpret_cast<com_ptr<IDXGIAdapter> &>(adapter_proxy));
	}

	// Create device proxy unless this is a software device
	D3D10Device *device_proxy = nullptr;
	if (DriverType == D3D10_DRIVER_TYPE_WARP || DriverType == D3D10_DRIVER_TYPE_REFERENCE)
	{
		reshade::log::message(reshade::log::level::warning, "Skipping device because the driver type is 'D3D_DRIVER_TYPE_WARP' or 'D3D_DRIVER_TYPE_REFERENCE'.");
	}
	else
	{
		device_proxy = D3D10Device::wrap(adapter.get(), dxgi_device.get(), device);

		// Change device to proxy for swap chain creation below
		device = device_proxy;
	}

	// Swap chain creation is piped through the 'IDXGIFactory::CreateSwapChain' function hook
	if (pSwapChainDesc != nullptr)
	{
		assert(ppSwapChain != nullptr);

		reshade::log::message(reshade::log::level::info, "Calling IDXGIFactory::CreateSwapChain:");

		hr = factory->CreateSwapChain(device, pSwapChainDesc, ppSwapChain);
	}

#if RESHADE_ADDON >= 2
	// Device proxy was created at this point, which increased the add-on manager reference count, so can release the reference added above again
	reshade::unload_addons();
#endif

	if (SUCCEEDED(hr))
	{
		if (device_proxy != nullptr)
		{
#if RESHADE_VERBOSE_LOG
			reshade::log::message(
				reshade::log::level::debug,
				"Returning ID3D10Device1 object %p (%p) and IDXGIDevice1 object %p (%p).",
				static_cast<ID3D10Device *>(device_proxy), device_proxy->_orig,
				static_cast<IDXGIDevice1 *>(device_proxy), static_cast<DXGIDevice *>(device_proxy)->_orig);
#endif
		}
	}
	else
	{
		// Swap chain creation failed, so do clean up
		device->Release();
		device = nullptr;
	}

	return hr;
}

extern "C" HRESULT WINAPI D3D10CreateBlob(SIZE_T NumBytes, LPD3D10BLOB *ppBuffer)
{
	return reshade::hooks::call(D3D10CreateBlob)(NumBytes, ppBuffer);
}

extern "C" HRESULT WINAPI D3D10CreateEffectFromMemory(void *pData, SIZE_T DataLength, UINT FXFlags, ID3D10Device *pDevice, ID3D10EffectPool *pEffectPool, ID3D10Effect **ppEffect)
{
	return reshade::hooks::call(D3D10CreateEffectFromMemory)(pData, DataLength, FXFlags, pDevice, pEffectPool, ppEffect);
}

extern "C" HRESULT WINAPI D3D10CreateEffectPoolFromMemory(void *pData, SIZE_T DataLength, UINT FXFlags, ID3D10Device *pDevice, ID3D10EffectPool **ppEffectPool)
{
	return reshade::hooks::call(D3D10CreateEffectPoolFromMemory)(pData, DataLength, FXFlags, pDevice, ppEffectPool);
}

extern "C" HRESULT WINAPI D3D10CompileEffectFromMemory(void *pData, SIZE_T DataLength, LPCSTR pSrcFileName, CONST D3D10_SHADER_MACRO *pDefines, ID3D10Include *pInclude, UINT HLSLFlags, UINT FXFlags, ID3D10Blob **ppCompiledEffect, ID3D10Blob **ppErrors)
{
	return reshade::hooks::call(D3D10CompileEffectFromMemory)(pData, DataLength, pSrcFileName, pDefines, pInclude, HLSLFlags, FXFlags, ppCompiledEffect, ppErrors);
}

extern "C" HRESULT WINAPI D3D10CompileShader(LPCSTR pSrcData, SIZE_T SrcDataSize, LPCSTR pFileName, CONST D3D10_SHADER_MACRO *pDefines, LPD3D10INCLUDE pInclude, LPCSTR pFunctionName, LPCSTR pProfile, UINT Flags, ID3D10Blob **ppShader, ID3D10Blob **ppErrorMsgs)
{
	return reshade::hooks::call(D3D10CompileShader)(pSrcData, SrcDataSize, pFileName, pDefines, pInclude, pFunctionName, pProfile, Flags, ppShader, ppErrorMsgs);
}

extern "C" HRESULT WINAPI D3D10DisassembleEffect(ID3D10Effect *pEffect, BOOL EnableColorCode, ID3D10Blob **ppDisassembly)
{
	return reshade::hooks::call(D3D10DisassembleEffect)(pEffect, EnableColorCode, ppDisassembly);
}

extern "C" HRESULT WINAPI D3D10DisassembleShader(CONST void *pShader, SIZE_T BytecodeLength, BOOL EnableColorCode, LPCSTR pComments, ID3D10Blob **ppDisassembly)
{
	return reshade::hooks::call(D3D10DisassembleShader)(pShader, BytecodeLength, EnableColorCode, pComments, ppDisassembly);
}

extern "C" LPCSTR  WINAPI D3D10GetPixelShaderProfile(ID3D10Device *pDevice)
{
	return reshade::hooks::call(D3D10GetPixelShaderProfile)(pDevice);
}

extern "C" LPCSTR  WINAPI D3D10GetVertexShaderProfile(ID3D10Device *pDevice)
{
	return reshade::hooks::call(D3D10GetVertexShaderProfile)(pDevice);
}

extern "C" LPCSTR  WINAPI D3D10GetGeometryShaderProfile(ID3D10Device *pDevice)
{
	return reshade::hooks::call(D3D10GetGeometryShaderProfile)(pDevice);
}

extern "C" HRESULT WINAPI D3D10ReflectShader(CONST void *pShaderBytecode, SIZE_T BytecodeLength, ID3D10ShaderReflection **ppReflector)
{
	return reshade::hooks::call(D3D10ReflectShader)(pShaderBytecode, BytecodeLength, ppReflector);
}

extern "C" HRESULT WINAPI D3D10PreprocessShader(LPCSTR pSrcData, SIZE_T SrcDataSize, LPCSTR pFileName, CONST D3D10_SHADER_MACRO *pDefines, LPD3D10INCLUDE pInclude, ID3D10Blob **ppShaderText, ID3D10Blob **ppErrorMsgs)
{
	return reshade::hooks::call(D3D10PreprocessShader)(pSrcData, SrcDataSize, pFileName, pDefines, pInclude, ppShaderText, ppErrorMsgs);
}

extern "C" HRESULT WINAPI D3D10GetInputSignatureBlob(CONST void *pShaderBytecode, SIZE_T BytecodeLength, ID3D10Blob **ppSignatureBlob)
{
	return reshade::hooks::call(D3D10GetInputSignatureBlob)(pShaderBytecode, BytecodeLength, ppSignatureBlob);
}

extern "C" HRESULT WINAPI D3D10GetOutputSignatureBlob(CONST void *pShaderBytecode, SIZE_T BytecodeLength, ID3D10Blob **ppSignatureBlob)
{
	return reshade::hooks::call(D3D10GetOutputSignatureBlob)(pShaderBytecode, BytecodeLength, ppSignatureBlob);
}

extern "C" HRESULT WINAPI D3D10GetInputAndOutputSignatureBlob(CONST void *pShaderBytecode, SIZE_T BytecodeLength, ID3D10Blob **ppSignatureBlob)
{
	return reshade::hooks::call(D3D10GetInputAndOutputSignatureBlob)(pShaderBytecode, BytecodeLength, ppSignatureBlob);
}

extern "C" HRESULT WINAPI D3D10GetShaderDebugInfo(CONST void *pShaderBytecode, SIZE_T BytecodeLength, ID3D10Blob **ppDebugInfo)
{
	return reshade::hooks::call(D3D10GetShaderDebugInfo)(pShaderBytecode, BytecodeLength, ppDebugInfo);
}
