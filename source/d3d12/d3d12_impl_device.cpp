/*
 * Copyright (C) 2021 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "d3d12_impl_device.hpp"
#include "d3d12_impl_command_queue.hpp"
#include "d3d12_impl_type_convert.hpp"
#include "d3d12_resource_call_vtable.inl"
#include "dll_log.hpp"
#include "dll_resources.hpp"
#include <cstring> // std::memcmp, std::memcpy, std::strlen
#include <algorithm> // std::copy_n, std::find, std::find_if, std::max, std::min
#include <utf8/unchecked.h>
#include <dxgi1_4.h>

extern bool is_windows7();

#ifndef _WIN64
// Make a bit more space for the heap index in descriptor handles, at the cost of less space for the descriptor index, due to overall limit of only 32-bit being available
constexpr size_t heap_index_start = 24;
#else
constexpr size_t heap_index_start = 28;
#endif

static auto adapter_from_device(ID3D12Device *device, DXGI_ADAPTER_DESC *adapter_desc) -> const com_ptr<IDXGIAdapter>
{
	auto CreateDXGIFactory1_orig = reinterpret_cast<decltype(&CreateDXGIFactory1)>(GetProcAddress(GetModuleHandleW(L"dxgi.dll"), "CreateDXGIFactory1"));
	if (reshade::hooks::is_hooked(CreateDXGIFactory1_orig))
		CreateDXGIFactory1_orig = reshade::hooks::call<decltype(&CreateDXGIFactory1)>(nullptr, CreateDXGIFactory1_orig);
	assert(CreateDXGIFactory1_orig != nullptr);
	auto CreateDXGIFactory2_orig = reinterpret_cast<decltype(&CreateDXGIFactory2)>(GetProcAddress(GetModuleHandleW(L"dxgi.dll"), "CreateDXGIFactory2"));
	if (reshade::hooks::is_hooked(CreateDXGIFactory2_orig))
		CreateDXGIFactory2_orig = reshade::hooks::call<decltype(&CreateDXGIFactory2)>(nullptr, CreateDXGIFactory2_orig);
	assert(CreateDXGIFactory2_orig != nullptr || is_windows7());

	const LUID luid = device->GetAdapterLuid();

	com_ptr<IDXGIAdapter> dxgi_adapter;

	if (com_ptr<IDXGIFactory4> factory4;
		CreateDXGIFactory2_orig != nullptr && SUCCEEDED(CreateDXGIFactory2_orig(0, IID_PPV_ARGS(&factory4))))
	{
		if (SUCCEEDED(factory4->EnumAdapterByLuid(luid, IID_PPV_ARGS(&dxgi_adapter))))
		{
			dxgi_adapter->GetDesc(adapter_desc);
		}
	}
	else
	if (com_ptr<IDXGIFactory1> factory1;
		SUCCEEDED(CreateDXGIFactory1_orig(IID_PPV_ARGS(&factory1))))
	{
		for (UINT i = 0; factory1->EnumAdapters(i, &dxgi_adapter) != DXGI_ERROR_NOT_FOUND; ++i, dxgi_adapter.reset())
		{
			if (SUCCEEDED(dxgi_adapter->GetDesc(adapter_desc)) &&
				std::memcmp(&adapter_desc->AdapterLuid, &luid, sizeof(luid)) == 0)
				break;
		}
	}

	return dxgi_adapter;
}

reshade::d3d12::device_impl::device_impl(ID3D12Device *device) :
	api_object_impl(device),
	_view_heaps {
		descriptor_heap_cpu(device, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV),
		descriptor_heap_cpu(device, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER),
		descriptor_heap_cpu(device, D3D12_DESCRIPTOR_HEAP_TYPE_RTV),
		descriptor_heap_cpu(device, D3D12_DESCRIPTOR_HEAP_TYPE_DSV) },
	_gpu_view_heap(device),
	_gpu_sampler_heap(device)
{
	for (UINT type = 0; type < D3D12_DESCRIPTOR_HEAP_TYPE_NUM_TYPES; ++type)
		_descriptor_handle_size[type] = device->GetDescriptorHandleIncrementSize(static_cast<D3D12_DESCRIPTOR_HEAP_TYPE>(type));

#if RESHADE_ADDON >= 2
	// Maximum number of descriptor heaps that can exist at the same time (in 32-bit this is limited by the number of bits available for the heap index in descriptor handles)
	constexpr size_t max_descriptor_heaps = std::min(size_t(4096), size_t(1) << (sizeof(SIZE_T) * 8 - heap_index_start));
	_descriptor_heaps.resize(max_descriptor_heaps);
#endif

	// Create mipmap generation states used in 'command_list::generate_mipmaps' implementation
	{
		const resources::data_resource cs = resources::load_data_resource(IDR_MIPMAP_CS);

		if (FAILED(_orig->CreateRootSignature(0, cs.data, cs.data_size, IID_PPV_ARGS(&_mipmap_signature))))
		{
			log::message(log::level::error, "Failed to create mipmap generation signature!");
		}
		else
		{
			D3D12_COMPUTE_PIPELINE_STATE_DESC pso_desc = {};
			pso_desc.pRootSignature = _mipmap_signature.get();
			pso_desc.CS = { cs.data, cs.data_size };

			if (FAILED(_orig->CreateComputePipelineState(&pso_desc, IID_PPV_ARGS(&_mipmap_pipeline))))
			{
				log::message(log::level::error, "Failed to create mipmap generation pipeline!");
			}
		}
	}
}
reshade::d3d12::device_impl::~device_impl()
{
	assert(_queues.empty()); // All queues should have been unregistered and destroyed by the application at this point

#if RESHADE_ADDON >= 2
	assert(_heap_gpu_ranges.empty() && std::all_of(_descriptor_heaps.cbegin(), _descriptor_heaps.cend(), [](ID3D12DescriptorHeap *heap) { return heap == nullptr; }));
#endif
}

bool reshade::d3d12::device_impl::get_property(api::device_properties property, void *data) const
{
	DXGI_ADAPTER_DESC adapter_desc;

	switch (property)
	{
	case api::device_properties::api_version:
		*static_cast<uint32_t *>(data) = D3D_FEATURE_LEVEL_12_0;
		return true;
	case api::device_properties::driver_version:
		if (const auto dxgi_adapter = adapter_from_device(_orig, &adapter_desc))
		{
			LARGE_INTEGER umd_version = {};
			dxgi_adapter->CheckInterfaceSupport(IID_IDXGIDevice, &umd_version);
			*static_cast<uint32_t *>(data) = LOWORD(umd_version.LowPart) + (HIWORD(umd_version.LowPart) % 10) * 10000;
			return true;
		}
		return false;
	case api::device_properties::vendor_id:
		if (adapter_from_device(_orig, &adapter_desc))
		{
			*static_cast<uint32_t *>(data) = adapter_desc.VendorId;
			return true;
		}
		return false;
	case api::device_properties::device_id:
		if (adapter_from_device(_orig, &adapter_desc))
		{
			*static_cast<uint32_t *>(data) = adapter_desc.DeviceId;
			return true;
		}
		return false;
	case api::device_properties::description:
		if (adapter_from_device(_orig, &adapter_desc))
		{
			static_assert(std::size(adapter_desc.Description) <= 256);
			utf8::unchecked::utf16to8(adapter_desc.Description, adapter_desc.Description + std::size(adapter_desc.Description), static_cast<char *>(data));
			return true;
		}
		return false;
	case api::device_properties::shader_group_handle_size:
		*static_cast<uint32_t *>(data) = D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES;
		return true;
	case api::device_properties::shader_group_alignment:
		*static_cast<uint32_t *>(data) = D3D12_RAYTRACING_SHADER_TABLE_BYTE_ALIGNMENT;
		return true;
	case api::device_properties::shader_group_handle_alignment:
		*static_cast<uint32_t *>(data) = D3D12_RAYTRACING_SHADER_RECORD_BYTE_ALIGNMENT;
		return true;
	case api::device_properties::adapter_luid:
		*static_cast<LUID *>(data) = _orig->GetAdapterLuid();
		return true;
	default:
		return false;
	}
}

bool reshade::d3d12::device_impl::check_capability(api::device_caps capability) const
{
	switch (capability)
	{
	case api::device_caps::compute_shader:
	case api::device_caps::geometry_shader:
	case api::device_caps::hull_and_domain_shader:
		return true;
	case api::device_caps::logic_op:
		if (D3D12_FEATURE_DATA_D3D12_OPTIONS options;
			SUCCEEDED(_orig->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options))))
			return options.OutputMergerLogicOp;
		return false;
	case api::device_caps::dual_source_blend:
	case api::device_caps::independent_blend:
	case api::device_caps::fill_mode_non_solid:
		return true;
	case api::device_caps::conservative_rasterization:
		if (D3D12_FEATURE_DATA_D3D12_OPTIONS options;
			SUCCEEDED(_orig->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options))))
			return options.ConservativeRasterizationTier != D3D12_CONSERVATIVE_RASTERIZATION_TIER_NOT_SUPPORTED;
		return false;
	case api::device_caps::bind_render_targets_and_depth_stencil:
	case api::device_caps::multi_viewport:
	case api::device_caps::partial_push_constant_updates:
		return true;
	case api::device_caps::partial_push_descriptor_updates:
		return false;
	case api::device_caps::draw_instanced:
		return true;
	case api::device_caps::draw_or_dispatch_indirect:
		return false; // TODO: Not currently implemented (could do so with 'ID3D12GraphicsCommandList::ExecuteIndirect')
	case api::device_caps::copy_buffer_region:
	case api::device_caps::copy_buffer_to_texture:
		return true;
	case api::device_caps::blit:
		return false;
	case api::device_caps::resolve_region:
	case api::device_caps::copy_query_heap_results:
	case api::device_caps::sampler_compare:
	case api::device_caps::sampler_anisotropic:
		return true;
	case api::device_caps::sampler_with_resource_view:
		return false;
	case api::device_caps::shared_resource:
	case api::device_caps::shared_resource_nt_handle:
		return !is_windows7();
	case api::device_caps::resolve_depth_stencil:
		if (D3D12_FEATURE_DATA_D3D12_OPTIONS2 options;
			SUCCEEDED(_orig->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS2, &options, sizeof(options))))
			return options.ProgrammableSamplePositionsTier >= D3D12_PROGRAMMABLE_SAMPLE_POSITIONS_TIER_1;
		return false;
	case api::device_caps::shared_fence:
	case api::device_caps::shared_fence_nt_handle:
		return !is_windows7();
	case api::device_caps::amplification_and_mesh_shader:
		if (D3D12_FEATURE_DATA_D3D12_OPTIONS7 options;
			SUCCEEDED(_orig->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &options, sizeof(options))))
			return options.MeshShaderTier != D3D12_MESH_SHADER_TIER_NOT_SUPPORTED;
		return false;
	case api::device_caps::ray_tracing:
		if (D3D12_FEATURE_DATA_D3D12_OPTIONS5 options;
			SUCCEEDED(_orig->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &options, sizeof(options))))
			return options.RaytracingTier != D3D12_RAYTRACING_TIER_NOT_SUPPORTED;
		return false;
	case api::device_caps::update_buffer_region_command:
	case api::device_caps::update_texture_region_command:
		return false;
	case api::device_caps::gpu_upload_heap:
		if (D3D12_FEATURE_DATA_D3D12_OPTIONS16 options;
			SUCCEEDED(_orig->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS16, &options, sizeof(options))))
			return options.GPUUploadHeapSupported;
		return false;
	default:
		return false;
	}
}
bool reshade::d3d12::device_impl::check_format_support(api::format format, api::resource_usage usage) const
{
	D3D12_FEATURE_DATA_FORMAT_SUPPORT feature = { convert_format(format) };
	if (feature.Format == DXGI_FORMAT_UNKNOWN ||
		FAILED(_orig->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &feature, sizeof(feature))))
		return false;

	if ((usage & api::resource_usage::depth_stencil) != 0 && (feature.Support1 & D3D12_FORMAT_SUPPORT1_DEPTH_STENCIL) == 0)
		return false;
	if ((usage & api::resource_usage::render_target) != 0 && (feature.Support1 & D3D12_FORMAT_SUPPORT1_RENDER_TARGET) == 0)
		return false;
	if ((usage & api::resource_usage::shader_resource) != 0 && (feature.Support1 & (D3D12_FORMAT_SUPPORT1_SHADER_LOAD | D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE)) == 0)
		return false;
	if ((usage & api::resource_usage::unordered_access) != 0 && (feature.Support1 & D3D12_FORMAT_SUPPORT1_TYPED_UNORDERED_ACCESS_VIEW) == 0)
		return false;

	if ((usage & (api::resource_usage::resolve_dest | api::resource_usage::resolve_source)) != 0 && (feature.Support1 & D3D12_FORMAT_SUPPORT1_MULTISAMPLE_RESOLVE) == 0)
		return false;

	return true;
}

bool reshade::d3d12::device_impl::create_sampler(const api::sampler_desc &desc, api::sampler *out_sampler)
{
	*out_sampler = { 0 };

	D3D12_CPU_DESCRIPTOR_HANDLE descriptor_handle;
	if (!_view_heaps[D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER].allocate(descriptor_handle))
		return false;

	D3D12_SAMPLER_DESC internal_desc = {};
	convert_sampler_desc(desc, internal_desc);

	_orig->CreateSampler(&internal_desc, descriptor_handle);

	*out_sampler = { descriptor_handle.ptr };
	return true;
}
void reshade::d3d12::device_impl::destroy_sampler(api::sampler sampler)
{
	if (sampler == 0)
		return;

	_view_heaps[D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER].free({ static_cast<SIZE_T>(sampler.handle) });
}

bool reshade::d3d12::device_impl::create_resource(const api::resource_desc &desc, const api::subresource_data *initial_data, api::resource_usage initial_state, api::resource *out_resource, HANDLE *shared_handle)
{
	*out_resource = { 0 };

	assert((desc.usage & initial_state) == initial_state || initial_state == api::resource_usage::general || initial_state == api::resource_usage::cpu_access);

	com_ptr<ID3D12Resource> object;

	const bool is_shared = (desc.flags & api::resource_flags::shared) != 0;
	if (is_shared)
	{
		// Only NT handles are supported
		if (shared_handle == nullptr || (desc.flags & api::resource_flags::shared_nt_handle) == 0)
			return false;

		if (*shared_handle != nullptr)
		{
			assert(initial_data == nullptr);

			if (SUCCEEDED(_orig->OpenSharedHandle(*shared_handle, IID_PPV_ARGS(&object))))
			{
				*out_resource = to_handle(object.release());
				return true;
			}

			return false;
		}
	}

	D3D12_HEAP_FLAGS heap_flags = D3D12_HEAP_FLAG_NONE;
	D3D12_RESOURCE_DESC internal_desc = {};
	D3D12_HEAP_PROPERTIES heap_props = {};
	convert_resource_desc(desc, internal_desc, heap_props, heap_flags);

	D3D12_PLACED_SUBRESOURCE_FOOTPRINT placed_footprint = {};
	if (desc.type == api::resource_type::buffer)
	{
		internal_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

		// Constant buffer views need to be aligned to 256 bytes, so make buffer large enough to ensure that is possible
		if ((desc.usage & (api::resource_usage::constant_buffer)) != 0)
			internal_desc.Width = (internal_desc.Width + D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT - 1u) & ~(D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT - 1u);
	}
	else if ((desc.heap == api::memory_heap::upload || desc.heap == api::memory_heap::readback || desc.heap == api::memory_heap::scratch) && desc.texture.levels == 1)
	{
		_orig->GetCopyableFootprints(&internal_desc, 0, 1, 0, &placed_footprint, nullptr, nullptr, &internal_desc.Width);

		// Textures in the upload or readback heap are created as buffers, so that they can be mapped
		internal_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		internal_desc.Height = 1;
		internal_desc.DepthOrArraySize = 1;
		internal_desc.Format = DXGI_FORMAT_UNKNOWN;
		internal_desc.SampleDesc = { 1, 0 };
		internal_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
	}

	// Use a default clear value of transparent black (all zeroes)
	bool use_default_clear_value = true;
	D3D12_CLEAR_VALUE default_clear_value = {};
	if ((desc.usage & api::resource_usage::render_target) != 0)
		default_clear_value.Format = convert_format(api::format_to_default_typed(desc.texture.format));
	else if ((desc.usage & api::resource_usage::depth_stencil) != 0)
		default_clear_value.Format = convert_format(api::format_to_depth_stencil_typed(desc.texture.format));
	else
		use_default_clear_value = false;

	if (SUCCEEDED(desc.heap == api::memory_heap::unknown ?
			_orig->CreateReservedResource(&internal_desc, convert_usage_to_resource_states(initial_state), use_default_clear_value ? &default_clear_value : nullptr, IID_PPV_ARGS(&object)) :
			_orig->CreateCommittedResource(&heap_props, heap_flags, &internal_desc, convert_usage_to_resource_states(initial_state), use_default_clear_value ? &default_clear_value : nullptr, IID_PPV_ARGS(&object))))
	{
		if (is_shared && FAILED(_orig->CreateSharedHandle(object.get(), nullptr, GENERIC_ALL, nullptr, shared_handle)))
			return false;

		if (placed_footprint.Footprint.Format != DXGI_FORMAT_UNKNOWN)
		{
			resource_extra_data extra_data;
			extra_data.footprint = placed_footprint.Footprint;
			object->SetPrivateData(extra_data_guid, sizeof(extra_data), &extra_data);
		}

		register_resource(object.get(), initial_state == api::resource_usage::acceleration_structure);

		*out_resource = to_handle(object.release());

		if (initial_data != nullptr)
		{
			assert(initial_state != api::resource_usage::undefined);

			// Transition resource into the initial state using the first available immediate command list
			if (const auto immediate_command_list = get_immediate_command_list())
			{
				const api::resource_usage states_upload[2] = { initial_state, api::resource_usage::copy_dest };
				immediate_command_list->barrier(1, out_resource, &states_upload[0], &states_upload[1]);

				if (desc.type == api::resource_type::buffer)
				{
					update_buffer_region(initial_data->data, *out_resource, 0, desc.buffer.size);
				}
				else
				{
					for (uint32_t subresource = 0; subresource < (desc.type == api::resource_type::texture_3d ? 1u : static_cast<uint32_t>(desc.texture.depth_or_layers)) * desc.texture.levels; ++subresource)
						update_texture_region(initial_data[subresource], *out_resource, subresource, nullptr);
				}

				const api::resource_usage states_finalize[2] = { api::resource_usage::copy_dest, initial_state };
				immediate_command_list->barrier(1, out_resource, &states_finalize[0], &states_finalize[1]);

				immediate_command_list->flush(true);
			}
		}

		return true;
	}

	return false;
}
void reshade::d3d12::device_impl::destroy_resource(api::resource resource)
{
	if (resource == 0)
		return;

	unregister_resource(reinterpret_cast<ID3D12Resource *>(resource.handle));

	reinterpret_cast<IUnknown *>(resource.handle)->Release();
}

reshade::api::resource_desc reshade::d3d12::device_impl::get_resource_desc(api::resource resource) const
{
	assert(resource != 0);

	// This will retrieve the heap properties for placed and committed resources, not for reserved resources (which will then be translated to 'memory_heap::unknown')
	D3D12_HEAP_FLAGS heap_flags = D3D12_HEAP_FLAG_NONE;
	D3D12_HEAP_PROPERTIES heap_props = {};
	reinterpret_cast<ID3D12Resource *>(resource.handle)->GetHeapProperties(&heap_props, &heap_flags);

	D3D12_RESOURCE_DESC desc = reinterpret_cast<ID3D12Resource *>(resource.handle)->GetDesc();
	if (desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER)
	{
		resource_extra_data extra_data;
		UINT extra_data_size = sizeof(extra_data);
		if (SUCCEEDED(reinterpret_cast<ID3D12Resource *>(resource.handle)->GetPrivateData(extra_data_guid, &extra_data_size, &extra_data)))
		{
			desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
			desc.Width = extra_data.footprint.Width;
			desc.Height = extra_data.footprint.Height;
			desc.DepthOrArraySize = static_cast<UINT16>(extra_data.footprint.Depth);
			desc.Format = extra_data.footprint.Format;
		}
	}

	return convert_resource_desc(desc, heap_props, heap_flags);
}

bool reshade::d3d12::device_impl::create_resource_view(api::resource resource, api::resource_usage usage_type, const api::resource_view_desc &desc, api::resource_view *out_view)
{
	*out_view = { 0 };

	// Cannot create a resource view with a typeless format
	assert(!api::format_is_typeless(desc.format));

	switch (usage_type)
	{
	case api::resource_usage::depth_stencil:
	case api::resource_usage::depth_stencil_read:
	case api::resource_usage::depth_stencil_write:
		{
			D3D12_CPU_DESCRIPTOR_HANDLE descriptor_handle;
			if (!_view_heaps[D3D12_DESCRIPTOR_HEAP_TYPE_DSV].allocate(descriptor_handle))
				break; // No more space available in the descriptor heap

			D3D12_DEPTH_STENCIL_VIEW_DESC internal_desc = {};
			convert_resource_view_desc(desc, internal_desc);

			if (usage_type == api::resource_usage::depth_stencil_read)
				internal_desc.Flags |= D3D12_DSV_FLAG_READ_ONLY_DEPTH;

			_orig->CreateDepthStencilView(reinterpret_cast<ID3D12Resource *>(resource.handle), desc.type != api::resource_view_type::unknown ? &internal_desc : nullptr, descriptor_handle);

			register_resource_view(descriptor_handle, reinterpret_cast<ID3D12Resource *>(resource.handle), desc);
			*out_view = to_handle(descriptor_handle);
			return true;
		}
	case api::resource_usage::render_target:
		{
			D3D12_CPU_DESCRIPTOR_HANDLE descriptor_handle;
			if (!_view_heaps[D3D12_DESCRIPTOR_HEAP_TYPE_RTV].allocate(descriptor_handle))
				break;

			D3D12_RENDER_TARGET_VIEW_DESC internal_desc = {};
			convert_resource_view_desc(desc, internal_desc);

			_orig->CreateRenderTargetView(reinterpret_cast<ID3D12Resource *>(resource.handle), desc.type != api::resource_view_type::unknown ? &internal_desc : nullptr, descriptor_handle);

			register_resource_view(descriptor_handle, reinterpret_cast<ID3D12Resource *>(resource.handle), desc);
			*out_view = to_handle(descriptor_handle);
			return true;
		}
	case api::resource_usage::shader_resource:
		{
			D3D12_CPU_DESCRIPTOR_HANDLE descriptor_handle;
			if (!_view_heaps[D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV].allocate(descriptor_handle))
				break;

			D3D12_SHADER_RESOURCE_VIEW_DESC internal_desc = {};
			internal_desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			convert_resource_view_desc(desc, internal_desc);

			_orig->CreateShaderResourceView(reinterpret_cast<ID3D12Resource *>(resource.handle), desc.type != api::resource_view_type::unknown ? &internal_desc : nullptr, descriptor_handle);

			register_resource_view(descriptor_handle, reinterpret_cast<ID3D12Resource *>(resource.handle), desc);
			*out_view = to_handle(descriptor_handle);
			return true;
		}
	case api::resource_usage::unordered_access:
		{
			D3D12_CPU_DESCRIPTOR_HANDLE descriptor_handle;
			if (!_view_heaps[D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV].allocate(descriptor_handle))
				break;

			D3D12_UNORDERED_ACCESS_VIEW_DESC internal_desc = {};
			convert_resource_view_desc(desc, internal_desc);

			_orig->CreateUnorderedAccessView(reinterpret_cast<ID3D12Resource *>(resource.handle), nullptr, desc.type != api::resource_view_type::unknown ? &internal_desc : nullptr, descriptor_handle);

			register_resource_view(descriptor_handle, reinterpret_cast<ID3D12Resource *>(resource.handle), desc);
			*out_view = to_handle(descriptor_handle);
			return true;
		}
	case api::resource_usage::acceleration_structure:
		{
			assert(desc.type == api::resource_view_type::unknown || desc.type == api::resource_view_type::buffer || desc.type == api::resource_view_type::acceleration_structure);

			if (resource == 0)
				break;

			const D3D12_GPU_VIRTUAL_ADDRESS address = get_resource_gpu_address(resource) +
				(desc.type == api::resource_view_type::buffer || desc.type == api::resource_view_type::acceleration_structure ? desc.buffer.offset : 0);

			register_resource_view(
				D3D12_CPU_DESCRIPTOR_HANDLE { static_cast<SIZE_T>(address) },
				reinterpret_cast<ID3D12Resource *>(resource.handle),
				desc.type != api::resource_view_type::unknown ? desc : api::resource_view_desc(api::resource_view_type::acceleration_structure, api::format::unknown, 0, UINT64_MAX));
			*out_view = { address };
			return true;
		}
	}

	return false;
}
void reshade::d3d12::device_impl::destroy_resource_view(api::resource_view view)
{
	if (view == 0)
		return;

	D3D12_CPU_DESCRIPTOR_HANDLE descriptor_handle = { static_cast<SIZE_T>(view.handle) };

	const std::unique_lock<std::shared_mutex> lock(_resource_view_mutex);

	_views.erase(descriptor_handle.ptr);

	for (UINT i = 0; i < D3D12_DESCRIPTOR_HEAP_TYPE_NUM_TYPES; ++i)
		_view_heaps[i].free(descriptor_handle);
}

reshade::api::resource reshade::d3d12::device_impl::get_resource_from_view(api::resource_view view) const
{
	assert(view != 0);

	D3D12_CPU_DESCRIPTOR_HANDLE descriptor_handle = { static_cast<SIZE_T>(view.handle) };

	const std::shared_lock<std::shared_mutex> lock(_resource_view_mutex);

	if (const auto it = _views.find(descriptor_handle.ptr); it != _views.end())
		return to_handle(it->second.first);
	else
		return assert(false), api::resource { 0 };
}
reshade::api::resource_view_desc reshade::d3d12::device_impl::get_resource_view_desc(api::resource_view view) const
{
	assert(view != 0);

	D3D12_CPU_DESCRIPTOR_HANDLE descriptor_handle = { static_cast<SIZE_T>(view.handle) };

	const std::shared_lock<std::shared_mutex> lock(_resource_view_mutex);

	if (const auto it = _views.find(descriptor_handle.ptr); it != _views.end())
		return it->second.second;
	else
		return assert(false), api::resource_view_desc();
}

uint64_t reshade::d3d12::device_impl::get_resource_gpu_address(api::resource resource) const
{
	if (resource == 0)
		return 0;

	return reinterpret_cast<ID3D12Resource *>(resource.handle)->GetGPUVirtualAddress();
}
uint64_t reshade::d3d12::device_impl::get_resource_gpu_address(api::resource_view view) const
{
	D3D12_CPU_DESCRIPTOR_HANDLE descriptor_handle = { static_cast<SIZE_T>(view.handle) };

	const std::shared_lock<std::shared_mutex> lock(_resource_view_mutex);

	if (const auto it = _views.find(descriptor_handle.ptr); it != _views.end())
	{
		switch (it->second.second.type)
		{
		case api::resource_view_type::buffer:
			return it->second.first->GetGPUVirtualAddress() + it->second.second.buffer.offset;
		case api::resource_view_type::acceleration_structure:
			return view.handle;
		default:
			assert(false);
			return 0;
		}
	}
	else
	{
		return view.handle;
	}
}

bool reshade::d3d12::device_impl::map_buffer_region(api::resource resource, uint64_t offset, uint64_t, api::map_access access, void **out_data)
{
	if (out_data == nullptr)
		return false;

	assert(resource != 0);

	const D3D12_RANGE no_read = { 0, 0 };

	if (SUCCEEDED(ID3D12Resource_Map(reinterpret_cast<ID3D12Resource *>(resource.handle), 0, access == api::map_access::write_only || access == api::map_access::write_discard ? &no_read : nullptr, out_data)))
	{
		*out_data = static_cast<uint8_t *>(*out_data) + offset;
		return true;
	}
	else
	{
		return false;
	}
}
void reshade::d3d12::device_impl::unmap_buffer_region(api::resource resource)
{
	assert(resource != 0);

	ID3D12Resource_Unmap(reinterpret_cast<ID3D12Resource *>(resource.handle), 0, nullptr);
}
bool reshade::d3d12::device_impl::map_texture_region(api::resource resource, uint32_t subresource, const api::subresource_box *box, api::map_access access, api::subresource_data *out_data)
{
	if (out_data == nullptr)
		return false;

	out_data->data = nullptr;
	out_data->row_pitch = 0;
	out_data->slice_pitch = 0;

	// Mapping a subset of a texture is not supported
	if (box != nullptr)
		return false;

	assert(resource != 0);

	const D3D12_RANGE no_read = { 0, 0 };

	const D3D12_RESOURCE_DESC internal_desc = reinterpret_cast<ID3D12Resource *>(resource.handle)->GetDesc();

	if (internal_desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER)
	{
		if (subresource != 0)
			return false;

		resource_extra_data extra_data;
		UINT extra_data_size = sizeof(extra_data);
		if (FAILED(reinterpret_cast<ID3D12Resource *>(resource.handle)->GetPrivateData(extra_data_guid, &extra_data_size, &extra_data)))
			return false;

		out_data->row_pitch = extra_data.footprint.RowPitch;
		out_data->slice_pitch = api::format_slice_pitch(convert_format(extra_data.footprint.Format), extra_data.footprint.RowPitch, extra_data.footprint.Height);
	}
	else
	{
		D3D12_PLACED_SUBRESOURCE_FOOTPRINT placed_footprint;
		_orig->GetCopyableFootprints(&internal_desc, subresource, 1, 0, &placed_footprint, &out_data->slice_pitch, nullptr, nullptr);

		out_data->row_pitch = placed_footprint.Footprint.RowPitch;
		out_data->slice_pitch *= placed_footprint.Footprint.RowPitch;
	}

	return SUCCEEDED(ID3D12Resource_Map(reinterpret_cast<ID3D12Resource *>(resource.handle),
		subresource, access == api::map_access::write_only || access == api::map_access::write_discard ? &no_read : nullptr, &out_data->data));
}
void reshade::d3d12::device_impl::unmap_texture_region(api::resource resource, uint32_t subresource)
{
	assert(resource != 0);

	ID3D12Resource_Unmap(reinterpret_cast<ID3D12Resource *>(resource.handle), subresource, nullptr);
}

void reshade::d3d12::device_impl::update_buffer_region(const void *data, api::resource dst, uint64_t dst_offset, uint64_t size)
{
	assert(dst != 0);

	if (data == nullptr)
		return;

	const auto immediate_command_list = get_immediate_command_list();
	if (immediate_command_list == nullptr)
		return; // No point in creating upload buffer when it cannot be uploaded

	if (UINT64_MAX == size)
		size = reinterpret_cast<ID3D12Resource *>(dst.handle)->GetDesc().Width - dst_offset;

	// Allocate host memory for upload
	api::resource intermediate;
	if (!create_resource(api::resource_desc(size, api::memory_heap::upload, api::resource_usage::copy_source), nullptr, api::resource_usage::cpu_access, &intermediate))
	{
		log::message(log::level::error, "Failed to create upload buffer (width = %llu)!", size);
		return;
	}

#ifndef NDEBUG
	set_resource_name(intermediate, "ReShade upload buffer");
#endif

	// Fill upload buffer with pixel data
	if (void *mapped_data;
		map_buffer_region(intermediate, 0, UINT64_MAX, api::map_access::write_only, &mapped_data))
	{
		std::memcpy(mapped_data, data, static_cast<size_t>(size));

		unmap_buffer_region(intermediate);

		// Copy data from upload buffer into target texture using the first available immediate command list
		immediate_command_list->copy_buffer_region(intermediate, 0, dst, dst_offset, size);

		// Wait for command to finish executing before destroying the upload buffer
		immediate_command_list->flush(true);
	}

	destroy_resource(intermediate);
}
void reshade::d3d12::device_impl::update_texture_region(const api::subresource_data &data, api::resource dst, uint32_t dst_subresource, const api::subresource_box *dst_box)
{
	assert(dst != 0);

	if (data.data == nullptr)
		return;

	const auto immediate_command_list = get_immediate_command_list();
	if (immediate_command_list == nullptr)
		return; // No point in creating upload buffer when it cannot be uploaded

	D3D12_RESOURCE_DESC internal_desc = reinterpret_cast<ID3D12Resource *>(dst.handle)->GetDesc();
	if (internal_desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER)
	{
		if (dst_subresource == 0 && dst_box == nullptr)
			update_buffer_region(data.data, dst, 0, data.slice_pitch);
		return;
	}

	UINT width, height, depth;
	convert_subresource_box(dst_box, internal_desc, dst_subresource, width, height, depth);
	internal_desc.Width = width;
	internal_desc.Height = height;
	internal_desc.DepthOrArraySize = static_cast<UINT16>(depth);
	internal_desc.MipLevels = 1;

	D3D12_PLACED_SUBRESOURCE_FOOTPRINT placed_footprint;
	_orig->GetCopyableFootprints(&internal_desc, 0, 1, 0, &placed_footprint, &height, nullptr, &internal_desc.Width);

	// Allocate host memory for upload
	api::resource intermediate;
	if (!create_resource(api::resource_desc(internal_desc.Width, api::memory_heap::upload, api::resource_usage::copy_source), nullptr, api::resource_usage::cpu_access, &intermediate))
	{
		log::message(log::level::error, "Failed to create upload buffer (width = %llu)!", internal_desc.Width);
		return;
	}

#ifndef NDEBUG
	set_resource_name(intermediate, "ReShade upload buffer");
#endif

	// Fill upload buffer with pixel data
	if (void *mapped_data;
		map_buffer_region(intermediate, 0, UINT64_MAX, api::map_access::write_only, &mapped_data))
	{
		const size_t row_size = std::min(placed_footprint.Footprint.RowPitch, data.row_pitch);

		for (size_t z = 0; z < depth; ++z)
		{
			const auto dst_slice = static_cast<uint8_t *>(mapped_data) + z * placed_footprint.Footprint.RowPitch * height;
			const auto src_slice = static_cast<const uint8_t *>(data.data) + z * data.slice_pitch;

			for (size_t y = 0; y < height; ++y)
			{
				std::memcpy(
					dst_slice + y * placed_footprint.Footprint.RowPitch,
					src_slice + y * data.row_pitch, row_size);
			}
		}

		unmap_buffer_region(intermediate);

		// Copy data from upload buffer into target texture using the first available immediate command list
		immediate_command_list->copy_buffer_to_texture(intermediate, 0, 0, 0, dst, dst_subresource, dst_box);

		// Wait for command to finish executing before destroying the upload buffer
		immediate_command_list->flush(true);
	}

	destroy_resource(intermediate);
}

bool reshade::d3d12::device_impl::create_pipeline(api::pipeline_layout layout, uint32_t subobject_count, const api::pipeline_subobject *subobjects, api::pipeline *out_pipeline)
{
	api::shader_desc vs_desc = {};
	api::shader_desc hs_desc = {};
	api::shader_desc ds_desc = {};
	api::shader_desc gs_desc = {};
	api::shader_desc ps_desc = {};
	api::shader_desc cs_desc = {};
	api::shader_desc as_desc = {};
	api::shader_desc ms_desc = {};
	api::pipeline_subobject input_layout_desc = {};
	api::stream_output_desc stream_output_desc = {};
	api::blend_desc blend_desc = {};
	api::rasterizer_desc rasterizer_desc = {};
	api::depth_stencil_desc depth_stencil_desc = {};
	api::primitive_topology topology = api::primitive_topology::undefined;
	api::format depth_stencil_format = api::format::unknown;
	api::pipeline_subobject render_target_formats = {};
	uint32_t sample_mask = UINT32_MAX;
	uint32_t sample_count = 1;
	std::vector<api::shader_desc> raygen_desc;
	std::vector<api::shader_desc> any_hit_desc;
	std::vector<api::shader_desc> closest_hit_desc;
	std::vector<api::shader_desc> miss_desc;
	std::vector<api::shader_desc> intersection_desc;
	std::vector<api::shader_desc> callable_desc;
	std::vector<api::pipeline> libraries;
	std::vector<api::shader_group> shader_groups;
	uint32_t max_payload_size = 0;
	uint32_t max_attribute_size = 2 * sizeof(float); // Default triangle attributes
	uint32_t max_recursion_depth = 1;
	api::pipeline_flags flags = api::pipeline_flags::none;
	bool ray_tracing = false;
	bool dynamic_depth_bias = false;

	for (uint32_t i = 0; i < subobject_count; ++i)
	{
		if (subobjects[i].count == 0)
			continue;

		switch (subobjects[i].type)
		{
		case api::pipeline_subobject_type::vertex_shader:
			assert(subobjects[i].count == 1);
			vs_desc = *static_cast<const api::shader_desc *>(subobjects[i].data);
			break;
		case api::pipeline_subobject_type::hull_shader:
			assert(subobjects[i].count == 1);
			hs_desc = *static_cast<const api::shader_desc *>(subobjects[i].data);
			break;
		case api::pipeline_subobject_type::domain_shader:
			assert(subobjects[i].count == 1);
			ds_desc = *static_cast<const api::shader_desc *>(subobjects[i].data);
			break;
		case api::pipeline_subobject_type::geometry_shader:
			assert(subobjects[i].count == 1);
			gs_desc = *static_cast<const api::shader_desc *>(subobjects[i].data);
			break;
		case api::pipeline_subobject_type::pixel_shader:
			assert(subobjects[i].count == 1);
			ps_desc = *static_cast<const api::shader_desc *>(subobjects[i].data);
			break;
		case api::pipeline_subobject_type::compute_shader:
			assert(subobjects[i].count == 1);
			cs_desc = *static_cast<const api::shader_desc *>(subobjects[i].data);
			break;
		case api::pipeline_subobject_type::input_layout:
			input_layout_desc = subobjects[i];
			break;
		case api::pipeline_subobject_type::stream_output_state:
			assert(subobjects[i].count == 1);
			stream_output_desc = *static_cast<const api::stream_output_desc *>(subobjects[i].data);
			break;
		case api::pipeline_subobject_type::blend_state:
			assert(subobjects[i].count == 1);
			blend_desc = *static_cast<const api::blend_desc *>(subobjects[i].data);
			break;
		case api::pipeline_subobject_type::rasterizer_state:
			assert(subobjects[i].count == 1);
			rasterizer_desc = *static_cast<const api::rasterizer_desc *>(subobjects[i].data);
			break;
		case api::pipeline_subobject_type::depth_stencil_state:
			assert(subobjects[i].count == 1);
			depth_stencil_desc = *static_cast<const api::depth_stencil_desc *>(subobjects[i].data);
			break;
		case api::pipeline_subobject_type::primitive_topology:
			assert(subobjects[i].count == 1);
			topology = *static_cast<const api::primitive_topology *>(subobjects[i].data);
			if (topology == api::primitive_topology::triangle_fan)
				goto exit_failure;
			break;
		case api::pipeline_subobject_type::depth_stencil_format:
			assert(subobjects[i].count == 1);
			depth_stencil_format = *static_cast<const api::format *>(subobjects[i].data);
			break;
		case api::pipeline_subobject_type::render_target_formats:
			assert(subobjects[i].count <= 8);
			render_target_formats = subobjects[i];
			break;
		case api::pipeline_subobject_type::sample_mask:
			assert(subobjects[i].count == 1);
			sample_mask = *static_cast<const uint32_t *>(subobjects[i].data);
			break;
		case api::pipeline_subobject_type::sample_count:
			assert(subobjects[i].count == 1);
			sample_count = *static_cast<const uint32_t *>(subobjects[i].data);
			break;
		case api::pipeline_subobject_type::viewport_count:
			assert(subobjects[i].count == 1);
			break;
		case api::pipeline_subobject_type::dynamic_pipeline_states:
			for (uint32_t k = 0; k < subobjects[i].count; ++k)
			{
				if (const auto state = static_cast<const api::dynamic_state *>(subobjects[i].data)[k];
					state != api::dynamic_state::primitive_topology &&
					state != api::dynamic_state::input_element_stride &&
					state != api::dynamic_state::blend_constant &&
					state != api::dynamic_state::front_stencil_reference_value &&
					state != api::dynamic_state::back_stencil_reference_value &&
					state != api::dynamic_state::depth_bias &&
					state != api::dynamic_state::depth_bias_clamp &&
					state != api::dynamic_state::depth_bias_slope_scaled &&
					state != api::dynamic_state::ray_tracing_pipeline_stack_size)
					goto exit_failure;
				else if (state == api::dynamic_state::depth_bias || state == api::dynamic_state::depth_bias_clamp || state == api::dynamic_state::depth_bias_slope_scaled)
					dynamic_depth_bias = true;
			}
			break;
		case api::pipeline_subobject_type::max_vertex_count:
			assert(subobjects[i].count == 1);
			break; // Ignored
		case api::pipeline_subobject_type::amplification_shader:
			assert(subobjects[i].count == 1);
			as_desc = *static_cast<const api::shader_desc *>(subobjects[i].data);
			break;
		case api::pipeline_subobject_type::mesh_shader:
			assert(subobjects[i].count == 1);
			ms_desc = *static_cast<const api::shader_desc *>(subobjects[i].data);
			break;
		case api::pipeline_subobject_type::raygen_shader:
			for (uint32_t k = 0; k < subobjects[i].count; ++k)
				raygen_desc.push_back(static_cast<const api::shader_desc *>(subobjects[i].data)[k]);
			break;
		case api::pipeline_subobject_type::any_hit_shader:
			for (uint32_t k = 0; k < subobjects[i].count; ++k)
				any_hit_desc.push_back(static_cast<const api::shader_desc *>(subobjects[i].data)[k]);
			break;
		case api::pipeline_subobject_type::closest_hit_shader:
			for (uint32_t k = 0; k < subobjects[i].count; ++k)
				closest_hit_desc.push_back(static_cast<const api::shader_desc *>(subobjects[i].data)[k]);
			break;
		case api::pipeline_subobject_type::miss_shader:
			for (uint32_t k = 0; k < subobjects[i].count; ++k)
				miss_desc.push_back(static_cast<const api::shader_desc *>(subobjects[i].data)[k]);
			break;
		case api::pipeline_subobject_type::intersection_shader:
			for (uint32_t k = 0; k < subobjects[i].count; ++k)
				intersection_desc.push_back(static_cast<const api::shader_desc *>(subobjects[i].data)[k]);
			break;
		case api::pipeline_subobject_type::callable_shader:
			for (uint32_t k = 0; k < subobjects[i].count; ++k)
				callable_desc.push_back(static_cast<const api::shader_desc *>(subobjects[i].data)[k]);
			break;
		case api::pipeline_subobject_type::libraries:
			for (uint32_t k = 0; k < subobjects[i].count; ++k)
				libraries.push_back(static_cast<const api::pipeline *>(subobjects[i].data)[k]);
			break;
		case api::pipeline_subobject_type::shader_groups:
			for (uint32_t k = 0; k < subobjects[i].count; ++k)
				shader_groups.push_back(static_cast<const api::shader_group *>(subobjects[i].data)[k]);
			break;
		case api::pipeline_subobject_type::max_payload_size:
			assert(subobjects[i].count == 1);
			max_payload_size = *static_cast<const uint32_t *>(subobjects[i].data);
			ray_tracing = true;
			break;
		case api::pipeline_subobject_type::max_attribute_size:
			assert(subobjects[i].count == 1);
			max_attribute_size = *static_cast<const uint32_t *>(subobjects[i].data);
			ray_tracing = true;
			break;
		case api::pipeline_subobject_type::max_recursion_depth:
			assert(subobjects[i].count == 1);
			max_recursion_depth = *static_cast<const uint32_t *>(subobjects[i].data);
			ray_tracing = true;
			break;
		case api::pipeline_subobject_type::flags:
			assert(subobjects[i].count == 1);
			flags = *static_cast<const api::pipeline_flags *>(subobjects[i].data);
			break;
		default:
			assert(false);
			goto exit_failure;
		}
	}

	if (ray_tracing || !raygen_desc.empty() || !shader_groups.empty())
	{
		com_ptr<ID3D12Device5> device5;
		if (SUCCEEDED(_orig->QueryInterface(&device5)))
		{
			D3D12_GLOBAL_ROOT_SIGNATURE root_signature;
			root_signature.pGlobalRootSignature = reinterpret_cast<ID3D12RootSignature *>(layout.handle);

			D3D12_RAYTRACING_SHADER_CONFIG shader_config;
			shader_config.MaxPayloadSizeInBytes = max_payload_size;
			shader_config.MaxAttributeSizeInBytes = max_attribute_size;

			D3D12_RAYTRACING_PIPELINE_CONFIG1 pipeline_config;
			pipeline_config.MaxTraceRecursionDepth = max_recursion_depth;
			pipeline_config.Flags = convert_pipeline_flags(flags);

			std::vector<D3D12_STATE_SUBOBJECT> internal_subobjects;
			internal_subobjects.push_back({ D3D12_STATE_SUBOBJECT_TYPE_GLOBAL_ROOT_SIGNATURE, &root_signature });
			internal_subobjects.push_back({ D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_SHADER_CONFIG, &shader_config });
			internal_subobjects.push_back({ D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_PIPELINE_CONFIG1, &pipeline_config });

			std::vector<std::pair<const void *, size_t>> deduplicated_shader_bytecode;
			for (const api::shader_desc &shader_desc : raygen_desc)
				if (std::find(deduplicated_shader_bytecode.begin(), deduplicated_shader_bytecode.end(), std::make_pair(shader_desc.code, shader_desc.code_size)) == deduplicated_shader_bytecode.end())
					deduplicated_shader_bytecode.push_back(std::make_pair(shader_desc.code, shader_desc.code_size));
			for (const api::shader_desc &shader_desc : any_hit_desc)
				if (std::find(deduplicated_shader_bytecode.begin(), deduplicated_shader_bytecode.end(), std::make_pair(shader_desc.code, shader_desc.code_size)) == deduplicated_shader_bytecode.end())
					deduplicated_shader_bytecode.push_back(std::make_pair(shader_desc.code, shader_desc.code_size));
			for (const api::shader_desc &shader_desc : closest_hit_desc)
				if (std::find(deduplicated_shader_bytecode.begin(), deduplicated_shader_bytecode.end(), std::make_pair(shader_desc.code, shader_desc.code_size)) == deduplicated_shader_bytecode.end())
					deduplicated_shader_bytecode.push_back(std::make_pair(shader_desc.code, shader_desc.code_size));
			for (const api::shader_desc &shader_desc : miss_desc)
				if (std::find(deduplicated_shader_bytecode.begin(), deduplicated_shader_bytecode.end(), std::make_pair(shader_desc.code, shader_desc.code_size)) == deduplicated_shader_bytecode.end())
					deduplicated_shader_bytecode.push_back(std::make_pair(shader_desc.code, shader_desc.code_size));
			for (const api::shader_desc &shader_desc : intersection_desc)
				if (std::find(deduplicated_shader_bytecode.begin(), deduplicated_shader_bytecode.end(), std::make_pair(shader_desc.code, shader_desc.code_size)) == deduplicated_shader_bytecode.end())
					deduplicated_shader_bytecode.push_back(std::make_pair(shader_desc.code, shader_desc.code_size));
			for (const api::shader_desc &shader_desc : callable_desc)
				if (std::find(deduplicated_shader_bytecode.begin(), deduplicated_shader_bytecode.end(), std::make_pair(shader_desc.code, shader_desc.code_size)) == deduplicated_shader_bytecode.end())
					deduplicated_shader_bytecode.push_back(std::make_pair(shader_desc.code, shader_desc.code_size));

			std::vector<D3D12_DXIL_LIBRARY_DESC> library_descs(deduplicated_shader_bytecode.size() + shader_groups.size());
			UINT i = 0;
			for (const std::pair<const void *, size_t> &shader_bytecode : deduplicated_shader_bytecode)
			{
				D3D12_DXIL_LIBRARY_DESC &desc = library_descs[i++];
				desc.DXILLibrary.pShaderBytecode = shader_bytecode.first;
				desc.DXILLibrary.BytecodeLength = shader_bytecode.second;
				desc.NumExports = 0;
				desc.pExports = nullptr;

				internal_subobjects.push_back({ D3D12_STATE_SUBOBJECT_TYPE_DXIL_LIBRARY, &desc });
			}

			std::vector<D3D12_EXISTING_COLLECTION_DESC> collection_descs(libraries.size());
			i = 0;
			for (const api::pipeline library : libraries)
			{
				D3D12_EXISTING_COLLECTION_DESC &desc = collection_descs[i++];
				desc.pExistingCollection = reinterpret_cast<ID3D12StateObject *>(library.handle);
				desc.NumExports = 0;
				desc.pExports = nullptr;

				internal_subobjects.push_back({ D3D12_STATE_SUBOBJECT_TYPE_EXISTING_COLLECTION, &desc });
			}

			std::vector<D3D12_HIT_GROUP_DESC> hit_group_descs(shader_groups.size());
			std::vector<std::wstring> group_exports(shader_groups.size());
			std::vector<std::wstring> general_imports(shader_groups.size());
			std::vector<std::wstring> any_hit_imports(shader_groups.size());
			std::vector<std::wstring> closest_hit_imports(shader_groups.size());
			std::vector<std::wstring> intersection_imports(shader_groups.size());
			std::vector<D3D12_EXPORT_DESC> general_export_descs(shader_groups.size());

			// Export every shader group under a name derived from its index, so that 'get_pipeline_shader_group_handles' can reconstruct it without having to store any names
			const auto add_general_group = [&](UINT group_index, const api::shader_desc &shader_desc) {
				if (shader_desc.entry_point == nullptr)
					return;

				std::wstring &entry_point_wide = general_imports[group_index];
				utf8::unchecked::utf8to16(shader_desc.entry_point, shader_desc.entry_point + std::strlen(shader_desc.entry_point), std::back_inserter(entry_point_wide));

				D3D12_EXPORT_DESC &export_desc = general_export_descs[group_index];
				export_desc.Name = group_exports[group_index].c_str();
				export_desc.ExportToRename = entry_point_wide.c_str();
				export_desc.Flags = D3D12_EXPORT_FLAG_NONE;

				// Add the library a second time with only the renamed export (the same function may be exported multiple times under different names)
				D3D12_DXIL_LIBRARY_DESC &library_desc = library_descs[deduplicated_shader_bytecode.size() + group_index];
				library_desc.DXILLibrary.pShaderBytecode = shader_desc.code;
				library_desc.DXILLibrary.BytecodeLength = shader_desc.code_size;
				library_desc.NumExports = 1;
				library_desc.pExports = &export_desc;

				internal_subobjects.push_back({ D3D12_STATE_SUBOBJECT_TYPE_DXIL_LIBRARY, &library_desc });
			};

			i = 0;
			for (const api::shader_group &group : shader_groups)
			{
				group_exports[i] = L"Group" + std::to_wstring(i);

				switch (group.type)
				{
				case api::shader_group_type::raygen:
					if (group.raygen.shader_index != UINT32_MAX)
						add_general_group(i, raygen_desc[group.raygen.shader_index]);
					break;
				case api::shader_group_type::miss:
					if (group.miss.shader_index != UINT32_MAX)
						add_general_group(i, miss_desc[group.miss.shader_index]);
					break;
				case api::shader_group_type::callable:
					if (group.callable.shader_index != UINT32_MAX)
						add_general_group(i, callable_desc[group.callable.shader_index]);
					break;
				case api::shader_group_type::hit_group_triangles:
				case api::shader_group_type::hit_group_aabbs:
					{
						D3D12_HIT_GROUP_DESC &desc = hit_group_descs[i];
						desc.Type = group.type == api::shader_group_type::hit_group_triangles ? D3D12_HIT_GROUP_TYPE_TRIANGLES : D3D12_HIT_GROUP_TYPE_PROCEDURAL_PRIMITIVE;

						desc.HitGroupExport = group_exports[i].c_str();

						if (group.hit_group.any_hit_shader_index != UINT32_MAX && any_hit_desc[group.hit_group.any_hit_shader_index].entry_point != nullptr)
						{
							std::wstring &entry_point_wide = any_hit_imports[i];
							const char *const entry_point = any_hit_desc[group.hit_group.any_hit_shader_index].entry_point;
							utf8::unchecked::utf8to16(entry_point, entry_point + std::strlen(entry_point), std::back_inserter(entry_point_wide));
							desc.AnyHitShaderImport = entry_point_wide.c_str();
						}
						else
						{
							desc.AnyHitShaderImport = nullptr;
						}

						if (group.hit_group.closest_hit_shader_index != UINT32_MAX && closest_hit_desc[group.hit_group.closest_hit_shader_index].entry_point != nullptr)
						{
							std::wstring &entry_point_wide = closest_hit_imports[i];
							const char *const entry_point = closest_hit_desc[group.hit_group.closest_hit_shader_index].entry_point;
							utf8::unchecked::utf8to16(entry_point, entry_point + std::strlen(entry_point), std::back_inserter(entry_point_wide));
							desc.ClosestHitShaderImport = entry_point_wide.c_str();
						}
						else
						{
							desc.ClosestHitShaderImport = nullptr;
						}

						if (group.hit_group.intersection_shader_index != UINT32_MAX && intersection_desc[group.hit_group.intersection_shader_index].entry_point != nullptr)
						{
							std::wstring &entry_point_wide = intersection_imports[i];
							const char *const entry_point = intersection_desc[group.hit_group.intersection_shader_index].entry_point;
							utf8::unchecked::utf8to16(entry_point, entry_point + std::strlen(entry_point), std::back_inserter(entry_point_wide));
							desc.IntersectionShaderImport = entry_point_wide.c_str();
						}
						else
						{
							desc.IntersectionShaderImport = nullptr;
						}

						internal_subobjects.push_back({ D3D12_STATE_SUBOBJECT_TYPE_HIT_GROUP, &desc });
					}
					break;
				}

				i++;
			}

			D3D12_STATE_OBJECT_DESC internal_desc;
			internal_desc.Type = (flags & api::pipeline_flags::library) != 0 ? D3D12_STATE_OBJECT_TYPE_COLLECTION : D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE;
			internal_desc.NumSubobjects = static_cast<UINT>(internal_subobjects.size());
			internal_desc.pSubobjects = internal_subobjects.data();

			if (com_ptr<ID3D12StateObject> pipeline;
				SUCCEEDED(device5->CreateStateObject(&internal_desc, IID_PPV_ARGS(&pipeline))))
			{
				*out_pipeline = to_handle(pipeline.release());
				return true;
			}
		}
	}
	else if (cs_desc.code_size != 0)
	{
		D3D12_COMPUTE_PIPELINE_STATE_DESC internal_desc = {};
		internal_desc.pRootSignature = reinterpret_cast<ID3D12RootSignature *>(layout.handle);
		convert_shader_desc(cs_desc, internal_desc.CS);

		if (com_ptr<ID3D12PipelineState> pipeline;
			SUCCEEDED(_orig->CreateComputePipelineState(&internal_desc, IID_PPV_ARGS(&pipeline))))
		{
			*out_pipeline = to_handle(pipeline.release());
			return true;
		}
	}
	else if (as_desc.code_size != 0 || ms_desc.code_size != 0)
	{
		com_ptr<ID3D12Device2> device2;
		if (SUCCEEDED(_orig->QueryInterface(&device2)))
		{
			struct
			{
				D3D12_PIPELINE_STATE_STREAM_ROOT_SIGNATURE root_signature;
				D3D12_PIPELINE_STATE_STREAM_AS as;
				D3D12_PIPELINE_STATE_STREAM_MS ms;
				D3D12_PIPELINE_STATE_STREAM_PS ps;
				D3D12_PIPELINE_STATE_STREAM_BLEND_DESC blend_state;
				D3D12_PIPELINE_STATE_STREAM_SAMPLE_MASK sample_mask;
				D3D12_PIPELINE_STATE_STREAM_RASTERIZER rasterizer_state;
				D3D12_PIPELINE_STATE_STREAM_DEPTH_STENCIL depth_stencil_state;
				D3D12_PIPELINE_STATE_STREAM_RENDER_TARGET_FORMATS render_target_formats;
				D3D12_PIPELINE_STATE_STREAM_DEPTH_STENCIL_FORMAT depth_stencil_format;
				D3D12_PIPELINE_STATE_STREAM_SAMPLE_DESC sample_desc;
				D3D12_PIPELINE_STATE_STREAM_FLAGS flags;
			} stream_data = {};

			stream_data.root_signature.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE;
			stream_data.root_signature.data = reinterpret_cast<ID3D12RootSignature *>(layout.handle);
			stream_data.as.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS;
			reshade::d3d12::convert_shader_desc(as_desc, stream_data.as.data);
			stream_data.ms.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS;
			reshade::d3d12::convert_shader_desc(ms_desc, stream_data.ms.data);
			stream_data.ps.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS;
			reshade::d3d12::convert_shader_desc(ps_desc, stream_data.ps.data);
			stream_data.blend_state.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND;
			reshade::d3d12::convert_blend_desc(blend_desc, stream_data.blend_state.data);
			stream_data.sample_mask.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_MASK;
			stream_data.sample_mask.data = sample_mask;
			stream_data.rasterizer_state.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER;
			reshade::d3d12::convert_rasterizer_desc(rasterizer_desc, stream_data.rasterizer_state.data);
			stream_data.depth_stencil_state.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL;
			reshade::d3d12::convert_depth_stencil_desc(depth_stencil_desc, stream_data.depth_stencil_state.data);
			stream_data.render_target_formats.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS;
			stream_data.render_target_formats.data.NumRenderTargets = render_target_formats.count;
			for (uint32_t i = 0; i < render_target_formats.count; ++i)
				stream_data.render_target_formats.data.RTFormats[i] = reshade::d3d12::convert_format(static_cast<const api::format *>(render_target_formats.data)[i]);
			stream_data.depth_stencil_format.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT;
			stream_data.depth_stencil_format.data = reshade::d3d12::convert_format(depth_stencil_format);
			stream_data.sample_desc.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC;
			stream_data.sample_desc.data.Count = sample_count;
			stream_data.flags.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_FLAGS;
			stream_data.flags.data = dynamic_depth_bias ? D3D12_PIPELINE_STATE_FLAG_DYNAMIC_DEPTH_BIAS : D3D12_PIPELINE_STATE_FLAG_NONE;

			D3D12_PIPELINE_STATE_STREAM_DESC stream_desc;
			stream_desc.pPipelineStateSubobjectStream = &stream_data;
			stream_desc.SizeInBytes = sizeof(stream_data);

			if (com_ptr<ID3D12PipelineState> pipeline;
				SUCCEEDED(device2->CreatePipelineState(&stream_desc, IID_PPV_ARGS(&pipeline))))
			{
				pipeline_extra_data extra_data;
				extra_data.topology = convert_primitive_topology(topology);
				std::copy_n(blend_desc.blend_constant, 4, extra_data.blend_constant);

				pipeline->SetPrivateData(extra_data_guid, sizeof(extra_data), &extra_data);

				*out_pipeline = to_handle(pipeline.release());
				return true;
			}
		}
	}
	else
	{
		D3D12_GRAPHICS_PIPELINE_STATE_DESC internal_desc = {};
		internal_desc.pRootSignature = reinterpret_cast<ID3D12RootSignature *>(layout.handle);
		reshade::d3d12::convert_shader_desc(vs_desc, internal_desc.VS);
		reshade::d3d12::convert_shader_desc(ps_desc, internal_desc.PS);
		reshade::d3d12::convert_shader_desc(ds_desc, internal_desc.DS);
		reshade::d3d12::convert_shader_desc(hs_desc, internal_desc.HS);
		reshade::d3d12::convert_shader_desc(gs_desc, internal_desc.GS);
		reshade::d3d12::convert_stream_output_desc(stream_output_desc, internal_desc.StreamOutput);
		reshade::d3d12::convert_blend_desc(blend_desc, internal_desc.BlendState);
		internal_desc.SampleMask = sample_mask;
		reshade::d3d12::convert_rasterizer_desc(rasterizer_desc, internal_desc.RasterizerState);
		reshade::d3d12::convert_depth_stencil_desc(depth_stencil_desc, internal_desc.DepthStencilState);

		std::vector<D3D12_INPUT_ELEMENT_DESC> internal_input_layout_desc(input_layout_desc.count);
		for (uint32_t i = 0; i < input_layout_desc.count; ++i)
			reshade::d3d12::convert_input_element(static_cast<const api::input_element *>(input_layout_desc.data)[i], internal_input_layout_desc[i]);
		internal_desc.InputLayout.NumElements = static_cast<UINT>(internal_input_layout_desc.size());
		internal_desc.InputLayout.pInputElementDescs = internal_input_layout_desc.data();

		internal_desc.PrimitiveTopologyType = reshade::d3d12::convert_primitive_topology_type(topology);

		internal_desc.NumRenderTargets = render_target_formats.count;
		for (uint32_t i = 0; i < render_target_formats.count; ++i)
			internal_desc.RTVFormats[i] = reshade::d3d12::convert_format(static_cast<const api::format *>(render_target_formats.data)[i]);
		internal_desc.DSVFormat = reshade::d3d12::convert_format(depth_stencil_format);

		internal_desc.SampleDesc.Count = sample_count;

		internal_desc.Flags = dynamic_depth_bias ? D3D12_PIPELINE_STATE_FLAG_DYNAMIC_DEPTH_BIAS : D3D12_PIPELINE_STATE_FLAG_NONE;

		if (com_ptr<ID3D12PipelineState> pipeline;
			SUCCEEDED(_orig->CreateGraphicsPipelineState(&internal_desc, IID_PPV_ARGS(&pipeline))))
		{
			pipeline_extra_data extra_data;
			extra_data.topology = convert_primitive_topology(topology);
			std::copy_n(blend_desc.blend_constant, 4, extra_data.blend_constant);

			pipeline->SetPrivateData(extra_data_guid, sizeof(extra_data), &extra_data);

			*out_pipeline = to_handle(pipeline.release());
			return true;
		}
	}

exit_failure:
	*out_pipeline = { 0 };
	return false;
}
void reshade::d3d12::device_impl::destroy_pipeline(api::pipeline pipeline)
{
	if (pipeline != 0)
		reinterpret_cast<IUnknown *>(pipeline.handle)->Release();
}

bool reshade::d3d12::device_impl::create_pipeline_layout(uint32_t param_count, const api::pipeline_layout_param *params, api::pipeline_layout *out_layout, D3D12_ROOT_SIGNATURE_FLAGS flags)
{
	*out_layout = { 0 };

	std::vector<D3D12_ROOT_PARAMETER1> internal_params;
	std::vector<D3D12_STATIC_SAMPLER_DESC> internal_static_samplers;
	std::vector<std::vector<D3D12_DESCRIPTOR_RANGE1>> internal_ranges(param_count);
	std::vector<std::pair<D3D12_DESCRIPTOR_HEAP_TYPE, UINT>> set_ranges(param_count);
	api::shader_stage global_visibility_mask = static_cast<api::shader_stage>(0);

	const auto add_internal_param = [&internal_params](uint32_t index) -> D3D12_ROOT_PARAMETER1 & {
		const uint32_t prev_size = static_cast<uint32_t>(internal_params.size());
		if (index >= prev_size)
			internal_params.resize(index + 1);

		// Pad with dummy parameters (to prevent root signature creation from failing)
		for (uint32_t i = prev_size; i < index; ++i)
		{
			D3D12_ROOT_PARAMETER1 &param = internal_params[i];
			param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
			param.Constants.ShaderRegister = i;
			param.Constants.RegisterSpace = 255;
			param.Constants.Num32BitValues = 1;
		}

		return internal_params[index];
	};

	bool has_descriptor_tables = false;

	for (uint32_t i = 0; i < param_count; ++i)
	{
		set_ranges[i] = { D3D12_DESCRIPTOR_HEAP_TYPE_NUM_TYPES, 0 };

		if (params[i].type != api::pipeline_layout_param_type::push_constants)
		{
			bool push_descriptors = (params[i].type == api::pipeline_layout_param_type::push_descriptors);
			const bool with_flags = (params[i].type == api::pipeline_layout_param_type::descriptor_table_with_flags || params[i].type == api::pipeline_layout_param_type::push_descriptors_with_ranges_and_flags);
			const uint32_t range_count = push_descriptors ? 1 : with_flags ? params[i].descriptor_table_with_flags.count : params[i].descriptor_table.count;
			const api::descriptor_range *range = push_descriptors ? &params[i].push_descriptors : with_flags ? params[i].descriptor_table_with_flags.ranges : params[i].descriptor_table.ranges;
			push_descriptors |= (params[i].type == api::pipeline_layout_param_type::push_descriptors_with_ranges || params[i].type == api::pipeline_layout_param_type::push_descriptors_with_ranges_and_flags);

			if (range_count == 0 || range->count == 0)
				continue;

			const D3D12_DESCRIPTOR_HEAP_TYPE heap_type = convert_descriptor_type_to_heap_type(range->type);
			set_ranges[i].first = heap_type;

			if (push_descriptors && range_count == 1 && range->binding == 0 && range->count == 1 &&
				heap_type == D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV &&
				range->type != api::descriptor_type::texture_shader_resource_view &&
				range->type != api::descriptor_type::texture_unordered_access_view)
			{
				D3D12_ROOT_PARAMETER1 &internal_param = add_internal_param(i);

				switch (range->type)
				{
				case api::descriptor_type::constant_buffer:
					internal_param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
					break;
				case api::descriptor_type::buffer_shader_resource_view:
				case api::descriptor_type::acceleration_structure:
					internal_param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
					break;
				case api::descriptor_type::buffer_unordered_access_view:
					internal_param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
					break;
				default:
					return false;
				}

				internal_param.Descriptor.ShaderRegister = range->dx_register_index;
				internal_param.Descriptor.RegisterSpace = range->dx_register_space;
				internal_param.ShaderVisibility = convert_shader_visibility(range->visibility);

				global_visibility_mask |= range->visibility;
				continue;
			}

			internal_ranges[i].reserve(range_count);

			api::shader_stage visibility_mask = static_cast<api::shader_stage>(0);

			for (uint32_t k = 0; k < range_count; ++k, range = (with_flags ? static_cast<const api::descriptor_range_with_flags *>(range) + 1 : range + 1))
			{
				assert(range->array_size <= 1);

				if (range->count == 0)
					continue;

				if (with_flags && range->type == api::descriptor_type::sampler && static_cast<const api::descriptor_range_with_flags *>(range)->static_samplers != nullptr)
				{
					for (uint32_t j = 0; j < range->count; ++j)
					{
						D3D12_STATIC_SAMPLER_DESC &internal_static_sampler = internal_static_samplers.emplace_back();
						convert_sampler_desc(static_cast<const api::descriptor_range_with_flags *>(range)->static_samplers[j], internal_static_sampler);

						internal_static_sampler.ShaderRegister = range->dx_register_index + j;
						internal_static_sampler.RegisterSpace = range->dx_register_space;
						internal_static_sampler.ShaderVisibility = convert_shader_visibility(range->visibility);
					}

					global_visibility_mask |= range->visibility;
					continue;
				}

				D3D12_DESCRIPTOR_RANGE1 &internal_range = internal_ranges[i].emplace_back();
				internal_range.RangeType = convert_descriptor_type(range->type);
				internal_range.NumDescriptors = range->count;
				internal_range.BaseShaderRegister = range->dx_register_index;
				internal_range.RegisterSpace = range->dx_register_space;
				internal_range.Flags = with_flags ?
					convert_descriptor_range_flags(static_cast<const api::descriptor_range_with_flags *>(range)->flags) :
					range->type == api::descriptor_type::sampler ? D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE : D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE | D3D12_DESCRIPTOR_RANGE_FLAG_DATA_VOLATILE;
				internal_range.OffsetInDescriptorsFromTableStart = range->binding;

				visibility_mask |= range->visibility;

				// Cannot mix different descriptor heap types in a single descriptor table
				if (convert_descriptor_type_to_heap_type(range->type) != heap_type)
					return false;

				if (range->count != UINT32_MAX) // Don't count unbounded ranges
					set_ranges[i].second = std::max(set_ranges[i].second, range->binding + range->count);
			}

			if (internal_ranges[i].empty())
				continue; // Parameter only contains static samplers

			D3D12_ROOT_PARAMETER1 &internal_param = add_internal_param(i);
			internal_param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
			internal_param.DescriptorTable.NumDescriptorRanges = static_cast<uint32_t>(internal_ranges[i].size());
			internal_param.DescriptorTable.pDescriptorRanges = internal_ranges[i].data();
			internal_param.ShaderVisibility = convert_shader_visibility(visibility_mask);

			global_visibility_mask |= visibility_mask;

			has_descriptor_tables = true;
		}
		else
		{
			if (params[i].push_constants.binding != 0)
				return false;

			D3D12_ROOT_PARAMETER1 &internal_param = add_internal_param(i);
			internal_param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
			internal_param.Constants.ShaderRegister = params[i].push_constants.dx_register_index;
			internal_param.Constants.RegisterSpace = params[i].push_constants.dx_register_space;
			internal_param.Constants.Num32BitValues = params[i].push_constants.count;
			internal_param.ShaderVisibility = convert_shader_visibility(params[i].push_constants.visibility);

			global_visibility_mask |= params[i].push_constants.visibility;
		}
	}

	const auto D3D12SerializeVersionedRootSignature_orig = reinterpret_cast<decltype(&D3D12SerializeVersionedRootSignature)>(
		GetProcAddress(GetModuleHandleW(L"d3d12.dll"), "D3D12SerializeVersionedRootSignature"));
	assert(D3D12SerializeVersionedRootSignature_orig != nullptr);

	D3D12_VERSIONED_ROOT_SIGNATURE_DESC internal_desc = { D3D_ROOT_SIGNATURE_VERSION_1_1 };
	internal_desc.Desc_1_1.NumParameters = static_cast<uint32_t>(internal_params.size());
	internal_desc.Desc_1_1.pParameters = internal_params.data();
	internal_desc.Desc_1_1.NumStaticSamplers = static_cast<uint32_t>(internal_static_samplers.size());
	internal_desc.Desc_1_1.pStaticSamplers = internal_static_samplers.data();
	internal_desc.Desc_1_1.Flags = flags;

	if (flags == D3D12_ROOT_SIGNATURE_FLAG_NONE)
	{
		internal_desc.Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

		if ((global_visibility_mask & api::shader_stage::vertex) == 0)
			internal_desc.Desc_1_1.Flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_VERTEX_SHADER_ROOT_ACCESS;
		if ((global_visibility_mask & api::shader_stage::hull) == 0)
			internal_desc.Desc_1_1.Flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS;
		if ((global_visibility_mask & api::shader_stage::domain) == 0)
			internal_desc.Desc_1_1.Flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS;
		if ((global_visibility_mask & api::shader_stage::geometry) == 0)
			internal_desc.Desc_1_1.Flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS;
		if ((global_visibility_mask & api::shader_stage::pixel) == 0)
			internal_desc.Desc_1_1.Flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_PIXEL_SHADER_ROOT_ACCESS;

		if (D3D12_FEATURE_DATA_D3D12_OPTIONS7 options;
			SUCCEEDED(_orig->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &options, sizeof(options))) &&
			options.MeshShaderTier != D3D12_MESH_SHADER_TIER_NOT_SUPPORTED)
		{
			if ((global_visibility_mask & api::shader_stage::amplification) == 0)
				internal_desc.Desc_1_1.Flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_AMPLIFICATION_SHADER_ROOT_ACCESS;
			if ((global_visibility_mask & api::shader_stage::mesh) == 0)
				internal_desc.Desc_1_1.Flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_MESH_SHADER_ROOT_ACCESS;
		}

		if (!has_descriptor_tables)
		{
			if (std::pair<D3D12_FEATURE_DATA_SHADER_MODEL, D3D12_FEATURE_DATA_D3D12_OPTIONS> options = { { D3D_SHADER_MODEL_6_6 }, {} };
				SUCCEEDED(_orig->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &options.first, sizeof(options.first))) &&
				SUCCEEDED(_orig->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options.second, sizeof(options.second))) &&
				options.first.HighestShaderModel >= D3D_SHADER_MODEL_6_6 &&
				options.second.ResourceBindingTier >= D3D12_RESOURCE_BINDING_TIER_3)
				internal_desc.Desc_1_1.Flags |= D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED | D3D12_ROOT_SIGNATURE_FLAG_SAMPLER_HEAP_DIRECTLY_INDEXED;
		}
	}

	com_ptr<ID3DBlob> signature_blob, error_blob;
	com_ptr<ID3D12RootSignature> signature;
	if (SUCCEEDED(D3D12SerializeVersionedRootSignature_orig(&internal_desc, &signature_blob, &error_blob)) &&
		SUCCEEDED(_orig->CreateRootSignature(0, signature_blob->GetBufferPointer(), signature_blob->GetBufferSize(), IID_PPV_ARGS(&signature))))
	{
		pipeline_layout_extra_data extra_data;
		extra_data.ranges = nullptr;
		UINT extra_data_size = sizeof(extra_data);

		// D3D12 runtime returns the same root signature object for identical input blobs, just with the reference count increased
		// Do not overwrite the existing attached extra data in this case
		if (signature.ref_count() == 1 || FAILED(signature->GetPrivateData(extra_data_guid, &extra_data_size, &extra_data)))
		{
			extra_data.ranges = new std::pair<D3D12_DESCRIPTOR_HEAP_TYPE, UINT>[param_count];
			std::copy_n(set_ranges.begin(), param_count, const_cast<std::pair<D3D12_DESCRIPTOR_HEAP_TYPE, UINT> *>(extra_data.ranges));

			signature->SetPrivateData(extra_data_guid, sizeof(extra_data), &extra_data);
		}
		else
		{
#ifndef NDEBUG
			if (extra_data.ranges != nullptr)
				for (uint32_t i = 0; i < param_count; ++i)
					assert(extra_data.ranges[i] == set_ranges[i]);
#endif
		}

		*out_layout = to_handle(signature.release());
		return true;
	}
	else
	{
		if (error_blob != nullptr)
			log::message(log::level::error, "Failed to create root signature: %s", static_cast<const char *>(error_blob->GetBufferPointer()));

		return false;
	}
}
bool reshade::d3d12::device_impl::create_pipeline_layout(uint32_t param_count, const api::pipeline_layout_param *params, api::pipeline_layout *out_layout)
{
	return create_pipeline_layout(param_count, params, out_layout, D3D12_ROOT_SIGNATURE_FLAG_NONE);
}
void reshade::d3d12::device_impl::destroy_pipeline_layout(api::pipeline_layout layout)
{
	if (layout == 0)
		return;

	const com_ptr<ID3D12RootSignature> signature(reinterpret_cast<ID3D12RootSignature *>(layout.handle), true);

	pipeline_layout_extra_data extra_data;
	UINT extra_data_size = sizeof(extra_data);
	// Only destroy attached extra data when this is the last reference to the root signature object
	if (signature.ref_count() == 1 && SUCCEEDED(signature->GetPrivateData(extra_data_guid, &extra_data_size, &extra_data)))
	{
		delete[] extra_data.ranges;
	}
}

bool reshade::d3d12::device_impl::allocate_descriptor_tables(uint32_t count, api::pipeline_layout layout, uint32_t layout_param, api::descriptor_table *out_tables)
{
	uint32_t total_count = 0;
	D3D12_DESCRIPTOR_HEAP_TYPE heap_type = D3D12_DESCRIPTOR_HEAP_TYPE_NUM_TYPES;

	if (const com_ptr<ID3D12RootSignature> signature = reinterpret_cast<ID3D12RootSignature *>(layout.handle))
	{
		pipeline_layout_extra_data extra_data;
		UINT extra_data_size = sizeof(extra_data);
		if (SUCCEEDED(signature->GetPrivateData(extra_data_guid, &extra_data_size, &extra_data)))
		{
			heap_type = extra_data.ranges[layout_param].first;
			total_count = extra_data.ranges[layout_param].second;
		}
	}

	if (total_count != 0 && total_count <= 0xFF)
	{
		assert(heap_type != D3D12_DESCRIPTOR_HEAP_TYPE_NUM_TYPES);

		for (uint32_t i = 0; i < count; ++i)
		{
			D3D12_CPU_DESCRIPTOR_HANDLE base_handle;
			D3D12_GPU_DESCRIPTOR_HANDLE base_handle_gpu;

			if (heap_type != D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER ?
					!_gpu_view_heap.allocate_static(total_count, base_handle, base_handle_gpu) :
					!_gpu_sampler_heap.allocate_static(total_count, base_handle, base_handle_gpu))
			{
				free_descriptor_tables(i, out_tables);
				goto exit_failure;
			}

			out_tables[i] = convert_to_descriptor_table(base_handle_gpu);
		}

		return true;
	}

exit_failure:
	for (uint32_t i = 0; i < count; ++i)
		out_tables[i] = { 0 };
	return false;
}
void reshade::d3d12::device_impl::free_descriptor_tables(uint32_t count, const api::descriptor_table *tables)
{
	for (uint32_t i = 0; i < count; ++i)
	{
		if (tables[i] == 0)
			continue;

		_gpu_view_heap.free(convert_to_original_gpu_descriptor_handle(tables[i]));
		_gpu_sampler_heap.free(convert_to_original_gpu_descriptor_handle(tables[i]));
	}
}

void reshade::d3d12::device_impl::get_descriptor_heap_offset(api::descriptor_table table, uint32_t binding, uint32_t array_offset, api::descriptor_heap *heap, uint32_t *offset) const
{
	assert(table != 0 && array_offset == 0 && heap != nullptr);

#if RESHADE_ADDON >= 2
	// Check if this is a D3D12_CPU_DESCRIPTOR_HANDLE or D3D12_GPU_DESCRIPTOR_HANDLE
	if ((table.handle & 0xF000000000000000ull) == 0xF000000000000000ull)
	{
		const size_t heap_index = (table.handle >> heap_index_start) & 0xFFFFFFF;
		assert(heap_index < _descriptor_heaps.size() && _descriptor_heaps[heap_index] != nullptr);

		*heap = to_handle(_descriptor_heaps[heap_index]);

		if (offset != nullptr)
		{
			const D3D12_DESCRIPTOR_HEAP_TYPE type = static_cast<D3D12_DESCRIPTOR_HEAP_TYPE>(table.handle & 0x3);
			*offset = ((table.handle & (((1ull << heap_index_start) - 1) ^ 0x7)) / _descriptor_handle_size[type]) + binding;
			assert(*offset < _descriptor_heaps[heap_index]->GetDesc().NumDescriptors);
		}
		return;
	}
#endif

	const D3D12_GPU_DESCRIPTOR_HANDLE handle_gpu = { table.handle };

#if RESHADE_ADDON >= 2
	const std::shared_lock<std::shared_mutex> lock(_descriptor_heaps_mutex);

	if (auto it = _heap_gpu_ranges.upper_bound(handle_gpu.ptr);
		it != _heap_gpu_ranges.begin())
	{
		--it;

		const UINT64 beg_gpu_handle = it->first;
		const UINT64 end_gpu_handle = it->second.first;

		if (handle_gpu.ptr >= beg_gpu_handle && handle_gpu.ptr < end_gpu_handle)
		{
			ID3D12DescriptorHeap *const heap_object = it->second.second;

			*heap = to_handle(heap_object);

			if (offset != nullptr)
			{
				const D3D12_DESCRIPTOR_HEAP_TYPE type = heap_object->GetDesc().Type;
				*offset = static_cast<uint32_t>((handle_gpu.ptr - heap_object->GetGPUDescriptorHandleForHeapStart().ptr) / _descriptor_handle_size[type]) + binding;
			}
			return;
		}
	}
#endif

	// The descriptor heaps used for internal descriptor tables are not registered, so check those separately
	if (_gpu_view_heap.contains(handle_gpu))
	{
		*heap = to_handle(_gpu_view_heap.get());

		if (offset != nullptr)
		{
			const D3D12_DESCRIPTOR_HEAP_TYPE type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
			*offset = static_cast<uint32_t>((handle_gpu.ptr - _gpu_view_heap.get()->GetGPUDescriptorHandleForHeapStart().ptr) / _descriptor_handle_size[type]) + binding;
		}
		return;
	}
	else if (_gpu_sampler_heap.contains(handle_gpu))
	{
		*heap = to_handle(_gpu_sampler_heap.get());

		if (offset != nullptr)
		{
			const D3D12_DESCRIPTOR_HEAP_TYPE type = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
			*offset = static_cast<uint32_t>((handle_gpu.ptr - _gpu_sampler_heap.get()->GetGPUDescriptorHandleForHeapStart().ptr) / _descriptor_handle_size[type]) + binding;
		}
		return;
	}

	assert(false);

	*heap = { 0 }; // Not implemented
	if (offset != nullptr)
		*offset = binding;
}

void reshade::d3d12::device_impl::copy_descriptor_tables(uint32_t count, const api::descriptor_table_copy *copies)
{
	D3D12_DESCRIPTOR_HEAP_TYPE heap_type = D3D12_DESCRIPTOR_HEAP_TYPE_NUM_TYPES;

	for (uint32_t i = 0; i < count; ++i)
	{
		const api::descriptor_table_copy &copy = copies[i];

		assert(copy.dest_array_offset == 0 && copy.source_array_offset == 0);

		D3D12_CPU_DESCRIPTOR_HANDLE dst_range_start = convert_to_original_cpu_descriptor_handle(copy.dest_table, &heap_type);
		dst_range_start = offset_descriptor_handle(dst_range_start, copy.dest_binding, heap_type);
		D3D12_CPU_DESCRIPTOR_HANDLE src_range_start = convert_to_original_cpu_descriptor_handle(copy.source_table, &heap_type);
		src_range_start = offset_descriptor_handle(src_range_start, copy.source_binding, heap_type);

		_orig->CopyDescriptorsSimple(copy.count, dst_range_start, src_range_start, heap_type);
	}
}
void reshade::d3d12::device_impl::update_descriptor_tables(uint32_t count, const api::descriptor_table_update *updates)
{
	D3D12_DESCRIPTOR_HEAP_TYPE heap_type = D3D12_DESCRIPTOR_HEAP_TYPE_NUM_TYPES;

	for (uint32_t i = 0; i < count; ++i)
	{
		const api::descriptor_table_update &update = updates[i];

		assert(update.array_offset == 0);

		D3D12_CPU_DESCRIPTOR_HANDLE dst_range_start = convert_to_original_cpu_descriptor_handle(update.table, &heap_type);
		dst_range_start = offset_descriptor_handle(dst_range_start, update.binding, heap_type);

		assert(convert_descriptor_type_to_heap_type(update.type) == heap_type);

		if (update.type == api::descriptor_type::constant_buffer)
		{
			for (uint32_t k = 0; k < update.count; ++k, dst_range_start.ptr += _descriptor_handle_size[heap_type])
			{
				const auto &view_range = static_cast<const api::buffer_range *>(update.descriptors)[k];

				D3D12_CONSTANT_BUFFER_VIEW_DESC view_desc = {}; // Zero-initialized description creates a null descriptor
				if (view_range.buffer != 0)
				{
					view_desc.BufferLocation = get_resource_gpu_address(view_range.buffer) + view_range.offset;
					view_desc.SizeInBytes = static_cast<UINT>(view_range.size == UINT64_MAX ? reinterpret_cast<ID3D12Resource *>(view_range.buffer.handle)->GetDesc().Width - view_range.offset : view_range.size);
				}

				_orig->CreateConstantBufferView(&view_desc, dst_range_start);
			}
		}
		else if (
			update.type == api::descriptor_type::sampler ||
			update.type == api::descriptor_type::buffer_shader_resource_view ||
			update.type == api::descriptor_type::buffer_unordered_access_view ||
			update.type == api::descriptor_type::texture_shader_resource_view ||
			update.type == api::descriptor_type::texture_unordered_access_view)
		{
#ifndef _WIN64
			std::vector<UINT> src_range_sizes(update.count, 1);
			std::vector<D3D12_CPU_DESCRIPTOR_HANDLE> src_handles(update.count);
			for (UINT k = 0; k < update.count; ++k)
				src_handles[k] = { static_cast<SIZE_T>(static_cast<const uint64_t *>(update.descriptors)[k]) };

			_orig->CopyDescriptors(1, &dst_range_start, &update.count, update.count, src_handles.data(), src_range_sizes.data(), heap_type);
#else
			static_assert(
				sizeof(D3D12_CPU_DESCRIPTOR_HANDLE) == sizeof(api::sampler) &&
				sizeof(D3D12_CPU_DESCRIPTOR_HANDLE) == sizeof(api::resource_view));

			std::vector<UINT> src_range_sizes(update.count, 1);
			_orig->CopyDescriptors(1, &dst_range_start, &update.count, update.count, static_cast<const D3D12_CPU_DESCRIPTOR_HANDLE *>(update.descriptors), src_range_sizes.data(), heap_type);
#endif
		}
		else if (update.type == api::descriptor_type::acceleration_structure)
		{
			for (uint32_t k = 0; k < update.count; ++k, dst_range_start.ptr += _descriptor_handle_size[heap_type])
			{
				D3D12_SHADER_RESOURCE_VIEW_DESC view_desc;
				view_desc.Format = DXGI_FORMAT_UNKNOWN;
				view_desc.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE;
				view_desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
				view_desc.RaytracingAccelerationStructure.Location = static_cast<const api::resource_view *>(update.descriptors)[k].handle;

				_orig->CreateShaderResourceView(nullptr, &view_desc, dst_range_start);
			}
		}
		else
		{
			assert(false);
		}
	}
}

bool reshade::d3d12::device_impl::create_query_heap(api::query_type type, uint32_t count, api::query_heap *out_heap)
{
	*out_heap = { 0 };

	std::vector<com_ptr<ID3D12Fence>> fences(count);
	for (uint32_t i = 0; i < count; i++)
		if (FAILED(_orig->CreateFence(0ull, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fences[i]))))
			return false;

	query_heap_extra_data extra_data = {};
	extra_data.count = count;

	if (type == api::query_type::acceleration_structure_size ||
		type == api::query_type::acceleration_structure_compacted_size ||
		type == api::query_type::acceleration_structure_serialization_size ||
		type == api::query_type::acceleration_structure_bottom_level_acceleration_structure_pointers)
	{
		D3D12_RESOURCE_DESC readback_desc = {};
		readback_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		readback_desc.Width = static_cast<UINT64>(count) * get_query_size(type).first;
		readback_desc.Height = 1;
		readback_desc.DepthOrArraySize = 1;
		readback_desc.MipLevels = 1;
		readback_desc.SampleDesc = { 1, 0 };
		readback_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		const D3D12_HEAP_PROPERTIES readback_heap_props = { D3D12_HEAP_TYPE_READBACK };

		com_ptr<ID3D12Resource> readback_resource;
		if (FAILED(_orig->CreateCommittedResource(&readback_heap_props, D3D12_HEAP_FLAG_NONE, &readback_desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback_resource))))
			return false;

		readback_desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
		const D3D12_HEAP_PROPERTIES postbuild_heap_props = { D3D12_HEAP_TYPE_DEFAULT };

		com_ptr<ID3D12Resource> postbuild_resource;
		if (FAILED(_orig->CreateCommittedResource(&postbuild_heap_props, D3D12_HEAP_FLAG_NONE, &readback_desc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&postbuild_resource))))
			return false;

		extra_data.readback_resource = readback_resource.release();
		extra_data.fences = new std::pair<ID3D12Fence *, UINT64>[count];
		for (uint32_t i = 0; i < extra_data.count; ++i)
			extra_data.fences[i] = std::make_pair(fences[i].release(), 1ull);

		postbuild_resource->SetPrivateData(extra_data_guid, sizeof(extra_data), &extra_data);

		*out_heap = { reinterpret_cast<uintptr_t>(postbuild_resource.release()) };
		return true;
	}

	D3D12_QUERY_HEAP_DESC internal_desc = {};
	internal_desc.Type = convert_query_type_to_heap_type(type);
	internal_desc.Count = count;

	com_ptr<ID3D12QueryHeap> object;

	if (com_ptr<ID3D12Device15> device15;
		FAILED(_orig->QueryInterface(&device15)) ||
		FAILED(device15->CreateQueryHeap1(&internal_desc, D3D12_QUERY_HEAP_FLAG_CPU_RESOLVE, IID_PPV_ARGS(&object))))
	{
		if (FAILED(_orig->CreateQueryHeap(&internal_desc, IID_PPV_ARGS(&object))))
			return false;

		D3D12_RESOURCE_DESC readback_desc = {};
		readback_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		readback_desc.Width = static_cast<UINT64>(count) * get_query_size(type).first;
		readback_desc.Height = 1;
		readback_desc.DepthOrArraySize = 1;
		readback_desc.MipLevels = 1;
		readback_desc.SampleDesc = { 1, 0 };
		readback_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		const D3D12_HEAP_PROPERTIES readback_heap_props = { D3D12_HEAP_TYPE_READBACK };

		if (FAILED(_orig->CreateCommittedResource(&readback_heap_props, D3D12_HEAP_FLAG_NONE, &readback_desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&extra_data.readback_resource))))
			return false;
	}

	extra_data.fences = new std::pair<ID3D12Fence *, UINT64>[count];
	for (uint32_t i = 0; i < extra_data.count; ++i)
		// Start with fence value above the initial value, so that 'get_query_heap_results' will return false for the first frame as well
		extra_data.fences[i] = std::make_pair(fences[i].release(), 1ull);

	object->SetPrivateData(extra_data_guid, sizeof(extra_data), &extra_data);

	*out_heap = { reinterpret_cast<uintptr_t>(object.release()) };
	return true;
}
void reshade::d3d12::device_impl::destroy_query_heap(api::query_heap heap)
{
	if (heap == 0)
		return;

	const auto heap_object = reinterpret_cast<ID3D12QueryHeap *>(heap.handle);

	query_heap_extra_data extra_data;
	UINT extra_data_size = sizeof(extra_data);
	if (SUCCEEDED(heap_object->GetPrivateData(extra_data_guid, &extra_data_size, &extra_data)))
	{
		if (extra_data.readback_resource != nullptr)
			extra_data.readback_resource->Release();

		for (uint32_t i = 0; i < extra_data.count; ++i)
			extra_data.fences[i].first->Release();
		delete[] extra_data.fences;
	}

	heap_object->Release();
}

bool reshade::d3d12::device_impl::get_query_heap_results(api::query_heap heap, api::query_type type, uint32_t first, uint32_t count, void *results, uint32_t stride)
{
	assert(heap != 0);
	assert(stride >= sizeof(uint64_t));

	const auto heap_object = reinterpret_cast<ID3D12QueryHeap *>(heap.handle);

	query_heap_extra_data extra_data;
	UINT extra_data_size = sizeof(extra_data);
	if (SUCCEEDED(heap_object->GetPrivateData(extra_data_guid, &extra_data_size, &extra_data)))
	{
		for (size_t i = 0; i < count; ++i)
		{
			const std::pair<ID3D12Fence *, UINT64> &fence = extra_data.fences[i + first];

			// Verify that the query has finished executing on the GPU (resolving incomplete or uninitialized queries is undefined behavior)
			if (fence.first->GetCompletedValue() < fence.second)
				return false;
		}

		const std::pair<uint32_t, uint32_t> query_size_and_offset = get_query_size(type);

		// Heaps without a readback resource were created with CPU resolve support (see 'create_query_heap')
		if (extra_data.readback_resource == nullptr)
		{
			com_ptr<ID3D12Device15> device15;
			if (stride != query_size_and_offset.first || FAILED(_orig->QueryInterface(&device15)))
				return false;

			return SUCCEEDED(device15->ResolveQueryData(heap_object, convert_query_type(type), first, count, results));
		}

		const D3D12_RANGE read_range = { static_cast<SIZE_T>(first) * query_size_and_offset.first, (static_cast<SIZE_T>(first) + static_cast<SIZE_T>(count)) * query_size_and_offset.first };
		const D3D12_RANGE write_range = { 0, 0 };

		void *mapped_data = nullptr;
		if (SUCCEEDED(ID3D12Resource_Map(extra_data.readback_resource, 0, &read_range, &mapped_data)))
		{
			for (size_t i = 0; i < count; ++i)
				std::memcpy(static_cast<uint8_t *>(results) + i * stride, static_cast<uint8_t *>(mapped_data) + query_size_and_offset.second + static_cast<size_t>(first + i) * query_size_and_offset.first, std::min(stride, query_size_and_offset.first - query_size_and_offset.second));

			ID3D12Resource_Unmap(extra_data.readback_resource, 0, &write_range);

			return true;
		}
	}

	return false;
}

void reshade::d3d12::device_impl::set_resource_name(api::resource resource, const char *name)
{
	assert(resource != 0);

	const size_t debug_name_len = std::strlen(name);
	std::wstring debug_name_wide;
	debug_name_wide.reserve(debug_name_len + 1);
	utf8::unchecked::utf8to16(name, name + debug_name_len, std::back_inserter(debug_name_wide));

	reinterpret_cast<ID3D12Resource *>(resource.handle)->SetName(debug_name_wide.c_str());
}

bool reshade::d3d12::device_impl::create_fence(uint64_t initial_value, api::fence_flags flags, api::fence *out_fence, HANDLE *shared_handle)
{
	*out_fence = { 0 };

	com_ptr<ID3D12Fence> object;

	const bool is_shared = (flags & api::fence_flags::shared) != 0;
	if (is_shared)
	{
		// Only NT handles are supported
		if (shared_handle == nullptr || (flags & api::fence_flags::shared_nt_handle) == 0)
			return false;

		if (*shared_handle != nullptr)
		{
			if (SUCCEEDED(_orig->OpenSharedHandle(*shared_handle, IID_PPV_ARGS(&object))))
			{
				*out_fence = to_handle(object.release());
				return true;
			}

			return false;
		}
	}

	if (SUCCEEDED(_orig->CreateFence(initial_value, convert_fence_flags(flags), IID_PPV_ARGS(&object))))
	{
		if (is_shared && FAILED(_orig->CreateSharedHandle(object.get(), nullptr, GENERIC_ALL, nullptr, shared_handle)))
			return false;

		*out_fence = to_handle(object.release());
		return true;
	}

	return false;
}
void reshade::d3d12::device_impl::destroy_fence(api::fence fence)
{
	if (fence == 0)
		return;

	reinterpret_cast<ID3D12Fence *>(fence.handle)->Release();
}

uint64_t reshade::d3d12::device_impl::get_completed_fence_value(api::fence fence) const
{
	return reinterpret_cast<ID3D12Fence *>(fence.handle)->GetCompletedValue();
}

bool reshade::d3d12::device_impl::wait(api::fence fence, uint64_t value, uint64_t timeout)
{
	if (value <= reinterpret_cast<ID3D12Fence *>(fence.handle)->GetCompletedValue())
		return true;

	DWORD res = WAIT_FAILED;

	const HANDLE temp_event = CreateEvent(nullptr, FALSE, FALSE, nullptr);
	if (temp_event == nullptr)
		return false;
	if (SUCCEEDED(reinterpret_cast<ID3D12Fence *>(fence.handle)->SetEventOnCompletion(value, temp_event)))
		res = WaitForSingleObject(temp_event, (timeout == UINT64_MAX) ? INFINITE : (timeout / 1000000) & 0xFFFFFFFF);

	CloseHandle(temp_event);
	return res == WAIT_OBJECT_0;
}
bool reshade::d3d12::device_impl::signal(api::fence fence, uint64_t value)
{
	return SUCCEEDED(reinterpret_cast<ID3D12Fence *>(fence.handle)->Signal(value));
}

void reshade::d3d12::device_impl::get_acceleration_structure_size(api::acceleration_structure_type type, api::acceleration_structure_build_flags flags, uint32_t input_count, const api::acceleration_structure_build_input *inputs, uint64_t *out_size, uint64_t *out_build_scratch_size, uint64_t *out_update_scratch_size) const
{
	com_ptr<ID3D12Device5> device5;
	if (FAILED(_orig->QueryInterface(&device5)))
	{
		if (out_size != nullptr)
			*out_size = 0;
		if (out_build_scratch_size != nullptr)
			*out_build_scratch_size = 0;
		if (out_update_scratch_size != nullptr)
			*out_update_scratch_size = 0;
		return;
	}

	D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS desc = {};
	desc.Type = convert_acceleration_structure_type(type);
	desc.Flags = convert_acceleration_structure_build_flags(flags, api::acceleration_structure_build_mode::build);
	desc.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;

	std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> geometries(input_count);
	if (type == api::acceleration_structure_type::top_level)
	{
		assert(input_count == 1 && inputs->type == api::acceleration_structure_build_input_type::instances);

		desc.NumDescs = inputs->instances.count;
		desc.DescsLayout = inputs->instances.array_of_pointers ? D3D12_ELEMENTS_LAYOUT_ARRAY_OF_POINTERS : D3D12_ELEMENTS_LAYOUT_ARRAY;
		desc.InstanceDescs = inputs->instances.gpu_address;
	}
	else
	{
		for (uint32_t i = 0; i < input_count; ++i)
			convert_acceleration_structure_build_input(inputs[i], geometries[i]);

		desc.NumDescs = static_cast<UINT>(geometries.size());
		desc.pGeometryDescs = geometries.data();
	}

	D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info = {};
	device5->GetRaytracingAccelerationStructurePrebuildInfo(&desc, &info);

	if (out_size != nullptr)
		*out_size = info.ResultDataMaxSizeInBytes;
	if (out_build_scratch_size != nullptr)
		*out_build_scratch_size = info.ScratchDataSizeInBytes;
	if (out_update_scratch_size != nullptr)
		*out_update_scratch_size = info.UpdateScratchDataSizeInBytes;
}

bool reshade::d3d12::device_impl::get_pipeline_shader_group_handles(api::pipeline pipeline, uint32_t first, uint32_t count, void *out_handles)
{
	com_ptr<ID3D12StateObjectProperties> props;
	if (pipeline == 0 ||
		FAILED(reinterpret_cast<IUnknown *>(pipeline.handle)->QueryInterface(&props)))
		return false;

	for (uint32_t i = 0; i < count; ++i)
	{
		// Shader groups are exported under a name derived from their index (see 'create_pipeline')
		const std::wstring group_export = L"Group" + std::to_wstring(first + i);

		void *const identifier = props->GetShaderIdentifier(group_export.c_str());
		if (identifier == nullptr)
			return false;

		std::memcpy(static_cast<uint8_t *>(out_handles) + i * D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES, identifier, D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES);
	}

	return true;
}

void reshade::d3d12::device_impl::register_resource(ID3D12Resource *resource, [[maybe_unused]] bool acceleration_structure)
{
	assert(resource != nullptr);

#if RESHADE_ADDON >= 2
	if (const D3D12_RESOURCE_DESC desc = resource->GetDesc();
		desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER)
	{
		const D3D12_GPU_VIRTUAL_ADDRESS start_address = resource->GetGPUVirtualAddress();
		if (start_address == 0)
			return;

		const std::unique_lock<std::shared_mutex> lock(_buffer_gpu_addresses_mutex);

		// Placed resources may overwrite old resources
		_buffer_gpu_addresses.insert_or_assign(
			start_address,
			std::tuple<UINT64, ID3D12Resource *, bool >({ desc.Width, resource, acceleration_structure }));
	}
#endif
}
void reshade::d3d12::device_impl::unregister_resource(ID3D12Resource *resource)
{
	assert(resource != nullptr);

#if RESHADE_ADDON >= 2
	if (const D3D12_RESOURCE_DESC desc = resource->GetDesc();
		desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER)
	{
		const D3D12_GPU_VIRTUAL_ADDRESS start_address = resource->GetGPUVirtualAddress();

		const std::unique_lock<std::shared_mutex> lock(_buffer_gpu_addresses_mutex);

		if (const auto it = _buffer_gpu_addresses.find(start_address);
			it != _buffer_gpu_addresses.end() && std::get<ID3D12Resource *>(it->second) == resource)
			_buffer_gpu_addresses.erase(it);
	}
#endif

#if 0
	const std::unique_lock<std::shared_mutex> lock(_resource_view_mutex);

	// Remove all views that referenced this resource
	for (auto it = _views.begin(); it != _views.end();)
	{
		if (it->second.first == resource)
			it = _views.erase(it);
		else
			++it;
	}
#endif
}

void reshade::d3d12::device_impl::register_resource_view(D3D12_CPU_DESCRIPTOR_HANDLE handle, ID3D12Resource *resource, api::resource_view_desc desc)
{
	// Get default view description when none was provided
	if (resource != nullptr && desc.type == api::resource_view_type::unknown)
		desc = convert_resource_view_desc(resource->GetDesc());

	const std::unique_lock<std::shared_mutex> lock(_resource_view_mutex);

	_views.insert_or_assign(handle.ptr, std::make_pair(resource, std::move(desc)));
}
void reshade::d3d12::device_impl::register_resource_view(D3D12_CPU_DESCRIPTOR_HANDLE handle, D3D12_CPU_DESCRIPTOR_HANDLE source_handle)
{
	const std::unique_lock<std::shared_mutex> lock(_resource_view_mutex);

	if (const auto it = _views.find(source_handle.ptr); it != _views.end())
		_views.insert_or_assign(handle.ptr, it->second);
	else
		assert(false);
}

reshade::d3d12::command_list_immediate_impl *reshade::d3d12::device_impl::get_immediate_command_list()
{
	// Choosing the right queue is a delicate situation, since it is possible to deadlock when choosing a queue (and using 'flush') that is waiting on a fence yet to be signaled by the current thread
	// Alternatively could create a dedicated queue just for ReShade ...
	// For now, prefer the last immediate command list used on this thread, as that is less likely to wait on another thread to signal
	const auto last_immediate_command_list = command_list_immediate_impl::s_last_immediate_command_list;
	if (last_immediate_command_list != nullptr && last_immediate_command_list->get_device() == this)
		return last_immediate_command_list;
	// Otherwise fall back to the first immediate command list created
	assert(!_queues.empty());
	for (command_queue_impl *const queue : _queues)
		if (const auto immediate_command_list = static_cast<command_list_immediate_impl *>(queue->get_immediate_command_list()))
			return immediate_command_list;
	return nullptr;
}

#if RESHADE_ADDON >= 2
bool reshade::d3d12::device_impl::resolve_gpu_addresses(UINT count, const D3D12_GPU_VIRTUAL_ADDRESS *addresses, size_t address_stride, api::resource *out_resources, uint64_t *out_offsets, bool *out_acceleration_structures) const
{
	assert(out_offsets != nullptr && out_resources != nullptr);

	const std::shared_lock<std::shared_mutex> lock(_buffer_gpu_addresses_mutex);

	for (UINT i = 0; i < count; ++i)
	{
		const D3D12_GPU_VIRTUAL_ADDRESS address = *reinterpret_cast<const D3D12_GPU_VIRTUAL_ADDRESS *>(reinterpret_cast<const uint8_t *>(addresses) + i * address_stride);

		if (!address)
		{
			out_offsets[i] = 0;
			out_resources[i] = { 0 };
			continue;
		}

		// Find next resource placed above this address
		auto it = _buffer_gpu_addresses.upper_bound(address);
		if (_buffer_gpu_addresses.empty() || it == _buffer_gpu_addresses.begin()) // There is no entry, or all entries are greater than the address
			return false;

		// Go down to the resource before, which would be the one containing the address
		--it;

		const D3D12_GPU_VIRTUAL_ADDRESS start_address = it->first;
		const std::tuple<UINT64, ID3D12Resource *, bool> &buffer_info = it->second;

		// Verify that the address is actually within the address range of that resource
		const UINT64 address_offset = address - start_address;
		if (address_offset >= std::get<UINT64>(buffer_info))
			return false;

		out_offsets[i] = address_offset;
		out_resources[i] = to_handle(std::get<ID3D12Resource *>(buffer_info));
		if (out_acceleration_structures != nullptr)
			out_acceleration_structures[i] = std::get<bool>(buffer_info);
	}

	return true;
}
bool reshade::d3d12::device_impl::is_acceleration_structure_gpu_address(D3D12_GPU_VIRTUAL_ADDRESS address) const
{
	// Avoid any lookup when the address does not have the alignment required for acceleration structures
	if ((address % D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT) != 0)
		return false;

	api::resource resource;
	uint64_t offset;
	bool acceleration_structure = false;
	return resolve_gpu_addresses(1, &address, 0, &resource, &offset, &acceleration_structure) && acceleration_structure;
}

bool reshade::d3d12::device_impl::register_descriptor_heap(ID3D12DescriptorHeap *heap, D3D12_CPU_DESCRIPTOR_HANDLE *base_cpu_handle)
{
	base_cpu_handle->ptr = 0;

	const D3D12_DESCRIPTOR_HEAP_DESC heap_desc = heap->GetDesc();

#ifdef _WIN64
	static_assert((D3D12_MAX_SHADER_VISIBLE_DESCRIPTOR_HEAP_SIZE_TIER_2 * 32) < (1 << heap_index_start));
#endif
	if (_descriptor_handle_size[heap_desc.Type] < (1 << 3))
	{
		reshade::log::message(reshade::log::level::error, "Descriptor heap contains descriptors that are too small!");
		return false;
	}
	if ((static_cast<UINT64>(heap_desc.NumDescriptors) * _descriptor_handle_size[heap_desc.Type]) >= (1 << heap_index_start))
	{
		reshade::log::message(reshade::log::level::error, "Descriptor heap contains too many descriptors to fit into handle!");
		return false;
	}

	const UINT64 beg_gpu_handle = (heap_desc.Flags & D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE) != 0 ? heap->GetGPUDescriptorHandleForHeapStart().ptr : 0;
	const UINT64 end_gpu_handle = beg_gpu_handle + static_cast<UINT64>(heap_desc.NumDescriptors) * _descriptor_handle_size[heap_desc.Type];

	const std::unique_lock<std::shared_mutex> lock(_descriptor_heaps_mutex);

	// Find a free slot (index zero is never used, so that no internal descriptor handle can be zero)
	const auto it = std::find(_descriptor_heaps.begin() + 1, _descriptor_heaps.end(), nullptr);
	if (it == _descriptor_heaps.end())
	{
		reshade::log::message(reshade::log::level::error, "Failed to register descriptor heap %p, because there are too many descriptor heaps!", heap);
		return false;
	}

	*it = heap;

	if (beg_gpu_handle != 0)
		_heap_gpu_ranges[beg_gpu_handle] = { end_gpu_handle, heap };

	// Generate a descriptor handle of the following format:
	//   Bit  0 -  1: Heap type
	//   Bit  2 -  2: Heap flags
	//   Bit  3 - 27: Descriptor index
	//   Bit 28 - 55: Heap index
	//   Bit 56 - 63: Extra data

	const size_t heap_index = std::distance(_descriptor_heaps.begin(), it);
	assert(heap_index < (1ull << std::min(sizeof(SIZE_T) * 8 - heap_index_start, heap_index_start)));
	base_cpu_handle->ptr |= static_cast<SIZE_T>(heap_index) << heap_index_start;

	assert(heap_desc.Type <= 0x3);
	base_cpu_handle->ptr |= heap_desc.Type;
	assert(heap_desc.Flags <= 0x1);
	base_cpu_handle->ptr |= static_cast<SIZE_T>(heap_desc.Flags) << 2;

	return true;
}
void reshade::d3d12::device_impl::unregister_descriptor_heap(ID3D12DescriptorHeap *heap, D3D12_CPU_DESCRIPTOR_HANDLE base_cpu_handle)
{
	const size_t heap_index = (base_cpu_handle.ptr >> heap_index_start) & 0xFFFFFFF;
	if (heap_index == 0)
		return;

	const UINT64 beg_gpu_handle = ((base_cpu_handle.ptr >> 2) & D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE) != 0 ? heap->GetGPUDescriptorHandleForHeapStart().ptr : 0;

	const std::unique_lock<std::shared_mutex> lock(_descriptor_heaps_mutex);

	assert(heap_index < _descriptor_heaps.size() && _descriptor_heaps[heap_index] == heap);
	_descriptor_heaps[heap_index] = nullptr;

	if (beg_gpu_handle != 0)
		_heap_gpu_ranges.erase(beg_gpu_handle);
}

D3D12_CPU_DESCRIPTOR_HANDLE reshade::d3d12::device_impl::convert_to_original_cpu_descriptor_handle(D3D12_CPU_DESCRIPTOR_HANDLE handle) const
{
	const size_t heap_index = (handle.ptr >> heap_index_start) & 0xFFFFFFF;
	assert(heap_index < _descriptor_heaps.size() && _descriptor_heaps[heap_index] != nullptr);

	return { _descriptor_heaps[heap_index]->GetCPUDescriptorHandleForHeapStart().ptr + (handle.ptr & (((1ull << heap_index_start) - 1) ^ 0x7))};
}
#endif

D3D12_CPU_DESCRIPTOR_HANDLE reshade::d3d12::device_impl::convert_to_original_cpu_descriptor_handle(api::descriptor_table table, D3D12_DESCRIPTOR_HEAP_TYPE *type) const
{
#if RESHADE_ADDON >= 2
	// Check if this is a D3D12_CPU_DESCRIPTOR_HANDLE (rather than a D3D12_GPU_DESCRIPTOR_HANDLE)
	if ((table.handle & 0xF000000000000000ull) == 0xF000000000000000ull)
	{
		if (type != nullptr)
			*type = static_cast<D3D12_DESCRIPTOR_HEAP_TYPE>(table.handle & 0x3);

		return convert_to_original_cpu_descriptor_handle(D3D12_CPU_DESCRIPTOR_HANDLE { static_cast<SIZE_T>(table.handle ^ 0xF000000000000000ull) });
	}
#endif

	D3D12_CPU_DESCRIPTOR_HANDLE handle = { 0 };
	const D3D12_GPU_DESCRIPTOR_HANDLE handle_gpu = { table.handle };

#if RESHADE_ADDON >= 2
	const std::shared_lock<std::shared_mutex> lock(_descriptor_heaps_mutex);

	if (auto it = _heap_gpu_ranges.upper_bound(handle_gpu.ptr);
		it != _heap_gpu_ranges.begin())
	{
		--it;

		const UINT64 beg_gpu_handle = it->first;
		const UINT64 end_gpu_handle = it->second.first;

		if (handle_gpu.ptr >= beg_gpu_handle && handle_gpu.ptr < end_gpu_handle)
		{
			ID3D12DescriptorHeap *const heap_object = it->second.second;

			if (type != nullptr)
				*type = heap_object->GetDesc().Type;

			handle.ptr = heap_object->GetCPUDescriptorHandleForHeapStart().ptr + static_cast<SIZE_T>(handle_gpu.ptr - heap_object->GetGPUDescriptorHandleForHeapStart().ptr);
			return handle;
		}
	}
#endif

	// The descriptor heaps used for internal descriptor tables are not registered, so check those separately
	if (_gpu_view_heap.contains(handle_gpu))
	{
		if (type != nullptr)
			*type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
		_gpu_view_heap.convert_handle(handle_gpu, handle);
	}
	else if (_gpu_sampler_heap.contains(handle_gpu))
	{
		if (type != nullptr)
			*type = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
		_gpu_sampler_heap.convert_handle(handle_gpu, handle);
	}

	assert(handle.ptr != 0);
	return handle;
}

D3D12_GPU_DESCRIPTOR_HANDLE reshade::d3d12::device_impl::convert_to_original_gpu_descriptor_handle(api::descriptor_table table) const
{
#if RESHADE_ADDON >= 2
	// Check if this is a D3D12_CPU_DESCRIPTOR_HANDLE (rather than a D3D12_GPU_DESCRIPTOR_HANDLE)
	if ((table.handle & 0xF000000000000000ull) == 0xF000000000000000ull)
	{
		const size_t heap_index = (table.handle >> heap_index_start) & 0xFFFFFFF;
		assert(heap_index < _descriptor_heaps.size() && _descriptor_heaps[heap_index] != nullptr);
		assert(((table.handle >> 2) & D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE) != 0);

		return { _descriptor_heaps[heap_index]->GetGPUDescriptorHandleForHeapStart().ptr + (table.handle & (((1ull << heap_index_start) - 1) ^ 0x7))};
	}
#endif

	return { table.handle };
}
