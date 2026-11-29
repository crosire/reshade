/*
 * Copyright (C) 2022 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause OR MIT
 */

#include "d3d11_device.hpp"
#include "d3d11on12_device.hpp"
#include "d3d12/d3d12_device.hpp"
#include "d3d12/d3d12_command_queue.hpp"
#include "d3d11_impl_type_convert.hpp"
#include "d3d12/d3d12_impl_type_convert.hpp"
#include "dll_log.hpp"
#if RESHADE_ADDON
#include "com_utils.hpp"
#include "addon_manager.hpp"
#endif

using reshade::d3d11::to_handle;

D3D11On12Device::D3D11On12Device(D3D11Device *device_11, D3D12Device *device_12, ID3D11On12Device *original) :
	_orig(original),
	_parent_device_11(device_11),
	_parent_device_12(device_12)
{
	assert(_orig != nullptr && _parent_device_11 != nullptr && _parent_device_12 != nullptr);

	_parent_device_12->AddRef();
}
D3D11On12Device::~D3D11On12Device()
{
	_parent_device_12->Release();
}

bool D3D11On12Device::check_and_upgrade_interface(REFIID riid)
{
	static constexpr IID iid_lookup[] = {
		__uuidof(ID3D11On12Device),
		__uuidof(ID3D11On12Device1),
		__uuidof(ID3D11On12Device2),
	};

	for (unsigned short version = 0; version < std::size(iid_lookup); ++version)
	{
		if (riid != iid_lookup[version])
			continue;

		if (version > _interface_version)
		{
			IUnknown *new_interface = nullptr;
			if (FAILED(_orig->QueryInterface(riid, reinterpret_cast<void **>(&new_interface))))
				return false;
#if RESHADE_VERBOSE_LOG
			reshade::log::message(reshade::log::level::debug, "Upgrading ID3D11On12Device%hu object %p to ID3D11On12Device%hu.", _interface_version, this, version);
#endif
			_orig->Release();
			_orig = static_cast<ID3D11On12Device *>(new_interface);
			_interface_version = version;
		}

		return true;
	}

	return false;
}

HRESULT STDMETHODCALLTYPE D3D11On12Device::QueryInterface(REFIID riid, void **ppvObj)
{
	if (ppvObj == nullptr)
		return E_POINTER;

	// IUnknown is handled by D3D11Device
	if (check_and_upgrade_interface(riid))
	{
		AddRef();
		*ppvObj = this;
		return S_OK;
	}

	return _parent_device_11->QueryInterface(riid, ppvObj);
}
ULONG   STDMETHODCALLTYPE D3D11On12Device::AddRef()
{
	return _parent_device_11->AddRef();
}
ULONG   STDMETHODCALLTYPE D3D11On12Device::Release()
{
	return _parent_device_11->Release();
}

HRESULT STDMETHODCALLTYPE D3D11On12Device::CreateWrappedResource(IUnknown *pResource12, const D3D11_RESOURCE_FLAGS *pFlags11, D3D12_RESOURCE_STATES InState, D3D12_RESOURCE_STATES OutState, REFIID riid, void **ppResource11)
{
	const HRESULT hr = _orig->CreateWrappedResource(pResource12, pFlags11, InState, OutState, riid, ppResource11);
	if (SUCCEEDED(hr))
	{
		assert(ppResource11 != nullptr && *ppResource11 != nullptr);

#if RESHADE_ADDON
		// The object may be an 'IDXGIResource' interface, which is a different pointer than 'ID3D11Resource', so need to query it first
		ID3D11Resource *resource = nullptr;
		reshade::api::resource_desc desc;

		if (com_ptr<ID3D11Buffer> buffer_resource;
			SUCCEEDED(static_cast<IUnknown *>(*ppResource11)->QueryInterface(&buffer_resource)))
		{
			D3D11_BUFFER_DESC internal_desc;
			buffer_resource->GetDesc(&internal_desc);
			desc = reshade::d3d11::convert_resource_desc(internal_desc);
			resource = buffer_resource.get();
		}
		else
		if (com_ptr<ID3D11Texture1D> texture1d_resource;
			SUCCEEDED(static_cast<IUnknown *>(*ppResource11)->QueryInterface(&texture1d_resource)))
		{
			D3D11_TEXTURE1D_DESC internal_desc;
			texture1d_resource->GetDesc(&internal_desc);
			desc = reshade::d3d11::convert_resource_desc(internal_desc);
			resource = texture1d_resource.get();
		}
		else
		if (com_ptr<ID3D11Texture2D> texture2d_resource;
			SUCCEEDED(static_cast<IUnknown *>(*ppResource11)->QueryInterface(&texture2d_resource)))
		{
			D3D11_TEXTURE2D_DESC internal_desc;
			texture2d_resource->GetDesc(&internal_desc);
			desc = reshade::d3d11::convert_resource_desc(internal_desc);
			resource = texture2d_resource.get();
		}
		else
		if (com_ptr<ID3D11Texture3D> texture3d_resource;
			SUCCEEDED(static_cast<IUnknown *>(*ppResource11)->QueryInterface(&texture3d_resource)))
		{
			D3D11_TEXTURE3D_DESC internal_desc;
			texture3d_resource->GetDesc(&internal_desc);
			desc = reshade::d3d11::convert_resource_desc(internal_desc);
			resource = texture3d_resource.get();
		}

		if (resource != nullptr)
		{
			reshade::invoke_addon_event<reshade::addon_event::init_resource>(_parent_device_11, desc, nullptr, reshade::d3d12::convert_resource_states_to_usage(InState), to_handle(resource));

			if (reshade::has_addon_event<reshade::addon_event::destroy_resource>())
			{
				register_destruction_callback_d3dx(resource, [device = _parent_device_11, resource]() {
					reshade::invoke_addon_event<reshade::addon_event::destroy_resource>(device, to_handle(resource));
				});
			}
		}
#endif
	}
#if RESHADE_VERBOSE_LOG
	else
	{
		reshade::log::message(reshade::log::level::warning, "ID3D11On12Device::CreateWrappedResource failed with error code %s.", reshade::log::hr_to_string(hr).c_str());
	}
#endif

	return hr;
}
void    STDMETHODCALLTYPE D3D11On12Device::ReleaseWrappedResources(ID3D11Resource *const *ppResources, UINT NumResources)
{
	_orig->ReleaseWrappedResources(ppResources, NumResources);
}
void    STDMETHODCALLTYPE D3D11On12Device::AcquireWrappedResources(ID3D11Resource *const *ppResources, UINT NumResources)
{
	_orig->AcquireWrappedResources(ppResources, NumResources);
}

HRESULT STDMETHODCALLTYPE D3D11On12Device::GetD3D12Device(REFIID riid, void **ppvDevice)
{
	assert(_interface_version >= 1);

	return _parent_device_12->QueryInterface(riid, ppvDevice);
}

HRESULT STDMETHODCALLTYPE D3D11On12Device::UnwrapUnderlyingResource(ID3D11Resource *pResource11, ID3D12CommandQueue *pCommandQueue, REFIID riid, void **ppvResource12)
{
	if (com_ptr<D3D12CommandQueue> command_queue_proxy;
		pCommandQueue &&
		SUCCEEDED(pCommandQueue->QueryInterface(&command_queue_proxy)))
		pCommandQueue = command_queue_proxy->_orig;

	assert(_interface_version >= 2);

	return static_cast<ID3D11On12Device2 *>(_orig)->UnwrapUnderlyingResource(pResource11, pCommandQueue, riid, ppvResource12);
}
HRESULT STDMETHODCALLTYPE D3D11On12Device::ReturnUnderlyingResource(ID3D11Resource *pResource11, UINT NumSync, UINT64 *pSignalValues, ID3D12Fence **ppFences)
{
	assert(_interface_version >= 2);

	return static_cast<ID3D11On12Device2 *>(_orig)->ReturnUnderlyingResource(pResource11, NumSync, pSignalValues, ppFences);
}
