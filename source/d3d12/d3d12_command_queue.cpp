/*
 * Copyright (C) 2014 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause OR MIT
 */

#include "d3d12_device.hpp"
#include "d3d12_command_list.hpp"
#include "d3d12_command_queue.hpp"
#include "d3d12_command_queue_downlevel.hpp"
#include "dll_log.hpp"
#include "com_utils.hpp"
#if RESHADE_ADDON
#include "addon_manager.hpp"
#endif

D3D12CommandQueue::D3D12CommandQueue(D3D12Device *device, ID3D12CommandQueue *original) :
	command_queue_impl(device, original)
{
	assert(_orig != nullptr && _device != nullptr);

	// Explicitly add a reference to the device, to ensure it stays valid for the lifetime of this queue object
	static_cast<D3D12Device *>(_device)->AddRef();

#if RESHADE_ADDON
	reshade::invoke_addon_event<reshade::addon_event::init_command_queue>(this);
#endif
}
D3D12CommandQueue::~D3D12CommandQueue()
{
#if RESHADE_ADDON
	reshade::invoke_addon_event<reshade::addon_event::destroy_command_queue>(this);
#endif

	static_cast<D3D12Device *>(_device)->Release();
}

D3D12CommandQueue *D3D12CommandQueue::wrap(D3D12Device *device, IUnknown *original, REFIID riid)
{
	assert(original != nullptr);

	unsigned short version;
	if (!check_interface(riid, version))
	{
#if RESHADE_VERBOSE_LOG
		reshade::log::message(reshade::log::level::warning, "Unknown interface %s for ID3D12CommandQueue object %p.", reshade::log::iid_to_string(riid).c_str(), original);
#endif
		return nullptr;
	}

	com_ptr<ID3D12CommandQueue> command_queue;
	if (version == 0)
	{
		if (FAILED(original->QueryInterface(&command_queue)))
			return nullptr;
	}
	else
	{
		command_queue.reset(static_cast<ID3D12CommandQueue *>(original));
	}

	const auto command_queue_proxy = new D3D12CommandQueue(device, command_queue.get());
	command_queue_proxy->check_and_upgrade_interface(riid);

	return command_queue_proxy;
}

bool D3D12CommandQueue::check_interface(REFIID riid, unsigned short &version)
{
	version = 0;

	if (riid == __uuidof(D3D12CommandQueue) ||
		riid == __uuidof(IUnknown) || // This is the IID_IUnknown identity object
		riid == __uuidof(ID3D12Object) ||
		riid == __uuidof(ID3D12DeviceChild) ||
		riid == __uuidof(ID3D12Pageable))
		return true;

	static constexpr IID iid_lookup[] = {
		__uuidof(ID3D12CommandQueue),  // {0EC870A6-5D7E-4C22-8CFC-5BAAE07616ED}
		__uuidof(ID3D12CommandQueue1), // {3A3C3165-0EE7-4B8E-A0AF-6356B4c3BBB9}
	};

	for (; version < std::size(iid_lookup); ++version)
		if (riid == iid_lookup[version])
			return true;

	return false;
}

bool D3D12CommandQueue::check_and_upgrade_interface(REFIID riid)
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
			reshade::log::message(reshade::log::level::debug, "Upgrading ID3D12CommandQueue%hu object %p to ID3D12CommandQueue%hu.", _interface_version, this, version);
#endif
			_orig->Release();
			_orig = static_cast<ID3D12CommandQueue *>(new_interface);
			_interface_version = version;
		}

		return true;
	}

	return false;
}

HRESULT STDMETHODCALLTYPE D3D12CommandQueue::QueryInterface(REFIID riid, void **ppvObj)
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

	// Special case for d3d12on7
	if (riid == __uuidof(ID3D12CommandQueueDownlevel)) // {38A8C5EF-7CCB-4E81-914F-A6E9D072C494}
	{
		if (_downlevel == nullptr)
		{
			// Not a 'com_ptr' since D3D12CommandQueueDownlevel will take ownership
			ID3D12CommandQueueDownlevel *downlevel = nullptr;
			if (SUCCEEDED(_orig->QueryInterface(&downlevel)))
				_downlevel = new D3D12CommandQueueDownlevel(this, downlevel);
		}

		if (_downlevel == nullptr)
			return E_NOINTERFACE;

		_downlevel->AddRef();
		*ppvObj = _downlevel;
		return S_OK;
	}

	return _orig->QueryInterface(riid, ppvObj);
}
ULONG   STDMETHODCALLTYPE D3D12CommandQueue::AddRef()
{
	_orig->AddRef();
	return InterlockedIncrement(&_ref);
}
ULONG   STDMETHODCALLTYPE D3D12CommandQueue::Release()
{
	const ULONG ref = InterlockedDecrement(&_ref);
	if (ref != 0)
	{
		_orig->Release();
		return ref;
	}

	if (_downlevel != nullptr)
	{
		// Release the reference that was added when the downlevel interface was first queried in 'QueryInterface' above
		_downlevel->_orig->Release();
		delete _downlevel;
	}

	const auto device = static_cast<D3D12Device *>(_device);
	// Add a reference to the device, since the '~command_queue_impl' destructor still has to run with the device alive, and the release in '~D3D12CommandQueue' could otherwise destroy it already
	device->AddRef();

	const auto orig = _orig;
	const auto interface_version = _interface_version;
#if RESHADE_VERBOSE_LOG
	reshade::log::message(reshade::log::level::debug, "Destroying ID3D12CommandQueue%hu object %p (%p).", interface_version, this, orig);
#endif
	delete this;

	const ULONG ref_orig = orig->Release();
	if (ref_orig != 0) // Verify internal reference count
		reshade::log::message(reshade::log::level::warning, "Reference count for ID3D12CommandQueue%hu object %p (%p) is inconsistent (%lu).", interface_version, this, orig, ref_orig);

	// Release the reference to the device added above now that the queue implementation was destroyed and is no longer referencing it
	device->Release();
	return 0;
}

HRESULT STDMETHODCALLTYPE D3D12CommandQueue::GetPrivateData(REFGUID guid, UINT *pDataSize, void *pData)
{
	return _orig->GetPrivateData(guid, pDataSize, pData);
}
HRESULT STDMETHODCALLTYPE D3D12CommandQueue::SetPrivateData(REFGUID guid, UINT DataSize, const void *pData)
{
	return _orig->SetPrivateData(guid, DataSize, pData);
}
HRESULT STDMETHODCALLTYPE D3D12CommandQueue::SetPrivateDataInterface(REFGUID guid, const IUnknown *pData)
{
	return _orig->SetPrivateDataInterface(guid, pData);
}
HRESULT STDMETHODCALLTYPE D3D12CommandQueue::SetName(LPCWSTR Name)
{
	return _orig->SetName(Name);
}

HRESULT STDMETHODCALLTYPE D3D12CommandQueue::GetDevice(REFIID riid, void **ppvDevice)
{
	return static_cast<D3D12Device *>(_device)->QueryInterface(riid, ppvDevice);
}

void    STDMETHODCALLTYPE D3D12CommandQueue::UpdateTileMappings(ID3D12Resource *pResource, UINT NumResourceRegions, const D3D12_TILED_RESOURCE_COORDINATE *pResourceRegionStartCoordinates, const D3D12_TILE_REGION_SIZE *pResourceRegionSizes, ID3D12Heap *pHeap, UINT NumRanges, const D3D12_TILE_RANGE_FLAGS *pRangeFlags, const UINT *pHeapRangeStartOffsets, const UINT *pRangeTileCounts, D3D12_TILE_MAPPING_FLAGS Flags)
{
	_orig->UpdateTileMappings(pResource, NumResourceRegions, pResourceRegionStartCoordinates, pResourceRegionSizes, pHeap, NumRanges, pRangeFlags, pHeapRangeStartOffsets, pRangeTileCounts, Flags);
}
void    STDMETHODCALLTYPE D3D12CommandQueue::CopyTileMappings(ID3D12Resource *pDstResource, const D3D12_TILED_RESOURCE_COORDINATE *pDstRegionStartCoordinate, ID3D12Resource *pSrcResource, const D3D12_TILED_RESOURCE_COORDINATE *pSrcRegionStartCoordinate, const D3D12_TILE_REGION_SIZE *pRegionSize, D3D12_TILE_MAPPING_FLAGS Flags)
{
	_orig->CopyTileMappings(pDstResource, pDstRegionStartCoordinate, pSrcResource, pSrcRegionStartCoordinate, pRegionSize, Flags);
}
void    STDMETHODCALLTYPE D3D12CommandQueue::ExecuteCommandLists(UINT NumCommandLists, ID3D12CommandList *const *ppCommandLists)
{
	// Synchronize access to this command queue while events are invoked and the immediate command list may be accessed
	std::unique_lock<std::recursive_mutex> lock(_mutex);

	temp_mem<ID3D12CommandList *> command_lists(NumCommandLists);
	for (UINT i = 0; i < NumCommandLists; ++i)
	{
		assert(ppCommandLists != nullptr && ppCommandLists[i] != nullptr);

		if (com_ptr<D3D12GraphicsCommandList> command_list_proxy;
			SUCCEEDED(ppCommandLists[i]->QueryInterface(&command_list_proxy)))
		{
#if RESHADE_ADDON
			reshade::invoke_addon_event<reshade::addon_event::execute_command_list>(this, command_list_proxy.get());
#endif

			// Get original command list pointer from proxy object
			command_lists[i] = command_list_proxy->_orig;
		}
		else
		{
			// This can be a compute command list too, which have no proxy object
			command_lists[i] = ppCommandLists[i];
		}
	}

	flush_immediate_command_list();

	lock.unlock();

	_orig->ExecuteCommandLists(NumCommandLists, command_lists.p);

#if RESHADE_ADDON
	if (reshade::has_addon_event<reshade::addon_event::finish_execute_command_list>())
	{
		lock.lock();

		for (UINT i = 0; i < NumCommandLists; ++i)
		{
			if (com_ptr<D3D12GraphicsCommandList> command_list_proxy;
				SUCCEEDED(ppCommandLists[i]->QueryInterface(&command_list_proxy)))
			{
				reshade::invoke_addon_event<reshade::addon_event::finish_execute_command_list>(this, command_list_proxy.get());
			}
		}

		lock.unlock();
	}
#endif
}
void    STDMETHODCALLTYPE D3D12CommandQueue::SetMarker(UINT Metadata, const void *pData, UINT Size)
{
	_orig->SetMarker(Metadata, pData, Size);
}
void    STDMETHODCALLTYPE D3D12CommandQueue::BeginEvent(UINT Metadata, const void *pData, UINT Size)
{
	_orig->BeginEvent(Metadata, pData, Size);
}
void    STDMETHODCALLTYPE D3D12CommandQueue::EndEvent()
{
	_orig->EndEvent();
}
HRESULT STDMETHODCALLTYPE D3D12CommandQueue::Signal(ID3D12Fence *pFence, UINT64 Value)
{
	return _orig->Signal(pFence, Value);
}
HRESULT STDMETHODCALLTYPE D3D12CommandQueue::Wait(ID3D12Fence *pFence, UINT64 Value)
{
	return _orig->Wait(pFence, Value);
}
HRESULT STDMETHODCALLTYPE D3D12CommandQueue::GetTimestampFrequency(UINT64 *pFrequency)
{
	return _orig->GetTimestampFrequency(pFrequency);
}
HRESULT STDMETHODCALLTYPE D3D12CommandQueue::GetClockCalibration(UINT64 *pGpuTimestamp, UINT64 *pCpuTimestamp)
{
	return _orig->GetClockCalibration(pGpuTimestamp, pCpuTimestamp);
}
D3D12_COMMAND_QUEUE_DESC STDMETHODCALLTYPE D3D12CommandQueue::GetDesc()
{
	return _orig->GetDesc();
}

HRESULT STDMETHODCALLTYPE D3D12CommandQueue::SetProcessPriority(D3D12_COMMAND_QUEUE_PROCESS_PRIORITY Priority)
{
	assert(_interface_version >= 1);

	return static_cast<ID3D12CommandQueue1 *>(_orig)->SetProcessPriority(Priority);
}
HRESULT STDMETHODCALLTYPE D3D12CommandQueue::GetProcessPriority(D3D12_COMMAND_QUEUE_PROCESS_PRIORITY *pOutValue)
{
	assert(_interface_version >= 1);

	return static_cast<ID3D12CommandQueue1 *>(_orig)->GetProcessPriority(pOutValue);
}
HRESULT STDMETHODCALLTYPE D3D12CommandQueue::SetGlobalPriority(D3D12_COMMAND_QUEUE_GLOBAL_PRIORITY Priority)
{
	assert(_interface_version >= 1);

	return static_cast<ID3D12CommandQueue1 *>(_orig)->SetGlobalPriority(Priority);
}
HRESULT STDMETHODCALLTYPE D3D12CommandQueue::GetGlobalPriority(D3D12_COMMAND_QUEUE_GLOBAL_PRIORITY *pOutValue)
{
	assert(_interface_version >= 1);

	return static_cast<ID3D12CommandQueue1 *>(_orig)->GetGlobalPriority(pOutValue);
}
