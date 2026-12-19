/*
 * Copyright (C) 2025 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause OR MIT
 */

#include "dxgi_factory.hpp"
#include "dxgi_adapter.hpp"
#include "dll_log.hpp"
#include "com_ptr.hpp"
#include "com_utils.hpp"
#include <mutex>

extern std::recursive_mutex g_dxgi_adapter_mutex;

DXGIFactory::DXGIFactory(IDXGIFactory *original) :
	_orig(original)
{
	assert(_orig != nullptr);

	// Add proxy object to the private data, so that it can be retrieved again when only the original is available
	DXGIFactory *const factory_proxy = this;
	_orig->SetPrivateData(__uuidof(DXGIFactory), sizeof(factory_proxy), &factory_proxy);
}
DXGIFactory::~DXGIFactory()
{
	// Remove pointer to this proxy object from the private data
	_orig->SetPrivateData(__uuidof(DXGIFactory), 0, nullptr);
}

DXGIFactory *DXGIFactory::wrap(IUnknown *original, REFIID riid)
{
	assert(original != nullptr);

	unsigned short version;
	if (!check_interface(riid, version))
	{
#if RESHADE_VERBOSE_LOG
		reshade::log::message(reshade::log::level::warning, "Unknown interface %s for IDXGIFactory object %p.", reshade::log::iid_to_string(riid).c_str(), original);
#endif
		return nullptr;
	}

	com_ptr<IDXGIFactory> factory;
	if (version == 0)
	{
		if (FAILED(original->QueryInterface(&factory)))
			return nullptr;
	}
	else
	{
		factory.reset(static_cast<IDXGIFactory *>(original));
	}

	const std::unique_lock<std::recursive_mutex> lock(g_dxgi_adapter_mutex);

	DXGIFactory *factory_proxy = get_private_pointer_d3dx<DXGIFactory>(factory.get());
	if (factory_proxy && factory_proxy->_orig == factory)
		InterlockedIncrement(&factory_proxy->_ref);
	else
		factory_proxy = new DXGIFactory(factory.get());

	factory_proxy->check_and_upgrade_interface(riid);

	return factory_proxy;
}

bool DXGIFactory::check_interface(REFIID riid, unsigned short &version)
{
	version = 0;

	if (riid == __uuidof(DXGIFactory) ||
		riid == __uuidof(IUnknown) ||
		riid == __uuidof(IDXGIObject))
		return true;

	static constexpr IID iid_lookup[] = {
		__uuidof(IDXGIFactory),  // {7B7166EC-21C7-44AE-B21A-C9AE321AE369}
		__uuidof(IDXGIFactory1), // {770AAE78-F26F-4DBA-A829-253C83D1B387}
		__uuidof(IDXGIFactory2), // {50C83A1C-E072-4C48-87B0-3630FA36A6D0}
		__uuidof(IDXGIFactory3), // {25483823-CD46-4C7D-86CA-47AA95B837BD}
		__uuidof(IDXGIFactory4), // {1BC6EA02-EF36-464F-BF0C-21CA39E5168A}
		__uuidof(IDXGIFactory5), // {7632E1f5-EE65-4DCA-87FD-84CD75F8838D}
		__uuidof(IDXGIFactory6), // {C1B6694F-FF09-44A9-B03C-77900A0A1D17}
		__uuidof(IDXGIFactory7), // {A4966EED-76DB-44DA-84C1-EE9A7AFB20A8}
	};

	for (; version < std::size(iid_lookup); ++version)
		if (riid == iid_lookup[version])
			return true;

	return false;
}

bool DXGIFactory::check_and_upgrade_interface(REFIID riid)
{
	unsigned short version;
	if (check_interface(riid, version))
	{
		if (version > _interface_version)
		{
			IUnknown *new_interface = nullptr;
			if (FAILED(_orig->QueryInterface(riid, reinterpret_cast<void **>(&new_interface))))
				return false;
#if RESHADE_VERBOSE_LOG
			reshade::log::message(reshade::log::level::debug, "Upgrading IDXGIFactory%hu object %p to IDXGIFactory%hu.", _interface_version, this, version);
#endif
			_orig->Release();
			_orig = static_cast<IDXGIFactory *>(new_interface);
			_interface_version = version;
		}

		return true;
	}

	return false;
}

HRESULT STDMETHODCALLTYPE DXGIFactory::QueryInterface(REFIID riid, void **ppvObj)
{
	if (ppvObj == nullptr)
		return E_POINTER;

	if (check_and_upgrade_interface(riid))
	{
		AddRef();
		*ppvObj = this;
		return S_OK;
	}

	// Interface ID to query the original object from a proxy object
	if (riid == IID_UnwrappedObject)
	{
		_orig->AddRef();
		*ppvObj = _orig;
		return S_OK;
	}

	return _orig->QueryInterface(riid, ppvObj);
}
ULONG   STDMETHODCALLTYPE DXGIFactory::AddRef()
{
	_orig->AddRef();
	return InterlockedIncrement(&_ref);
}
ULONG   STDMETHODCALLTYPE DXGIFactory::Release()
{
	// Avoid locking when this does not yet release the last reference
	if (LONG ref_prev = _ref, ref = ref_prev - 1; ref > 0 && InterlockedCompareExchange(&_ref, ref, ref_prev) == ref_prev)
	{
		_orig->Release();
		return ref;
	}

	const std::unique_lock<std::recursive_mutex> lock(g_dxgi_adapter_mutex);

	const ULONG ref = InterlockedDecrement(&_ref);
	if (ref != 0)
	{
		_orig->Release();
		return ref;
	}

	const auto orig = _orig;
	const auto interface_version = _interface_version;
#if RESHADE_VERBOSE_LOG
	reshade::log::message(reshade::log::level::debug, "Destroying IDXGIFactory%hu object %p (%p).", interface_version, this, orig);
#endif
	delete this;

	const ULONG ref_orig = orig->Release();
	if (ref_orig > 1) // One reference can still be held by a DXGI device
		reshade::log::message(reshade::log::level::warning, "Reference count for IDXGIFactory%hu object %p (%p) is inconsistent (%lu).", interface_version, this, orig, ref_orig);
	return 0;
}

HRESULT STDMETHODCALLTYPE DXGIFactory::SetPrivateData(REFGUID Name, UINT DataSize, const void *pData)
{
	return _orig->SetPrivateData(Name, DataSize, pData);
}
HRESULT STDMETHODCALLTYPE DXGIFactory::SetPrivateDataInterface(REFGUID Name, const IUnknown *pUnknown)
{
	return _orig->SetPrivateDataInterface(Name, pUnknown);
}
HRESULT STDMETHODCALLTYPE DXGIFactory::GetPrivateData(REFGUID Name, UINT *pDataSize, void *pData)
{
	return _orig->GetPrivateData(Name, pDataSize, pData);
}
HRESULT STDMETHODCALLTYPE DXGIFactory::GetParent(REFIID riid, void **ppParent)
{
	return _orig->GetParent(riid, ppParent);
}

HRESULT STDMETHODCALLTYPE DXGIFactory::EnumAdapters(UINT Adapter, IDXGIAdapter **ppAdapter)
{
#if RESHADE_VERBOSE_LOG
	reshade::log::message(
		reshade::log::level::info,
		"Redirecting IDXGIFactory::EnumAdapters(this = %p, Adapter = %u, ppAdapter = %p) ...",
		this, Adapter, ppAdapter);
#endif

	const HRESULT hr = _orig->EnumAdapters(Adapter, ppAdapter);
	if (SUCCEEDED(hr))
	{
		if (const auto adapter_proxy = DXGIAdapter::wrap(this, *ppAdapter))
		{
			*ppAdapter = adapter_proxy;
		}
	}

	return hr;
}
HRESULT STDMETHODCALLTYPE DXGIFactory::MakeWindowAssociation(HWND WindowHandle, UINT Flags)
{
	return _orig->MakeWindowAssociation(WindowHandle, Flags);
}
HRESULT STDMETHODCALLTYPE DXGIFactory::GetWindowAssociation(HWND *pWindowHandle)
{
	return _orig->GetWindowAssociation(pWindowHandle);
}
HRESULT STDMETHODCALLTYPE DXGIFactory::CreateSwapChain(IUnknown *pDevice, DXGI_SWAP_CHAIN_DESC *pDesc, IDXGISwapChain **ppSwapChain)
{
	return IDXGIFactory_CreateSwapChain_Impl(this, pDevice, pDesc, ppSwapChain,
		[](IDXGIFactory *pFactory, IUnknown *pDevice, DXGI_SWAP_CHAIN_DESC *pDesc, IDXGISwapChain **ppSwapChain) -> HRESULT {
			return static_cast<DXGIFactory *>(pFactory)->_orig->CreateSwapChain(pDevice, pDesc, ppSwapChain);
		});
}
HRESULT STDMETHODCALLTYPE DXGIFactory::CreateSoftwareAdapter(HMODULE Module, IDXGIAdapter **ppAdapter)
{
	return _orig->CreateSoftwareAdapter(Module, ppAdapter);
}

HRESULT STDMETHODCALLTYPE DXGIFactory::EnumAdapters1(UINT Adapter, IDXGIAdapter1 **ppAdapter)
{
	assert(_interface_version >= 1);

#if RESHADE_VERBOSE_LOG
	reshade::log::message(
		reshade::log::level::info,
		"Redirecting IDXGIFactory1::EnumAdapters1(this = %p, Adapter = %u, ppAdapter = %p) ...",
		this, Adapter, ppAdapter);
#endif

	const HRESULT hr = static_cast<IDXGIFactory1 *>(_orig)->EnumAdapters1(Adapter, ppAdapter);
	if (SUCCEEDED(hr))
	{
		if (const auto adapter_proxy = DXGIAdapter::wrap(this, *ppAdapter, __uuidof(**ppAdapter)))
		{
			*ppAdapter = adapter_proxy;
		}
	}

	return hr;
}
BOOL    STDMETHODCALLTYPE DXGIFactory::IsCurrent()
{
	assert(_interface_version >= 1);

	return static_cast<IDXGIFactory1 *>(_orig)->IsCurrent();
}

BOOL    STDMETHODCALLTYPE DXGIFactory::IsWindowedStereoEnabled()
{
	assert(_interface_version >= 2);

	return static_cast<IDXGIFactory2 *>(_orig)->IsWindowedStereoEnabled();
}
HRESULT STDMETHODCALLTYPE DXGIFactory::CreateSwapChainForHwnd(IUnknown *pDevice, HWND hWnd, const DXGI_SWAP_CHAIN_DESC1 *pDesc, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *pFullscreenDesc, IDXGIOutput *pRestrictToOutput, IDXGISwapChain1 **ppSwapChain)
{
	assert(_interface_version >= 2);

	return IDXGIFactory2_CreateSwapChainForHwnd_Impl(this, pDevice, hWnd, pDesc, pFullscreenDesc, pRestrictToOutput, ppSwapChain,
		[](IDXGIFactory2 *pFactory, IUnknown *pDevice, HWND hWnd, const DXGI_SWAP_CHAIN_DESC1 *pDesc, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *pFullscreenDesc, IDXGIOutput *pRestrictToOutput, IDXGISwapChain1 **ppSwapChain) -> HRESULT {
			return static_cast<IDXGIFactory2 *>(static_cast<DXGIFactory *>(pFactory)->_orig)->CreateSwapChainForHwnd(pDevice, hWnd, pDesc, pFullscreenDesc, pRestrictToOutput, ppSwapChain);
		});
}
HRESULT STDMETHODCALLTYPE DXGIFactory::CreateSwapChainForCoreWindow(IUnknown *pDevice, IUnknown *pWindow, const DXGI_SWAP_CHAIN_DESC1 *pDesc, IDXGIOutput *pRestrictToOutput, IDXGISwapChain1 **ppSwapChain)
{
	assert(_interface_version >= 2);

	return IDXGIFactory2_CreateSwapChainForCoreWindow_Impl(this, pDevice, pWindow, pDesc, pRestrictToOutput, ppSwapChain,
		[](IDXGIFactory2 *pFactory, IUnknown *pDevice, IUnknown *pWindow, const DXGI_SWAP_CHAIN_DESC1 *pDesc, IDXGIOutput *pRestrictToOutput, IDXGISwapChain1 **ppSwapChain) -> HRESULT {
			return static_cast<IDXGIFactory2 *>(static_cast<DXGIFactory *>(pFactory)->_orig)->CreateSwapChainForCoreWindow(pDevice, pWindow, pDesc, pRestrictToOutput, ppSwapChain);
		});
}
HRESULT STDMETHODCALLTYPE DXGIFactory::GetSharedResourceAdapterLuid(HANDLE hResource, LUID *pLuid)
{
	assert(_interface_version >= 2);

	return static_cast<IDXGIFactory2 *>(_orig)->GetSharedResourceAdapterLuid(hResource, pLuid);
}
HRESULT STDMETHODCALLTYPE DXGIFactory::RegisterStereoStatusWindow(HWND WindowHandle, UINT wMsg, DWORD *pdwCookie)
{
	assert(_interface_version >= 2);

	return static_cast<IDXGIFactory2 *>(_orig)->RegisterStereoStatusWindow(WindowHandle, wMsg, pdwCookie);
}
HRESULT STDMETHODCALLTYPE DXGIFactory::RegisterStereoStatusEvent(HANDLE hEvent, DWORD *pdwCookie)
{
	assert(_interface_version >= 2);

	return static_cast<IDXGIFactory2 *>(_orig)->RegisterStereoStatusEvent(hEvent, pdwCookie);
}
void    STDMETHODCALLTYPE DXGIFactory::UnregisterStereoStatus(DWORD dwCookie)
{
	assert(_interface_version >= 2);

	static_cast<IDXGIFactory2 *>(_orig)->UnregisterStereoStatus(dwCookie);
}
HRESULT STDMETHODCALLTYPE DXGIFactory::RegisterOcclusionStatusWindow(HWND WindowHandle, UINT wMsg, DWORD *pdwCookie)
{
	assert(_interface_version >= 2);

	return static_cast<IDXGIFactory2 *>(_orig)->RegisterOcclusionStatusWindow(WindowHandle, wMsg, pdwCookie);
}
HRESULT STDMETHODCALLTYPE DXGIFactory::RegisterOcclusionStatusEvent(HANDLE hEvent, DWORD *pdwCookie)
{
	assert(_interface_version >= 2);

	return static_cast<IDXGIFactory2 *>(_orig)->RegisterOcclusionStatusEvent(hEvent, pdwCookie);
}
void    STDMETHODCALLTYPE DXGIFactory::UnregisterOcclusionStatus(DWORD dwCookie)
{
	assert(_interface_version >= 2);

	static_cast<IDXGIFactory2 *>(_orig)->UnregisterOcclusionStatus(dwCookie);
}
HRESULT STDMETHODCALLTYPE DXGIFactory::CreateSwapChainForComposition(IUnknown *pDevice, const DXGI_SWAP_CHAIN_DESC1 *pDesc, IDXGIOutput *pRestrictToOutput, IDXGISwapChain1 **ppSwapChain)
{
	assert(_interface_version >= 2);

	return IDXGIFactory2_CreateSwapChainForComposition_Impl(this, pDevice, pDesc, pRestrictToOutput, ppSwapChain,
		[](IDXGIFactory2 *pFactory, IUnknown *pDevice, const DXGI_SWAP_CHAIN_DESC1 *pDesc, IDXGIOutput *pRestrictToOutput, IDXGISwapChain1 **ppSwapChain) -> HRESULT {
			return static_cast<IDXGIFactory2 *>(static_cast<DXGIFactory *>(pFactory)->_orig)->CreateSwapChainForComposition(pDevice, pDesc, pRestrictToOutput, ppSwapChain);
		});
}

UINT    STDMETHODCALLTYPE DXGIFactory::GetCreationFlags()
{
	assert(_interface_version >= 3);

	return static_cast<IDXGIFactory3 *>(_orig)->GetCreationFlags();
}

HRESULT STDMETHODCALLTYPE DXGIFactory::EnumAdapterByLuid(LUID AdapterLuid, REFIID riid, void **ppvAdapter)
{
	assert(_interface_version >= 4);

#if RESHADE_VERBOSE_LOG
	reshade::log::message(
		reshade::log::level::info,
		"Redirecting IDXGIFactory4::EnumAdapterByLuid(this = %p, AdapterLuid = %llx, riid = %s, ppvAdapter = %p) ...",
		this, reinterpret_cast<const LARGE_INTEGER &>(AdapterLuid).QuadPart, reshade::log::iid_to_string(riid).c_str(), ppvAdapter);
#endif

	const HRESULT hr = static_cast<IDXGIFactory4 *>(_orig)->EnumAdapterByLuid(AdapterLuid, riid, ppvAdapter);
	if (SUCCEEDED(hr))
	{
		if (const auto adapter_proxy = DXGIAdapter::wrap(this, static_cast<IUnknown *>(*ppvAdapter), riid))
		{
			*ppvAdapter = adapter_proxy;
		}
	}

	return hr;
}
HRESULT STDMETHODCALLTYPE DXGIFactory::EnumWarpAdapter(REFIID riid, void **ppvAdapter)
{
	assert(_interface_version >= 4);

	return static_cast<IDXGIFactory4 *>(_orig)->EnumWarpAdapter(riid, ppvAdapter);
}

HRESULT STDMETHODCALLTYPE DXGIFactory::CheckFeatureSupport(DXGI_FEATURE Feature, void *pFeatureSupportData, UINT FeatureSupportDataSize)
{
	assert(_interface_version >= 5);

	return static_cast<IDXGIFactory5 *>(_orig)->CheckFeatureSupport(Feature, pFeatureSupportData, FeatureSupportDataSize);
}

HRESULT STDMETHODCALLTYPE DXGIFactory::EnumAdapterByGpuPreference(UINT Adapter, DXGI_GPU_PREFERENCE GpuPreference, REFIID riid, void **ppvAdapter)
{
	assert(_interface_version >= 6);

#if RESHADE_VERBOSE_LOG
	reshade::log::message(
		reshade::log::level::info,
		"Redirecting IDXGIFactory6::EnumAdapterByGpuPreference(this = %p, Adapter = %u, GpuPreference = %d, riid = %s, ppvAdapter = %p) ...",
		this, Adapter, GpuPreference, reshade::log::iid_to_string(riid).c_str(), ppvAdapter);
#endif

	const HRESULT hr = static_cast<IDXGIFactory6 *>(_orig)->EnumAdapterByGpuPreference(Adapter, GpuPreference, riid, ppvAdapter);
	if (SUCCEEDED(hr))
	{
		if (const auto adapter_proxy = DXGIAdapter::wrap(this, static_cast<IUnknown *>(*ppvAdapter), riid))
		{
			*ppvAdapter = adapter_proxy;
		}
	}

	return hr;
}

HRESULT STDMETHODCALLTYPE DXGIFactory::RegisterAdaptersChangedEvent(HANDLE hEvent, DWORD *pdwCookie)
{
	assert(_interface_version >= 7);

	return static_cast<IDXGIFactory7 *>(_orig)->RegisterAdaptersChangedEvent(hEvent, pdwCookie);
}
HRESULT STDMETHODCALLTYPE DXGIFactory::UnregisterAdaptersChangedEvent(DWORD dwCookie)
{
	assert(_interface_version >= 7);

	return static_cast<IDXGIFactory7 *>(_orig)->UnregisterAdaptersChangedEvent(dwCookie);
}
