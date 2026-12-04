/*
 * Copyright (C) 2021 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "d3d11_impl_device.hpp"
#include "d3d11_impl_type_convert.hpp"
#include "d3d11_extensions.hpp"
#include <cstring> // std::memcpy, std::strlen
#include <algorithm> // std::copy_n
#include <utf8/unchecked.h>

extern bool is_windows7();

static auto adapter_from_device(ID3D11Device *device, DXGI_ADAPTER_DESC *adapter_desc = nullptr) -> const com_ptr<IDXGIAdapter>
{
	com_ptr<IDXGIDevice> dxgi_device;
	if (FAILED(device->QueryInterface(&dxgi_device)))
		return nullptr;

	com_ptr<IDXGIAdapter> dxgi_adapter;
	if (FAILED(dxgi_device->GetAdapter(&dxgi_adapter)))
		return nullptr;

	if (adapter_desc != nullptr)
		dxgi_adapter->GetDesc(adapter_desc);
	return dxgi_adapter;
}

reshade::d3d11::device_impl::device_impl(ID3D11Device *device) :
	api_object_impl(device)
{
	load_driver_extensions();
}
reshade::d3d11::device_impl::~device_impl()
{
	unload_driver_extensions();
}

bool reshade::d3d11::device_impl::get_property(api::device_properties property, void *data) const
{
	switch (property)
	{
	case api::device_properties::api_version:
		*static_cast<uint32_t *>(data) = _orig->GetFeatureLevel();
		return true;
	case api::device_properties::driver_version:
		if (const auto dxgi_adapter = adapter_from_device(_orig))
		{
			LARGE_INTEGER umd_version = {};
			dxgi_adapter->CheckInterfaceSupport(IID_IDXGIDevice, &umd_version);
			*static_cast<uint32_t *>(data) = LOWORD(umd_version.LowPart) + (HIWORD(umd_version.LowPart) % 10) * 10000;
			return true;
		}
		return false;
	case api::device_properties::vendor_id:
		if (DXGI_ADAPTER_DESC adapter_desc;
			adapter_from_device(_orig, &adapter_desc))
		{
			*static_cast<uint32_t *>(data) = adapter_desc.VendorId;
			return true;
		}
		return false;
	case api::device_properties::device_id:
		if (DXGI_ADAPTER_DESC adapter_desc;
			adapter_from_device(_orig, &adapter_desc))
		{
			*static_cast<uint32_t *>(data) = adapter_desc.DeviceId;
			return true;
		}
		return false;
	case api::device_properties::description:
		if (DXGI_ADAPTER_DESC adapter_desc;
			adapter_from_device(_orig, &adapter_desc))
		{
			static_assert(std::size(adapter_desc.Description) <= 256);
			utf8::unchecked::utf16to8(adapter_desc.Description, adapter_desc.Description + std::size(adapter_desc.Description), static_cast<char *>(data));
			return true;
		}
		return false;
	case api::device_properties::adapter_luid:
		if (DXGI_ADAPTER_DESC adapter_desc;
			adapter_from_device(_orig, &adapter_desc))
		{
			*static_cast<LUID *>(data) = adapter_desc.AdapterLuid;
			return true;
		}
		return false;
	default:
		return false;
	}
}

bool reshade::d3d11::device_impl::check_capability(api::device_caps capability) const
{
	switch (capability)
	{
	case api::device_caps::compute_shader:
		// Feature level 10 and 10.1 support a limited form of DirectCompute, but it does not have support for RWTexture2D, so is not particularly useful
		// See https://docs.microsoft.com/windows/win32/direct3d11/direct3d-11-advanced-stages-compute-shader
		return _orig->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0;
	case api::device_caps::geometry_shader:
		return _orig->GetFeatureLevel() >= D3D_FEATURE_LEVEL_10_0;
	case api::device_caps::hull_and_domain_shader:
		return _orig->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0;
	case api::device_caps::logic_op:
		if (D3D11_FEATURE_DATA_D3D11_OPTIONS options;
			SUCCEEDED(_orig->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS, &options, sizeof(options))))
			return options.OutputMergerLogicOp;
		return false;
	case api::device_caps::dual_source_blend:
	case api::device_caps::independent_blend:
	case api::device_caps::fill_mode_non_solid:
		return true;
	case api::device_caps::conservative_rasterization:
		if (D3D11_FEATURE_DATA_D3D11_OPTIONS2 options;
			SUCCEEDED(_orig->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS2, &options, sizeof(options))))
			return options.ConservativeRasterizationTier != D3D11_CONSERVATIVE_RASTERIZATION_NOT_SUPPORTED;
		return false;
	case api::device_caps::bind_render_targets_and_depth_stencil:
	case api::device_caps::multi_viewport:
		return true;
	case api::device_caps::partial_push_constant_updates:
		return false;
	case api::device_caps::partial_push_descriptor_updates:
	case api::device_caps::draw_instanced:
	case api::device_caps::draw_or_dispatch_indirect:
	case api::device_caps::copy_buffer_region:
		return true;
	case api::device_caps::copy_buffer_to_texture:
	case api::device_caps::blit:
	case api::device_caps::resolve_region:
	case api::device_caps::copy_query_heap_results:
		return false;
	case api::device_caps::sampler_compare:
	case api::device_caps::sampler_anisotropic:
		return true;
	case api::device_caps::sampler_with_resource_view:
		return false;
	case api::device_caps::shared_resource:
		return true;
	case api::device_caps::shared_resource_nt_handle:
		return _orig->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_1 && !is_windows7();
	case api::device_caps::resolve_depth_stencil:
		return false;
	case api::device_caps::shared_fence:
	case api::device_caps::shared_fence_nt_handle:
		if (com_ptr<ID3D11Device5> device5;
			SUCCEEDED(_orig->QueryInterface(&device5)))
			return true;
		else
			return false;
	case api::device_caps::amplification_and_mesh_shader:
	case api::device_caps::ray_tracing:
		return false;
	case api::device_caps::update_buffer_region_command:
	case api::device_caps::update_texture_region_command:
		return true;
	case api::device_caps::gpu_upload_heap:
		if (D3D11_FEATURE_DATA_D3D11_OPTIONS2 options;
			SUCCEEDED(_orig->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS2, &options, sizeof(options))))
			return options.MapOnDefaultTextures;
		return false;
	default:
		return false;
	}
}
bool reshade::d3d11::device_impl::check_format_support(api::format format, api::resource_usage usage) const
{
	UINT support = 0;
	if (FAILED(_orig->CheckFormatSupport(convert_format(format), &support)))
		return false;

	if ((usage & api::resource_usage::depth_stencil) != 0 && (support & D3D11_FORMAT_SUPPORT_DEPTH_STENCIL) == 0)
		return false;
	if ((usage & api::resource_usage::render_target) != 0 && (support & D3D11_FORMAT_SUPPORT_RENDER_TARGET) == 0)
		return false;
	if ((usage & api::resource_usage::shader_resource) != 0 && (support & (D3D11_FORMAT_SUPPORT_SHADER_LOAD | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE)) == 0)
		return false;
	if ((usage & api::resource_usage::unordered_access) != 0 && (support & D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW) == 0)
		return false;

	if ((usage & (api::resource_usage::resolve_source | api::resource_usage::resolve_dest)) != 0 && (support & D3D11_FORMAT_SUPPORT_MULTISAMPLE_RESOLVE) == 0)
		return false;

	return true;
}

bool reshade::d3d11::device_impl::create_sampler(const api::sampler_desc &desc, api::sampler *out_sampler)
{
	D3D11_SAMPLER_DESC internal_desc = {};
	convert_sampler_desc(desc, internal_desc);

	if (com_ptr<ID3D11SamplerState> object;
		SUCCEEDED(_orig->CreateSamplerState(&internal_desc, &object)))
	{
		*out_sampler = to_handle(object.release());
		return true;
	}
	else
	{
		*out_sampler = { 0 };
		return false;
	}
}
void reshade::d3d11::device_impl::destroy_sampler(api::sampler sampler)
{
	if (sampler != 0)
		reinterpret_cast<IUnknown *>(sampler.handle)->Release();
}

static bool get_shared_resource(bool nt_handle, ID3D11Resource *object, HANDLE *shared_handle)
{
	if (!nt_handle)
	{
		com_ptr<IDXGIResource> object_dxgi;
		return SUCCEEDED(object->QueryInterface(&object_dxgi)) && SUCCEEDED(object_dxgi->GetSharedHandle(shared_handle));
	}
	else
	{
		com_ptr<IDXGIResource1> object_dxgi;
		return SUCCEEDED(object->QueryInterface(&object_dxgi)) && SUCCEEDED(object_dxgi->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, shared_handle));
	}
}
static bool open_shared_resource(bool nt_handle, HANDLE shared_handle, ID3D11Device *device, REFIID iid, void **out_object)
{
	if (!nt_handle)
	{
		return SUCCEEDED(device->OpenSharedResource(shared_handle, iid, out_object));
	}
	else
	{
		com_ptr<ID3D11Device1> device1;
		return SUCCEEDED(device->QueryInterface(&device1)) && SUCCEEDED(device1->OpenSharedResource1(shared_handle, iid, out_object));
	}
}

bool reshade::d3d11::device_impl::create_resource(const api::resource_desc &desc, const api::subresource_data *initial_data, api::resource_usage, api::resource *out_resource, HANDLE *shared_handle)
{
	*out_resource = { 0 };

	const bool is_shared = (desc.flags & api::resource_flags::shared) != 0;
	if (is_shared)
	{
		if (shared_handle == nullptr)
			return false;

		if (*shared_handle != nullptr)
		{
			assert(initial_data == nullptr);

			if (com_ptr<ID3D11Resource> object;
				open_shared_resource((desc.flags & api::resource_flags::shared_nt_handle) != 0, *shared_handle, _orig, IID_PPV_ARGS(&object)))
			{
				*out_resource = to_handle(object.release());
				return true;
			}
			else
			{
				return false;
			}
		}
	}

	switch (desc.type)
	{
	case api::resource_type::buffer:
		{
			D3D11_BUFFER_DESC internal_desc = {};
			convert_resource_desc(desc, internal_desc);

			if (com_ptr<ID3D11Buffer> object;
				SUCCEEDED(_orig->CreateBuffer(&internal_desc, reinterpret_cast<const D3D11_SUBRESOURCE_DATA *>(initial_data), &object)))
			{
				if (is_shared && !get_shared_resource((desc.flags & api::resource_flags::shared_nt_handle) != 0, object.get(), shared_handle))
					break;

				*out_resource = to_handle(object.release());
				return true;
			}
		}
		break;
	case api::resource_type::texture_1d:
		{
			D3D11_TEXTURE1D_DESC internal_desc = {};
			convert_resource_desc(desc, internal_desc);

			if (com_ptr<ID3D11Texture1D> object;
				SUCCEEDED(_orig->CreateTexture1D(&internal_desc, reinterpret_cast<const D3D11_SUBRESOURCE_DATA *>(initial_data), &object)))
			{
				if (is_shared && !get_shared_resource((desc.flags & api::resource_flags::shared_nt_handle) != 0, object.get(), shared_handle))
					break;

				*out_resource = to_handle(object.release());
				return true;
			}
		}
		break;
	case api::resource_type::texture_2d:
		if (com_ptr<ID3D11Device3> device3;
			FAILED(_orig->QueryInterface(&device3)))
		{
			D3D11_TEXTURE2D_DESC internal_desc = {};
			convert_resource_desc(desc, internal_desc);

			if (com_ptr<ID3D11Texture2D> object;
				SUCCEEDED(_orig->CreateTexture2D(&internal_desc, reinterpret_cast<const D3D11_SUBRESOURCE_DATA *>(initial_data), &object)))
			{
				if (is_shared && !get_shared_resource((desc.flags & api::resource_flags::shared_nt_handle) != 0, object.get(), shared_handle))
					break;

				*out_resource = to_handle(object.release());
				return true;
			}
		}
		else
		{
			D3D11_TEXTURE2D_DESC1 internal_desc = {};
			convert_resource_desc(desc, internal_desc);

			if (com_ptr<ID3D11Texture2D1> object;
				SUCCEEDED(device3->CreateTexture2D1(&internal_desc, reinterpret_cast<const D3D11_SUBRESOURCE_DATA *>(initial_data), &object)))
			{
				if (is_shared && !get_shared_resource((desc.flags & api::resource_flags::shared_nt_handle) != 0, object.get(), shared_handle))
					break;

				*out_resource = to_handle(object.release());
				return true;
			}
		}
		break;
	case api::resource_type::texture_3d:
		if (com_ptr<ID3D11Device3> device3;
			FAILED(_orig->QueryInterface(&device3)))
		{
			D3D11_TEXTURE3D_DESC internal_desc = {};
			convert_resource_desc(desc, internal_desc);

			if (com_ptr<ID3D11Texture3D> object;
				SUCCEEDED(_orig->CreateTexture3D(&internal_desc, reinterpret_cast<const D3D11_SUBRESOURCE_DATA *>(initial_data), &object)))
			{
				if (is_shared && !get_shared_resource((desc.flags & api::resource_flags::shared_nt_handle) != 0, object.get(), shared_handle))
					break;

				*out_resource = to_handle(object.release());
				return true;
			}
		}
		else
		{
			D3D11_TEXTURE3D_DESC1 internal_desc = {};
			convert_resource_desc(desc, internal_desc);

			if (com_ptr<ID3D11Texture3D1> object;
				SUCCEEDED(device3->CreateTexture3D1(&internal_desc, reinterpret_cast<const D3D11_SUBRESOURCE_DATA *>(initial_data), &object)))
			{
				if (is_shared && !get_shared_resource((desc.flags & api::resource_flags::shared_nt_handle) != 0, object.get(), shared_handle))
					break;

				*out_resource = to_handle(object.release());
				return true;
			}
		}
		break;
	}

	return false;
}
void reshade::d3d11::device_impl::destroy_resource(api::resource resource)
{
	if (resource != 0)
		reinterpret_cast<IUnknown *>(resource.handle)->Release();
}

reshade::api::resource_desc reshade::d3d11::device_impl::get_resource_desc(api::resource resource) const
{
	assert(resource != 0);

	const auto object = reinterpret_cast<ID3D11Resource *>(resource.handle);

	D3D11_RESOURCE_DIMENSION dimension;
	object->GetType(&dimension);
	switch (dimension)
	{
	case D3D11_RESOURCE_DIMENSION_BUFFER:
		{
			D3D11_BUFFER_DESC internal_desc;
			static_cast<ID3D11Buffer *>(object)->GetDesc(&internal_desc);

			return convert_resource_desc(internal_desc);
		}
	case D3D11_RESOURCE_DIMENSION_TEXTURE1D:
		{
			D3D11_TEXTURE1D_DESC internal_desc;
			static_cast<ID3D11Texture1D *>(object)->GetDesc(&internal_desc);

			return convert_resource_desc(internal_desc);
		}
	case D3D11_RESOURCE_DIMENSION_TEXTURE2D:
		{
			D3D11_TEXTURE2D_DESC internal_desc;
			static_cast<ID3D11Texture2D *>(object)->GetDesc(&internal_desc);

			return convert_resource_desc(internal_desc);
		}
	case D3D11_RESOURCE_DIMENSION_TEXTURE3D:
		{
			D3D11_TEXTURE3D_DESC internal_desc;
			static_cast<ID3D11Texture3D *>(object)->GetDesc(&internal_desc);

			return convert_resource_desc(internal_desc);
		}
	default:
		{
			assert(false); // Not implemented
			return api::resource_desc();
		}
	}
}

bool reshade::d3d11::device_impl::create_resource_view(api::resource resource, api::resource_usage usage_type, const api::resource_view_desc &desc, api::resource_view *out_view)
{
	*out_view = { 0 };

	if (resource == 0)
		return false;

	// Cannot create a resource view with a typeless format
	assert(!api::format_is_typeless(desc.format));

	switch (usage_type)
	{
	case api::resource_usage::depth_stencil:
	case api::resource_usage::depth_stencil_read:
	case api::resource_usage::depth_stencil_write:
		{
			D3D11_DEPTH_STENCIL_VIEW_DESC internal_desc = {};
			convert_resource_view_desc(desc, internal_desc);

			if (usage_type == api::resource_usage::depth_stencil_read)
				internal_desc.Flags |= D3D11_DSV_READ_ONLY_DEPTH;

			if (com_ptr<ID3D11DepthStencilView> object;
				SUCCEEDED(_orig->CreateDepthStencilView(reinterpret_cast<ID3D11Resource *>(resource.handle), desc.type != api::resource_view_type::unknown ? &internal_desc : nullptr, &object)))
			{
				*out_view = to_handle(object.release());
				return true;
			}
		}
		break;
	case api::resource_usage::render_target:
		if (com_ptr<ID3D11Device3> device3;
			FAILED(_orig->QueryInterface(&device3)))
		{
			D3D11_RENDER_TARGET_VIEW_DESC internal_desc = {};
			convert_resource_view_desc(desc, internal_desc);

			if (com_ptr<ID3D11RenderTargetView> object;
				SUCCEEDED(_orig->CreateRenderTargetView(reinterpret_cast<ID3D11Resource *>(resource.handle), desc.type != api::resource_view_type::unknown ? &internal_desc : nullptr, &object)))
			{
				*out_view = to_handle(object.release());
				return true;
			}
		}
		else
		{
			D3D11_RENDER_TARGET_VIEW_DESC1 internal_desc = {};
			convert_resource_view_desc(desc, internal_desc);

			if (com_ptr<ID3D11RenderTargetView1> object;
				SUCCEEDED(device3->CreateRenderTargetView1(reinterpret_cast<ID3D11Resource *>(resource.handle), desc.type != api::resource_view_type::unknown ? &internal_desc : nullptr, &object)))
			{
				*out_view = to_handle(object.release());
				return true;
			}
		}
		break;
	case api::resource_usage::shader_resource:
		if (com_ptr<ID3D11Device3> device3;
			FAILED(_orig->QueryInterface(&device3)))
		{
			D3D11_SHADER_RESOURCE_VIEW_DESC internal_desc = {};
			convert_resource_view_desc(desc, internal_desc);

			if (com_ptr<ID3D11ShaderResourceView> object;
				SUCCEEDED(_orig->CreateShaderResourceView(reinterpret_cast<ID3D11Resource *>(resource.handle), desc.type != api::resource_view_type::unknown ? &internal_desc : nullptr, &object)))
			{
				*out_view = to_handle(object.release());
				return true;
			}
		}
		else
		{
			D3D11_SHADER_RESOURCE_VIEW_DESC1 internal_desc = {};
			convert_resource_view_desc(desc, internal_desc);

			if (com_ptr<ID3D11ShaderResourceView1> object;
				SUCCEEDED(device3->CreateShaderResourceView1(reinterpret_cast<ID3D11Resource *>(resource.handle), desc.type != api::resource_view_type::unknown ? &internal_desc : nullptr, &object)))
			{
				*out_view = to_handle(object.release());
				return true;
			}
		}
		break;
	case api::resource_usage::unordered_access:
		if (com_ptr<ID3D11Device3> device3;
			FAILED(_orig->QueryInterface(&device3)))
		{
			D3D11_UNORDERED_ACCESS_VIEW_DESC internal_desc = {};
			convert_resource_view_desc(desc, internal_desc);

			if (com_ptr<ID3D11UnorderedAccessView> object;
				SUCCEEDED(_orig->CreateUnorderedAccessView(reinterpret_cast<ID3D11Resource *>(resource.handle), desc.type != api::resource_view_type::unknown ? &internal_desc : nullptr, &object)))
			{
				*out_view = to_handle(object.release());
				return true;
			}
		}
		else
		{
			D3D11_UNORDERED_ACCESS_VIEW_DESC1 internal_desc = {};
			convert_resource_view_desc(desc, internal_desc);

			if (com_ptr<ID3D11UnorderedAccessView1> object;
				SUCCEEDED(device3->CreateUnorderedAccessView1(reinterpret_cast<ID3D11Resource *>(resource.handle), desc.type != api::resource_view_type::unknown ? &internal_desc : nullptr, &object)))
			{
				*out_view = to_handle(object.release());
				return true;
			}
		}
		break;
	}

	return false;
}
void reshade::d3d11::device_impl::destroy_resource_view(api::resource_view view)
{
	if (view != 0)
		reinterpret_cast<IUnknown *>(view.handle)->Release();
}

reshade::api::resource reshade::d3d11::device_impl::get_resource_from_view(api::resource_view view) const
{
	assert(view != 0);

	com_ptr<ID3D11Resource> resource;
	reinterpret_cast<ID3D11View *>(view.handle)->GetResource(&resource);

	return to_handle(resource.get());
}
reshade::api::resource_view_desc reshade::d3d11::device_impl::get_resource_view_desc(api::resource_view view) const
{
	assert(view != 0);

	if (com_ptr<ID3D11RenderTargetView1> object;
		SUCCEEDED(reinterpret_cast<IUnknown *>(view.handle)->QueryInterface(&object)))
	{
		D3D11_RENDER_TARGET_VIEW_DESC1 internal_desc;
		object->GetDesc1(&internal_desc);

		return convert_resource_view_desc(internal_desc);
	}
	if (com_ptr<ID3D11RenderTargetView> object;
		SUCCEEDED(reinterpret_cast<IUnknown *>(view.handle)->QueryInterface(&object)))
	{
		D3D11_RENDER_TARGET_VIEW_DESC internal_desc;
		object->GetDesc(&internal_desc);

		return convert_resource_view_desc(internal_desc);
	}
	if (com_ptr<ID3D11DepthStencilView> object;
		SUCCEEDED(reinterpret_cast<IUnknown *>(view.handle)->QueryInterface(&object)))
	{
		D3D11_DEPTH_STENCIL_VIEW_DESC internal_desc;
		object->GetDesc(&internal_desc);

		return convert_resource_view_desc(internal_desc);
	}
	if (com_ptr<ID3D11ShaderResourceView1> object;
		SUCCEEDED(reinterpret_cast<IUnknown *>(view.handle)->QueryInterface(&object)))
	{
		com_ptr<ID3D11Resource> resource;
		object->GetResource(&resource);

		D3D11_SHADER_RESOURCE_VIEW_DESC1 internal_desc;
		object->GetDesc1(&internal_desc);

		return convert_resource_view_desc(resource.get(), internal_desc);
	}
	if (com_ptr<ID3D11ShaderResourceView> object;
		SUCCEEDED(reinterpret_cast<IUnknown *>(view.handle)->QueryInterface(&object)))
	{
		com_ptr<ID3D11Resource> resource;
		object->GetResource(&resource);

		D3D11_SHADER_RESOURCE_VIEW_DESC internal_desc;
		object->GetDesc(&internal_desc);

		return convert_resource_view_desc(resource.get(), internal_desc);
	}
	if (com_ptr<ID3D11UnorderedAccessView1> object;
		SUCCEEDED(reinterpret_cast<IUnknown *>(view.handle)->QueryInterface(&object)))
	{
		com_ptr<ID3D11Resource> resource;
		object->GetResource(&resource);

		D3D11_UNORDERED_ACCESS_VIEW_DESC1 internal_desc;
		object->GetDesc1(&internal_desc);

		return convert_resource_view_desc(resource.get(), internal_desc);
	}
	if (com_ptr<ID3D11UnorderedAccessView> object;
		SUCCEEDED(reinterpret_cast<IUnknown *>(view.handle)->QueryInterface(&object)))
	{
		com_ptr<ID3D11Resource> resource;
		object->GetResource(&resource);

		D3D11_UNORDERED_ACCESS_VIEW_DESC internal_desc;
		object->GetDesc(&internal_desc);

		return convert_resource_view_desc(resource.get(), internal_desc);
	}

	assert(false); // Not implemented
	return api::resource_view_desc();
}

bool reshade::d3d11::device_impl::map_buffer_region(api::resource resource, uint64_t offset, uint64_t, api::map_access access, void **out_data)
{
	if (out_data == nullptr)
		return false;

	assert(resource != 0);

	D3D11_MAP map_type = convert_access_flags(access);
	if (access == api::map_access::write_only)
	{
		D3D11_BUFFER_DESC internal_desc = {};
		reinterpret_cast<ID3D11Buffer *>(resource.handle)->GetDesc(&internal_desc);

		if ((internal_desc.BindFlags & (D3D11_BIND_VERTEX_BUFFER | D3D11_BIND_INDEX_BUFFER)) != 0 && (internal_desc.BindFlags & D3D11_BIND_CONSTANT_BUFFER) == 0)
			// Use no overwrite flag to simulate D3D12 behavior of there only being one allocation that backs a buffer (instead of the runtime managing multiple ones behind the scenes)
			map_type = D3D11_MAP_WRITE_NO_OVERWRITE;
	}

	com_ptr<ID3D11DeviceContext> immediate_context;
	_orig->GetImmediateContext(&immediate_context);

	if (D3D11_MAPPED_SUBRESOURCE mapped;
		SUCCEEDED(immediate_context->Map(reinterpret_cast<ID3D11Buffer *>(resource.handle), 0, map_type, 0, &mapped)))
	{
		*out_data = static_cast<uint8_t *>(mapped.pData) + offset;
		return true;
	}
	else
	{
		*out_data = 0;
		return false;
	}
}
void reshade::d3d11::device_impl::unmap_buffer_region(api::resource resource)
{
	assert(resource != 0);

	com_ptr<ID3D11DeviceContext> immediate_context;
	_orig->GetImmediateContext(&immediate_context);

	immediate_context->Unmap(reinterpret_cast<ID3D11Buffer *>(resource.handle), 0);
}
bool reshade::d3d11::device_impl::map_texture_region(api::resource resource, uint32_t subresource, const api::subresource_box *box, api::map_access access, api::subresource_data *out_data)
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

	com_ptr<ID3D11DeviceContext> immediate_context;
	_orig->GetImmediateContext(&immediate_context);

	return SUCCEEDED(immediate_context->Map(reinterpret_cast<ID3D11Resource *>(resource.handle), subresource, convert_access_flags(access), 0, reinterpret_cast<D3D11_MAPPED_SUBRESOURCE *>(out_data)));
}
void reshade::d3d11::device_impl::unmap_texture_region(api::resource resource, uint32_t subresource)
{
	assert(resource != 0);

	com_ptr<ID3D11DeviceContext> immediate_context;
	_orig->GetImmediateContext(&immediate_context);

	immediate_context->Unmap(reinterpret_cast<ID3D11Resource *>(resource.handle), subresource);
}

void reshade::d3d11::device_impl::update_buffer_region(const void *data, api::resource dst, uint64_t dst_offset, uint64_t size)
{
	assert(dst != 0);

	D3D11_BUFFER_DESC desc;
	reinterpret_cast<ID3D11Buffer *>(dst.handle)->GetDesc(&desc);
	if (UINT64_MAX == size)
		size = desc.ByteWidth - dst_offset;

	assert(dst_offset <= std::numeric_limits<UINT>::max() && size <= std::numeric_limits<UINT>::max());

	if (data == nullptr)
		return;

	com_ptr<ID3D11DeviceContext> immediate_context;
	_orig->GetImmediateContext(&immediate_context);

	const D3D11_BOX box = { static_cast<UINT>(dst_offset), 0, 0, static_cast<UINT>(dst_offset + size), 1, 1 };

	immediate_context->UpdateSubresource(reinterpret_cast<ID3D11Resource *>(dst.handle), 0, dst_offset == 0 && size == desc.ByteWidth ? nullptr : &box, data, static_cast<UINT>(size), 0);
}
void reshade::d3d11::device_impl::update_texture_region(const api::subresource_data &data, api::resource dst, uint32_t dst_subresource, const api::subresource_box *dst_box)
{
	assert(dst != 0);

	if (data.data == nullptr)
		return;

	com_ptr<ID3D11DeviceContext> immediate_context;
	_orig->GetImmediateContext(&immediate_context);

	immediate_context->UpdateSubresource(reinterpret_cast<ID3D11Resource *>(dst.handle), dst_subresource, reinterpret_cast<const D3D11_BOX *>(dst_box), data.data, data.row_pitch, data.slice_pitch);
}

bool reshade::d3d11::device_impl::create_input_layout(uint32_t count, const api::input_element *desc, const api::shader_desc &signature, api::pipeline *out_pipeline)
{
	static_assert(alignof(ID3D11InputLayout) >= 2);

	// Empty input layout is valid, but generates a warning, so just return success and a zero handle
	if (count == 0)
	{
		*out_pipeline = { 0 };
		return true;
	}

	std::vector<D3D11_INPUT_ELEMENT_DESC> internal_desc(count);
	for (uint32_t i = 0; i < count; ++i)
		convert_input_element(desc[i], internal_desc[i]);

	if (com_ptr<ID3D11InputLayout> object;
		SUCCEEDED(_orig->CreateInputLayout(internal_desc.data(), static_cast<UINT>(internal_desc.size()), signature.code, signature.code_size, &object)))
	{
		*out_pipeline = to_handle(object.release());
		return true;
	}
	else
	{
		*out_pipeline = { 0 };
		return false;
	}
}
bool reshade::d3d11::device_impl::create_vertex_shader(const api::shader_desc &desc, api::pipeline *out_pipeline)
{
	static_assert(alignof(ID3D11VertexShader) >= 2);

	assert(desc.entry_point == nullptr);
	assert(desc.spec_constants == 0);

	if (com_ptr<ID3D11VertexShader> object;
		SUCCEEDED(_orig->CreateVertexShader(desc.code, desc.code_size, nullptr, &object)))
	{
		*out_pipeline = to_handle(object.release());
		return true;
	}
	else
	{
		*out_pipeline = { 0 };
		return false;
	}
}
bool reshade::d3d11::device_impl::create_hull_shader(const api::shader_desc &desc, api::pipeline *out_pipeline)
{
	static_assert(alignof(ID3D11HullShader) >= 2);

	assert(desc.entry_point == nullptr);
	assert(desc.spec_constants == 0);

	if (com_ptr<ID3D11HullShader> object;
		SUCCEEDED(_orig->CreateHullShader(desc.code, desc.code_size, nullptr, &object)))
	{
		*out_pipeline = to_handle(object.release());
		return true;
	}
	else
	{
		*out_pipeline = { 0 };
		return false;
	}
}
bool reshade::d3d11::device_impl::create_domain_shader(const api::shader_desc &desc, api::pipeline *out_pipeline)
{
	static_assert(alignof(ID3D11DomainShader) >= 2);

	assert(desc.entry_point == nullptr);
	assert(desc.spec_constants == 0);

	if (com_ptr<ID3D11DomainShader> object;
		SUCCEEDED(_orig->CreateDomainShader(desc.code, desc.code_size, nullptr, &object)))
	{
		*out_pipeline = to_handle(object.release());
		return true;
	}
	else
	{
		*out_pipeline = { 0 };
		return false;
	}
}
bool reshade::d3d11::device_impl::create_geometry_shader(const api::shader_desc &desc, api::pipeline *out_pipeline)
{
	static_assert(alignof(ID3D11GeometryShader) >= 2);

	assert(desc.entry_point == nullptr);
	assert(desc.spec_constants == 0);

	if (com_ptr<ID3D11GeometryShader> object;
		SUCCEEDED(_orig->CreateGeometryShader(desc.code, desc.code_size, nullptr, &object)))
	{
		*out_pipeline = to_handle(object.release());
		return true;
	}
	else
	{
		*out_pipeline = { 0 };
		return false;
	}
}
bool reshade::d3d11::device_impl::create_pixel_shader(const api::shader_desc &desc, api::pipeline *out_pipeline)
{
	static_assert(alignof(ID3D11PixelShader) >= 2);

	assert(desc.entry_point == nullptr);
	assert(desc.spec_constants == 0);

	if (com_ptr<ID3D11PixelShader> object;
		SUCCEEDED(_orig->CreatePixelShader(desc.code, desc.code_size, nullptr, &object)))
	{
		*out_pipeline = to_handle(object.release());
		return true;
	}
	else
	{
		*out_pipeline = { 0 };
		return false;
	}
}
bool reshade::d3d11::device_impl::create_compute_shader(const api::shader_desc &desc, api::pipeline *out_pipeline)
{
	static_assert(alignof(ID3D11ComputeShader) >= 2);

	assert(desc.entry_point == nullptr);
	assert(desc.spec_constants == 0);

	if (com_ptr<ID3D11ComputeShader> object;
		SUCCEEDED(_orig->CreateComputeShader(desc.code, desc.code_size, nullptr, &object)))
	{
		*out_pipeline = to_handle(object.release());
		return true;
	}
	else
	{
		*out_pipeline = { 0 };
		return false;
	}
}
bool reshade::d3d11::device_impl::create_blend_state(const api::blend_desc &desc, api::pipeline *out_pipeline)
{
	static_assert(alignof(ID3D11BlendState) >= 2);

	com_ptr<ID3D11Device1> device1;
	if (SUCCEEDED(_orig->QueryInterface(&device1)))
	{
		D3D11_BLEND_DESC1 internal_desc = {};
		convert_blend_desc(desc, internal_desc);

		if (com_ptr<ID3D11BlendState1> object;
			SUCCEEDED(device1->CreateBlendState1(&internal_desc, &object)))
		{
			*out_pipeline = to_handle(object.release());
			return true;
		}
	}
	else
	{
		D3D11_BLEND_DESC internal_desc = {};
		convert_blend_desc(desc, internal_desc);

		if (com_ptr<ID3D11BlendState> object;
			SUCCEEDED(_orig->CreateBlendState(&internal_desc, &object)))
		{
			*out_pipeline = to_handle(object.release());
			return true;
		}
	}

	*out_pipeline = { 0 };
	return false;
}
bool reshade::d3d11::device_impl::create_rasterizer_state(const api::rasterizer_desc &desc, api::pipeline *out_pipeline)
{
	static_assert(alignof(ID3D11RasterizerState) >= 2);

	com_ptr<ID3D11Device3> device3;
	if (SUCCEEDED(_orig->QueryInterface(&device3)))
	{
		D3D11_RASTERIZER_DESC2 internal_desc = {};
		convert_rasterizer_desc(desc, internal_desc);

		if (com_ptr<ID3D11RasterizerState2> object;
			SUCCEEDED(device3->CreateRasterizerState2(&internal_desc, &object)))
		{
			*out_pipeline = to_handle(object.release());
			return true;
		}
	}
	else if (!desc.conservative_rasterization)
	{
		D3D11_RASTERIZER_DESC internal_desc = {};
		convert_rasterizer_desc(desc, internal_desc);

		if (com_ptr<ID3D11RasterizerState> object;
			SUCCEEDED(_orig->CreateRasterizerState(&internal_desc, &object)))
		{
			*out_pipeline = to_handle(object.release());
			return true;
		}
	}

	*out_pipeline = { 0 };
	return false;
}
bool reshade::d3d11::device_impl::create_depth_stencil_state(const api::depth_stencil_desc &desc, api::pipeline *out_pipeline)
{
	static_assert(alignof(ID3D11DepthStencilState) >= 2);

	D3D11_DEPTH_STENCIL_DESC internal_desc = {};
	convert_depth_stencil_desc(desc, internal_desc);

	if (com_ptr<ID3D11DepthStencilState> object;
		SUCCEEDED(_orig->CreateDepthStencilState(&internal_desc, &object)))
	{
		*out_pipeline = to_handle(object.release());
		return true;
	}
	else
	{
		*out_pipeline = { 0 };
		return false;
	}
}

bool reshade::d3d11::device_impl::create_pipeline(api::pipeline_layout, uint32_t subobject_count, const api::pipeline_subobject *subobjects, api::pipeline *out_pipeline)
{
	api::shader_desc vertex_shader_desc = {};
	com_ptr<ID3D11VertexShader> vertex_shader;
	com_ptr<ID3D11HullShader> hull_shader;
	com_ptr<ID3D11DomainShader> domain_shader;
	com_ptr<ID3D11GeometryShader> geometry_shader;
	com_ptr<ID3D11PixelShader> pixel_shader;
	api::pipeline_subobject input_layout_desc = {};
	com_ptr<ID3D11BlendState> blend_state;
	com_ptr<ID3D11RasterizerState> rasterizer_state;
	com_ptr<ID3D11DepthStencilState> depth_stencil_state;
	api::primitive_topology topology = api::primitive_topology::undefined;
	uint32_t sample_mask = UINT32_MAX;
	uint32_t stencil_reference_value = 0;
	float blend_constant[4] = {};

	if (subobject_count == 1 || (subobject_count == 2 && subobjects[1].type == api::pipeline_subobject_type::dynamic_pipeline_states))
	{
		if (subobjects->count != 0)
		{
			switch (subobjects->type)
			{
			case api::pipeline_subobject_type::vertex_shader:
				assert(subobjects->count == 1);
				return create_vertex_shader(*static_cast<const api::shader_desc *>(subobjects->data), out_pipeline);
			case api::pipeline_subobject_type::hull_shader:
				assert(subobjects->count == 1);
				return create_hull_shader(*static_cast<const api::shader_desc *>(subobjects->data), out_pipeline);
			case api::pipeline_subobject_type::domain_shader:
				assert(subobjects->count == 1);
				return create_domain_shader(*static_cast<const api::shader_desc *>(subobjects->data), out_pipeline);
			case api::pipeline_subobject_type::geometry_shader:
				assert(subobjects->count == 1);
				return create_geometry_shader(*static_cast<const api::shader_desc *>(subobjects->data), out_pipeline);
			case api::pipeline_subobject_type::pixel_shader:
				assert(subobjects->count == 1);
				return create_pixel_shader(*static_cast<const api::shader_desc *>(subobjects->data), out_pipeline);
			case api::pipeline_subobject_type::compute_shader:
				assert(subobjects->count == 1);
				return create_compute_shader(*static_cast<const api::shader_desc *>(subobjects->data), out_pipeline);
			case api::pipeline_subobject_type::blend_state:
				assert(subobjects->count == 1);
				return create_blend_state(*static_cast<const api::blend_desc *>(subobjects->data), out_pipeline);
			case api::pipeline_subobject_type::rasterizer_state:
				assert(subobjects->count == 1);
				return create_rasterizer_state(*static_cast<const api::rasterizer_desc *>(subobjects->data), out_pipeline);
			case api::pipeline_subobject_type::depth_stencil_state:
				assert(subobjects->count == 1);
				return create_depth_stencil_state(*static_cast<const api::depth_stencil_desc *>(subobjects->data), out_pipeline);
			default:
				assert(false);
				break;
			}
		}

		goto exit_failure;
	}
	else
	{
		for (uint32_t i = 0; i < subobject_count; ++i)
		{
			if (subobjects[i].count == 0)
				continue;

			api::pipeline temp;

			switch (subobjects[i].type)
			{
			case api::pipeline_subobject_type::vertex_shader:
				assert(subobjects[i].count == 1);
				if (static_cast<const api::shader_desc *>(subobjects[i].data)->code_size == 0)
					break;
				vertex_shader_desc = *static_cast<const api::shader_desc *>(subobjects[i].data);
				if (subobject_count == 2 && subobjects[!i].type == api::pipeline_subobject_type::input_layout)
					break; // Special case for creating an input layout, where the vertex shader pipeline subobject only points to the input signature byte code
				if (!create_vertex_shader(*static_cast<const api::shader_desc *>(subobjects[i].data), &temp))
					goto exit_failure;
				vertex_shader = com_ptr<ID3D11VertexShader>(reinterpret_cast<ID3D11VertexShader *>(temp.handle), true);
				break;
			case api::pipeline_subobject_type::hull_shader:
				assert(subobjects[i].count == 1);
				if (static_cast<const api::shader_desc *>(subobjects[i].data)->code_size == 0)
					break;
				if (!create_hull_shader(*static_cast<const api::shader_desc *>(subobjects[i].data), &temp))
					goto exit_failure;
				hull_shader = com_ptr<ID3D11HullShader>(reinterpret_cast<ID3D11HullShader *>(temp.handle), true);
				break;
			case api::pipeline_subobject_type::domain_shader:
				assert(subobjects[i].count == 1);
				if (static_cast<const api::shader_desc *>(subobjects[i].data)->code_size == 0)
					break;
				if (!create_domain_shader(*static_cast<const api::shader_desc *>(subobjects[i].data), &temp))
					goto exit_failure;
				domain_shader = com_ptr<ID3D11DomainShader>(reinterpret_cast<ID3D11DomainShader *>(temp.handle), true);
				break;
			case api::pipeline_subobject_type::geometry_shader:
				assert(subobjects[i].count == 1);
				if (static_cast<const api::shader_desc *>(subobjects[i].data)->code_size == 0)
					break;
				if (!create_geometry_shader(*static_cast<const api::shader_desc *>(subobjects[i].data), &temp))
					goto exit_failure;
				geometry_shader = com_ptr<ID3D11GeometryShader>(reinterpret_cast<ID3D11GeometryShader *>(temp.handle), true);
				break;
			case api::pipeline_subobject_type::pixel_shader:
				assert(subobjects[i].count == 1);
				if (static_cast<const api::shader_desc *>(subobjects[i].data)->code_size == 0)
					break;
				if (!create_pixel_shader(*static_cast<const api::shader_desc *>(subobjects[i].data), &temp))
					goto exit_failure;
				pixel_shader = com_ptr<ID3D11PixelShader>(reinterpret_cast<ID3D11PixelShader *>(temp.handle), true);
				break;
			case api::pipeline_subobject_type::compute_shader: // Compute shaders cannot be part of a graphics pipeline
				assert(subobjects[i].count == 1);
				if (static_cast<const api::shader_desc *>(subobjects[i].data)->code_size == 0)
					break;
				goto exit_failure;
			case api::pipeline_subobject_type::input_layout:
				input_layout_desc = subobjects[i];
				break;
			case api::pipeline_subobject_type::stream_output_state:
				assert(subobjects[i].count == 1);
				goto exit_failure; // Not implemented
			case api::pipeline_subobject_type::blend_state:
				assert(subobjects[i].count == 1);
				if (!create_blend_state(*static_cast<const api::blend_desc *>(subobjects[i].data), &temp))
					goto exit_failure;
				blend_state = com_ptr<ID3D11BlendState>(reinterpret_cast<ID3D11BlendState *>(temp.handle), true);
				std::copy_n(static_cast<const api::blend_desc *>(subobjects[i].data)->blend_constant, 4, blend_constant);
				break;
			case api::pipeline_subobject_type::rasterizer_state:
				assert(subobjects[i].count == 1);
				if (!create_rasterizer_state(*static_cast<const api::rasterizer_desc *>(subobjects[i].data), &temp))
					goto exit_failure;
				rasterizer_state = com_ptr<ID3D11RasterizerState>(reinterpret_cast<ID3D11RasterizerState *>(temp.handle), true);
				break;
			case api::pipeline_subobject_type::depth_stencil_state:
				assert(subobjects[i].count == 1);
				if (!create_depth_stencil_state(*static_cast<const api::depth_stencil_desc *>(subobjects[i].data), &temp))
					goto exit_failure;
				depth_stencil_state = com_ptr<ID3D11DepthStencilState>(reinterpret_cast<ID3D11DepthStencilState *>(temp.handle), true);
				stencil_reference_value = static_cast<const api::depth_stencil_desc *>(subobjects[i].data)->front_stencil_reference_value;
				break;
			case api::pipeline_subobject_type::primitive_topology:
				assert(subobjects[i].count == 1);
				topology = *static_cast<const api::primitive_topology *>(subobjects[i].data);
				if (topology == api::primitive_topology::triangle_fan)
					goto exit_failure;
				break;
			case api::pipeline_subobject_type::depth_stencil_format:
			case api::pipeline_subobject_type::render_target_formats:
				break; // Ignored
			case api::pipeline_subobject_type::sample_mask:
				assert(subobjects[i].count == 1);
				sample_mask = *static_cast<const uint32_t *>(subobjects[i].data);
				break;
			case api::pipeline_subobject_type::sample_count:
			case api::pipeline_subobject_type::viewport_count:
				assert(subobjects[i].count == 1);
				break; // Ignored
			case api::pipeline_subobject_type::dynamic_pipeline_states:
				for (uint32_t k = 0; k < subobjects[i].count; ++k)
					if (const auto state = static_cast<const api::dynamic_state *>(subobjects[i].data)[k];
						state != api::dynamic_state::primitive_topology &&
						state != api::dynamic_state::input_element_stride &&
						state != api::dynamic_state::blend_constant &&
						state != api::dynamic_state::sample_mask &&
						state != api::dynamic_state::front_stencil_reference_value &&
						state != api::dynamic_state::back_stencil_reference_value)
						goto exit_failure;
				break;
			case api::pipeline_subobject_type::max_vertex_count:
				assert(subobjects[i].count == 1);
				break; // Ignored
			default:
				assert(false);
				goto exit_failure;
			}
		}
	}

	api::pipeline input_layout;
	if (!create_input_layout(input_layout_desc.count, static_cast<const api::input_element *>(input_layout_desc.data), vertex_shader_desc, &input_layout))
		goto exit_failure;

	pipeline_impl *const impl = new pipeline_impl();

	impl->vs = std::move(vertex_shader);
	impl->hs = std::move(hull_shader);
	impl->ds = std::move(domain_shader);
	impl->gs = std::move(geometry_shader);
	impl->ps = std::move(pixel_shader);

	impl->input_layout = com_ptr<ID3D11InputLayout>(reinterpret_cast<ID3D11InputLayout *>(input_layout.handle), true);

	impl->blend_state = std::move(blend_state);
	impl->rasterizer_state = std::move(rasterizer_state);
	impl->depth_stencil_state = std::move(depth_stencil_state);

	impl->topology = convert_primitive_topology(topology);
	impl->sample_mask = sample_mask;
	impl->stencil_reference_value = stencil_reference_value;

	std::copy_n(blend_constant, 4, impl->blend_constant);

	// Set first bit to identify this as a 'pipeline_impl' handle for 'destroy_pipeline'
	static_assert(alignof(pipeline_impl) >= 2);

	*out_pipeline = { reinterpret_cast<uintptr_t>(impl) | 1 };
	return true;

exit_failure:
	*out_pipeline = { 0 };
	return false;
}
void reshade::d3d11::device_impl::destroy_pipeline(api::pipeline pipeline)
{
	if (pipeline.handle & 1) // See 'device_impl::create_pipeline'
		delete reinterpret_cast<pipeline_impl *>(pipeline.handle ^ 1);
	else if (pipeline != 0)
		reinterpret_cast<IUnknown *>(pipeline.handle)->Release();
}

bool reshade::d3d11::device_impl::create_pipeline_layout(uint32_t param_count, const api::pipeline_layout_param *params, api::pipeline_layout *out_layout)
{
	*out_layout = { 0 };

	std::vector<api::descriptor_range> ranges(param_count);

	for (uint32_t i = 0; i < param_count; ++i)
	{
		api::descriptor_range &merged_range = ranges[i];

		switch (params[i].type)
		{
		case api::pipeline_layout_param_type::descriptor_table:
		case api::pipeline_layout_param_type::push_descriptors_with_ranges:
			if (params[i].descriptor_table.count == 0)
				return false;

			merged_range = params[i].descriptor_table.ranges[0];
			if (merged_range.count == UINT32_MAX || merged_range.array_size > 1 || merged_range.dx_register_space != 0)
				return false;

			for (uint32_t k = 1; k < params[i].descriptor_table.count; ++k)
			{
				const api::descriptor_range &range = params[i].descriptor_table.ranges[k];

				if (range.type != merged_range.type || range.count == UINT32_MAX || range.array_size > 1 || range.dx_register_space != merged_range.dx_register_space)
					return false;

				if (range.binding >= merged_range.binding)
				{
					const uint32_t distance = range.binding - merged_range.binding;

					if ((range.dx_register_index - merged_range.dx_register_index) != distance || merged_range.count > distance)
						return false; // Overlapping ranges are not supported

					merged_range.count = distance + range.count;
					merged_range.visibility |= range.visibility;
				}
				else
				{
					const uint32_t distance = merged_range.binding - range.binding;

					if ((merged_range.dx_register_index - range.dx_register_index) != distance || range.count > distance)
						return false;

					merged_range.binding = range.binding;
					merged_range.dx_register_index = range.dx_register_index;
					merged_range.count += distance;
					merged_range.visibility |= range.visibility;
				}
			}
			break;
		case api::pipeline_layout_param_type::push_descriptors:
			merged_range = params[i].push_descriptors;
			if (merged_range.dx_register_space != 0)
				return false;
			break;
		case api::pipeline_layout_param_type::push_constants:
			merged_range.binding = params[i].push_constants.binding;
			merged_range.dx_register_index = params[i].push_constants.dx_register_index;
			merged_range.dx_register_space = params[i].push_constants.dx_register_space;
			merged_range.visibility = params[i].push_constants.visibility;
			merged_range.type = api::descriptor_type::constant_buffer;
			if (merged_range.dx_register_space != 0)
				return false;
			break;
		default:
			return false;
		}
	}

	const auto impl = new pipeline_layout_impl();
	impl->ranges = std::move(ranges);

	*out_layout = { reinterpret_cast<uintptr_t>(impl) };
	return true;
}
void reshade::d3d11::device_impl::destroy_pipeline_layout(api::pipeline_layout layout)
{
	delete reinterpret_cast<pipeline_layout_impl *>(layout.handle);
}

bool reshade::d3d11::device_impl::allocate_descriptor_tables(uint32_t count, api::pipeline_layout layout, uint32_t layout_param, api::descriptor_table *out_tables)
{
	const auto layout_impl = reinterpret_cast<const pipeline_layout_impl *>(layout.handle);

	if (layout_impl != nullptr &&
		layout_param < layout_impl->ranges.size() &&
		layout_impl->ranges[layout_param].count != UINT32_MAX)
	{
		for (uint32_t i = 0; i < count; ++i)
		{
			const auto table_impl = new descriptor_table_impl();
			table_impl->type = layout_impl->ranges[layout_param].type;
			table_impl->count = layout_impl->ranges[layout_param].count;
			table_impl->base_binding = layout_impl->ranges[layout_param].binding;

			switch (table_impl->type)
			{
			case api::descriptor_type::sampler:
			case api::descriptor_type::buffer_shader_resource_view:
			case api::descriptor_type::buffer_unordered_access_view:
			case api::descriptor_type::texture_shader_resource_view:
			case api::descriptor_type::texture_unordered_access_view:
				table_impl->descriptors.resize(table_impl->count * 1);
				break;
			case api::descriptor_type::constant_buffer:
				table_impl->descriptors.resize(table_impl->count * 3);
				break;
			default:
				assert(false);
				break;
			}

			out_tables[i] = { reinterpret_cast<uintptr_t>(table_impl) };
		}

		return true;
	}
	else
	{
		for (uint32_t i = 0; i < count; ++i)
			out_tables[i] = { 0 };

		return false;
	}
}
void reshade::d3d11::device_impl::free_descriptor_tables(uint32_t count, const api::descriptor_table *tables)
{
	for (uint32_t i = 0; i < count; ++i)
		delete reinterpret_cast<descriptor_table_impl *>(tables[i].handle);
}

void reshade::d3d11::device_impl::get_descriptor_heap_offset(api::descriptor_table table, uint32_t binding, uint32_t array_offset, api::descriptor_heap *heap, uint32_t *offset) const
{
	assert(table != 0 && array_offset == 0 && heap != nullptr);

	*heap = { 0 }; // Not implemented
	if (offset != nullptr)
		*offset = binding;
}

void reshade::d3d11::device_impl::copy_descriptor_tables(uint32_t count, const api::descriptor_table_copy *copies)
{
	for (uint32_t i = 0; i < count; ++i)
	{
		const api::descriptor_table_copy &copy = copies[i];

		const auto src_table_impl = reinterpret_cast<const descriptor_table_impl *>(copy.source_table.handle);
		const auto dst_table_impl = reinterpret_cast<descriptor_table_impl *>(copy.dest_table.handle);
		assert(src_table_impl != nullptr && dst_table_impl != nullptr && src_table_impl->type == dst_table_impl->type);

		const uint32_t dst_binding = copy.dest_binding - dst_table_impl->base_binding;
		assert(dst_binding < dst_table_impl->count && copy.count <= (dst_table_impl->count - dst_binding));
		const uint32_t src_binding = copy.source_binding - src_table_impl->base_binding;
		assert(src_binding < src_table_impl->count && copy.count <= (src_table_impl->count - src_binding));

		assert(copy.dest_array_offset == 0 && copy.source_array_offset == 0);

		switch (src_table_impl->type)
		{
		case api::descriptor_type::sampler:
		case api::descriptor_type::buffer_shader_resource_view:
		case api::descriptor_type::buffer_unordered_access_view:
		case api::descriptor_type::texture_shader_resource_view:
		case api::descriptor_type::texture_unordered_access_view:
			std::memcpy(&dst_table_impl->descriptors[dst_binding * 1], &src_table_impl->descriptors[src_binding * 1], copy.count * sizeof(uint64_t) * 1);
			break;
		case api::descriptor_type::constant_buffer:
			std::memcpy(&dst_table_impl->descriptors[dst_binding * 3], &src_table_impl->descriptors[src_binding * 3], copy.count * sizeof(uint64_t) * 3);
			break;
		default:
			assert(false);
			break;
		}
	}
}
void reshade::d3d11::device_impl::update_descriptor_tables(uint32_t count, const api::descriptor_table_update *updates)
{
	for (uint32_t i = 0; i < count; ++i)
	{
		const api::descriptor_table_update &update = updates[i];

		const auto table_impl = reinterpret_cast<descriptor_table_impl *>(update.table.handle);
		assert(table_impl != nullptr && table_impl->type == update.type);

		const uint32_t update_binding = update.binding - table_impl->base_binding;
		assert(update_binding < table_impl->count && update.count <= (table_impl->count - update_binding));

		assert(update.array_offset == 0);

		switch (update.type)
		{
		case api::descriptor_type::sampler:
		case api::descriptor_type::buffer_shader_resource_view:
		case api::descriptor_type::buffer_unordered_access_view:
		case api::descriptor_type::texture_shader_resource_view:
		case api::descriptor_type::texture_unordered_access_view:
			std::memcpy(&table_impl->descriptors[update_binding * 1], update.descriptors, update.count * sizeof(uint64_t) * 1);
			break;
		case api::descriptor_type::constant_buffer:
			std::memcpy(&table_impl->descriptors[update_binding * 3], update.descriptors, update.count * sizeof(uint64_t) * 3);
			break;
		default:
			assert(false);
			break;
		}
	}
}

bool reshade::d3d11::device_impl::create_query_heap(api::query_type type, uint32_t count, api::query_heap *out_heap)
{
	*out_heap = { 0 };

	if (type >= api::query_type::acceleration_structure_size)
		return false;

	const auto impl = new query_heap_impl();
	impl->queries.resize(count);

	D3D11_QUERY_DESC internal_desc = {};
	internal_desc.Query = convert_query_type(type);

	for (uint32_t i = 0; i < count; ++i)
	{
		if (FAILED(_orig->CreateQuery(&internal_desc, &impl->queries[i])))
		{
			delete impl;

			return false;
		}
	}

	*out_heap = { reinterpret_cast<uintptr_t>(impl) };
	return true;
}
void reshade::d3d11::device_impl::destroy_query_heap(api::query_heap heap)
{
	delete reinterpret_cast<query_heap_impl *>(heap.handle);
}

bool reshade::d3d11::device_impl::get_query_heap_results(api::query_heap heap, api::query_type, uint32_t first, uint32_t count, void *results, uint32_t stride)
{
	assert(heap != 0);

	const auto impl = reinterpret_cast<query_heap_impl *>(heap.handle);

	com_ptr<ID3D11DeviceContext> immediate_context;
	_orig->GetImmediateContext(&immediate_context);

	for (size_t i = 0; i < count; ++i)
	{
		// May return 'S_FALSE' if the data is not yet available
		if (immediate_context->GetData(impl->queries[first + i].get(), static_cast<uint8_t *>(results) + i * stride, stride, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK)
			return false;
	}

	return true;
}

void reshade::d3d11::device_impl::set_resource_name(api::resource resource, const char *name)
{
	assert(resource != 0);

	reinterpret_cast<ID3D11DeviceChild *>(resource.handle)->SetPrivateData(WKPDID_D3DDebugObjectName, static_cast<UINT>(std::strlen(name)), name);
}
void reshade::d3d11::device_impl::set_resource_view_name(api::resource_view view, const char *name)
{
	assert(view != 0);

	reinterpret_cast<ID3D11DeviceChild *>(view.handle)->SetPrivateData(WKPDID_D3DDebugObjectName, static_cast<UINT>(std::strlen(name)), name);
}

bool reshade::d3d11::device_impl::create_fence(uint64_t initial_value, api::fence_flags flags, api::fence *out_fence, HANDLE *shared_handle)
{
	*out_fence = { 0 };

	const bool is_shared = (flags & api::fence_flags::shared) != 0;
	if (is_shared && shared_handle == nullptr)
		return false;

	com_ptr<ID3D11Device5> device5;
	if (SUCCEEDED(_orig->QueryInterface(&device5)))
	{
		com_ptr<ID3D11Fence> object;

		if (is_shared && *shared_handle != nullptr)
		{
			// Only NT handles are supported
			if ((flags & api::fence_flags::shared_nt_handle) != 0 &&
				SUCCEEDED(device5->OpenSharedFence(*shared_handle, IID_PPV_ARGS(&object))))
			{
				*out_fence = to_handle(object.release());
				return true;
			}
		}
		else
		{
			if (SUCCEEDED(device5->CreateFence(initial_value, convert_fence_flags(flags), IID_PPV_ARGS(&object))))
			{
				if (is_shared && ((flags & api::fence_flags::shared_nt_handle) == 0 || FAILED(object->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, shared_handle))))
					return false;

				*out_fence = to_handle(object.release());
				return true;
			}
		}
	}
	else if (!is_shared)
	{
		const auto impl = new fence_impl();
		impl->current_value = initial_value;

		D3D11_QUERY_DESC internal_desc = {};
		internal_desc.Query = D3D11_QUERY_EVENT;

		for (size_t i = 0; i < std::size(impl->event_queries); ++i)
		{
			if (FAILED(_orig->CreateQuery(&internal_desc, &impl->event_queries[i])))
			{
				delete impl;
				return false;
			}
		}

		// Set first bit to identify this as a 'fence_impl' handle for 'destroy_fence'
		static_assert(alignof(fence_impl) >= 2);

		*out_fence = { reinterpret_cast<uintptr_t>(impl) | 1 };
		return true;
	}

	if (is_shared && *shared_handle != nullptr)
	{
		if (com_ptr<IDXGIKeyedMutex> object;
			open_shared_resource((flags & api::fence_flags::shared_nt_handle) != 0, *shared_handle, _orig, IID_PPV_ARGS(&object)))
		{
			*out_fence = to_handle(object.release());
			return true;
		}
	}

	return false;
}
void reshade::d3d11::device_impl::destroy_fence(api::fence fence)
{
	if (fence.handle & 1) // See 'device_impl::create_fence'
		delete reinterpret_cast<fence_impl *>(fence.handle ^ 1);
	else if (fence != 0)
		reinterpret_cast<IUnknown *>(fence.handle)->Release();
}

uint64_t reshade::d3d11::device_impl::get_completed_fence_value(api::fence fence) const
{
	if (fence.handle & 1)
	{
		const auto impl = reinterpret_cast<fence_impl *>(fence.handle ^ 1);

		com_ptr<ID3D11DeviceContext> immediate_context;
		_orig->GetImmediateContext(&immediate_context);

		for (uint64_t value = impl->current_value, offset = 0; value > 0 && offset < std::size(impl->event_queries); --value, ++offset)
		{
			if (immediate_context->GetData(impl->event_queries[value % std::size(impl->event_queries)].get(), nullptr, 0, 0) == S_OK)
				return value;
		}

		return 0;
	}

	if (com_ptr<ID3D11Fence> fence_object;
		SUCCEEDED(reinterpret_cast<IUnknown *>(fence.handle)->QueryInterface(&fence_object)))
	{
		return fence_object->GetCompletedValue();
	}

	assert(false);
	return 0;
}

bool reshade::d3d11::device_impl::wait(api::fence fence, uint64_t value, uint64_t timeout)
{
	const DWORD timeout_ms = (timeout == UINT64_MAX) ? INFINITE : (timeout / 1000000) & 0xFFFFFFFF;

	if (fence.handle & 1)
	{
		const auto impl = reinterpret_cast<fence_impl *>(fence.handle ^ 1);
		if (value > impl->current_value)
			return false;

		com_ptr<ID3D11DeviceContext> immediate_context;
		_orig->GetImmediateContext(&immediate_context);

		const ULONGLONG start_time = GetTickCount64();

		while (true)
		{
			const HRESULT hr = immediate_context->GetData(impl->event_queries[value % std::size(impl->event_queries)].get(), nullptr, 0, 0);
			if (hr == S_OK)
				return true;
			if (hr != S_FALSE)
				break;

			// Measure elapsed time, since 'Sleep' may sleep longer than requested
			if (timeout_ms != INFINITE && (GetTickCount64() - start_time) >= timeout_ms)
				break;

			Sleep(1);
		}

		return false;
	}

	if (com_ptr<ID3D11Fence> fence_object;
		SUCCEEDED(reinterpret_cast<IUnknown *>(fence.handle)->QueryInterface(&fence_object)))
	{
		if (value <= fence_object->GetCompletedValue())
			return true;

		DWORD res = WAIT_FAILED;

		const HANDLE temp_event = CreateEvent(nullptr, FALSE, FALSE, nullptr);
		if (temp_event == nullptr)
			return false;

		if (SUCCEEDED(fence_object->SetEventOnCompletion(value, temp_event)))
			res = WaitForSingleObject(temp_event, timeout_ms);

		CloseHandle(temp_event);
		return res == WAIT_OBJECT_0;
	}

	if (com_ptr<IDXGIKeyedMutex> keyed_mutex;
		SUCCEEDED(reinterpret_cast<IUnknown *>(fence.handle)->QueryInterface(&keyed_mutex)))
	{
		// May return 'WAIT_TIMEOUT' or 'WAIT_ABANDONED', which are not caught by the 'SUCCEEDED' macro
		return keyed_mutex->AcquireSync(value, timeout_ms) == S_OK;
	}

	return false;
}
bool reshade::d3d11::device_impl::signal(api::fence fence, uint64_t value)
{
	if (fence.handle & 1)
	{
		const auto impl = reinterpret_cast<fence_impl *>(fence.handle ^ 1);
		if (value < impl->current_value)
			return false;
		// Event queries are looked up via the fence value, so this only works if each signal increments the value by one
		assert(value == impl->current_value + 1);
		impl->current_value = value;

		com_ptr<ID3D11DeviceContext> immediate_context;
		_orig->GetImmediateContext(&immediate_context);

		immediate_context->End(impl->event_queries[value % std::size(impl->event_queries)].get());
		return true;
	}

	if (com_ptr<ID3D11Fence> fence_object;
		SUCCEEDED(reinterpret_cast<IUnknown *>(fence.handle)->QueryInterface(&fence_object)))
	{
		com_ptr<ID3D11DeviceContext> immediate_context;
		_orig->GetImmediateContext(&immediate_context);

		if (com_ptr<ID3D11DeviceContext4> immediate_context4;
			SUCCEEDED(immediate_context->QueryInterface(&immediate_context4)))
		{
			return SUCCEEDED(immediate_context4->Signal(fence_object.get(), value));
		}

		return false;
	}

	if (com_ptr<IDXGIKeyedMutex> keyed_mutex;
		SUCCEEDED(reinterpret_cast<IUnknown *>(fence.handle)->QueryInterface(&keyed_mutex)))
	{
		return SUCCEEDED(keyed_mutex->ReleaseSync(value));
	}

	return false;
}

void reshade::d3d11::device_impl::get_acceleration_structure_size(api::acceleration_structure_type, api::acceleration_structure_build_flags, uint32_t, const api::acceleration_structure_build_input *, uint64_t *out_size, uint64_t *out_build_scratch_size, uint64_t *out_update_scratch_size) const
{
	if (out_size != nullptr)
		*out_size = 0;
	if (out_build_scratch_size != nullptr)
		*out_build_scratch_size = 0;
	if (out_update_scratch_size != nullptr)
		*out_update_scratch_size = 0;
}

bool reshade::d3d11::device_impl::get_pipeline_shader_group_handles(api::pipeline, uint32_t, uint32_t, void *)
{
	return false;
}
