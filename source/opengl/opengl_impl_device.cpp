/*
 * Copyright (C) 2021 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "opengl_impl_device.hpp"
#include "opengl_impl_type_convert.hpp"
#include "dll_log.hpp"
#include "dll_resources.hpp"
#include "ini_file.hpp"
#include <cstdio> // std::sscanf
#include <cstring> // std::memcpy, std::strcmp, std::strncmp, std::strncpy
#include <algorithm> // std::copy_n, std::fill_n, std::max

#define RESHADE_OPENGL_IMPORT_WITH_VULKAN 1

#if RESHADE_OPENGL_IMPORT_WITH_VULKAN && GL_EXT_memory_object && GL_EXT_memory_object_win32
#include "vulkan/vulkan_impl_type_convert.hpp"

// There is no API in OpenGL to query the memory size of a resource, but that information is necessary to import an external resource
// To solve this, temporarily initialize Vulkan and use it to query the memory requirements instead
static GLuint64 get_resource_import_size(const reshade::api::resource_desc &desc, const GLubyte device_luid[8])
{
	const auto vulkan_module = LoadLibraryW(L"vulkan-1.dll");
	if (vulkan_module == nullptr)
	{
		reshade::log::message(reshade::log::level::error, "Failed to load Vulkan!");
		return 0;
	}

	GLuint64 import_size = 0;

	GladVulkanContext vk;
	vk.GetDeviceProcAddr = reinterpret_cast<PFN_vkGetDeviceProcAddr>(GetProcAddress(vulkan_module, "vkGetDeviceProcAddr"));
	vk.GetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(vulkan_module, "vkGetInstanceProcAddr"));

	if (vk.GetInstanceProcAddr != nullptr && vk.GetDeviceProcAddr != nullptr)
	{
		vk.CreateInstance = reinterpret_cast<PFN_vkCreateInstance>(vk.GetInstanceProcAddr(nullptr, "vkCreateInstance"));
		assert(vk.CreateInstance != nullptr);

		// Create temporary Vulkan instance
		VkApplicationInfo app_info { VK_STRUCTURE_TYPE_APPLICATION_INFO };
		app_info.apiVersion = VK_API_VERSION_1_3;
		app_info.pApplicationName = "ReShade";
		VkInstanceCreateInfo instance_create_info { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
		instance_create_info.pApplicationInfo = &app_info;

		VkInstance instance = VK_NULL_HANDLE;
		if (vk.CreateInstance(&instance_create_info, nullptr, &instance) == VK_SUCCESS)
		{
			vk.DestroyInstance = reinterpret_cast<PFN_vkDestroyInstance>(vk.GetInstanceProcAddr(instance, "vkDestroyInstance"));
			assert(vk.DestroyInstance != nullptr);
			vk.EnumeratePhysicalDevices = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(vk.GetInstanceProcAddr(instance, "vkEnumeratePhysicalDevices"));
			assert(vk.EnumeratePhysicalDevices != nullptr);
			vk.GetPhysicalDeviceProperties2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(vk.GetInstanceProcAddr(instance, "vkGetPhysicalDeviceProperties2"));
			assert(vk.GetPhysicalDeviceProperties2 != nullptr);

			// Find the same physical device used by the OpenGL context
			uint32_t num_physical_devices = 0;
			vk.EnumeratePhysicalDevices(instance, &num_physical_devices, nullptr);
			std::vector<VkPhysicalDevice> physical_devices(num_physical_devices);
			vk.EnumeratePhysicalDevices(instance, &num_physical_devices, physical_devices.data());

			VkPhysicalDevice physical_device = VK_NULL_HANDLE;
			for (uint32_t i = 0; i < num_physical_devices; ++i)
			{
				VkPhysicalDeviceIDProperties device_id_props { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES };
				VkPhysicalDeviceProperties2 device_props { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &device_id_props };
				vk.GetPhysicalDeviceProperties2(physical_devices[i], &device_props);

				if (device_id_props.deviceLUIDValid && std::memcmp(device_id_props.deviceLUID, device_luid, 8) == 0)
				{
					physical_device = physical_devices[i];
					break;
				}
			}

			if (physical_device != VK_NULL_HANDLE)
			{
				vk.GetPhysicalDeviceFeatures2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(vk.GetInstanceProcAddr(instance, "vkGetPhysicalDeviceFeatures2"));
				assert(vk.GetPhysicalDeviceFeatures2 != nullptr);
				vk.CreateDevice = reinterpret_cast<PFN_vkCreateDevice>(vk.GetInstanceProcAddr(instance, "vkCreateDevice"));
				assert(vk.CreateDevice != nullptr);

#if VK_KHR_maintenance9
				VkPhysicalDeviceFeatures2 features { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
				VkPhysicalDeviceMaintenance9FeaturesKHR maintenance9_features { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_9_FEATURES_KHR };
				features.pNext = &maintenance9_features;
				vk.GetPhysicalDeviceFeatures2(physical_device, &features);
#endif

				// Create temporary Vulkan device
				float queue_priority = 0.0f;
				VkDeviceQueueCreateInfo queue_info;

				VkDeviceCreateInfo device_create_info { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
#if VK_KHR_maintenance9
				if (maintenance9_features.maintenance9)
				{
					static const char *maintenance9_name = VK_KHR_MAINTENANCE_9_EXTENSION_NAME;

					device_create_info.pNext = &maintenance9_features;
					device_create_info.enabledExtensionCount = 1;
					device_create_info.ppEnabledExtensionNames = &maintenance9_name;
				}
				// The Steam overlay Vulkan layer calls 'vkAllocateMemory' on device creation, even when the device was created with no queue, which is invalid
				// Always create one queue when it is used to work around this
				if (GetEnvironmentVariableW(L"SteamOverlayGameId", nullptr, 0) || !maintenance9_features.maintenance9)
#endif
				{
					queue_info = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
					queue_info.queueCount = 1;
					queue_info.pQueuePriorities = &queue_priority;

					device_create_info.queueCreateInfoCount = 1;
					device_create_info.pQueueCreateInfos = &queue_info;
				}

				VkDevice device = VK_NULL_HANDLE;
				if (vk.CreateDevice(physical_device, &device_create_info, nullptr, &device) == VK_SUCCESS)
				{
					vk.DestroyDevice = reinterpret_cast<PFN_vkDestroyDevice>(vk.GetDeviceProcAddr(device, "vkDestroyDevice"));
					assert(vk.DestroyDevice != nullptr);
					vk.GetDeviceImageMemoryRequirements = reinterpret_cast<PFN_vkGetDeviceImageMemoryRequirements>(vk.GetDeviceProcAddr(device, "vkGetDeviceImageMemoryRequirements"));
					assert(vk.GetDeviceImageMemoryRequirements != nullptr);

					VkImageCreateInfo create_info { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
					reshade::vulkan::convert_resource_desc(desc, create_info);

					VkDeviceImageMemoryRequirements requirements_info { VK_STRUCTURE_TYPE_DEVICE_IMAGE_MEMORY_REQUIREMENTS };
					requirements_info.pCreateInfo = &create_info;
					VkMemoryRequirements2 requirements { VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2 };
					vk.GetDeviceImageMemoryRequirements(device, &requirements_info, &requirements);

					import_size = requirements.memoryRequirements.size;

					vk.DestroyDevice(device, nullptr);
				}
				else
				{
					reshade::log::message(reshade::log::level::error, "Failed to create temporary Vulkan device!");
				}
			}

			vk.DestroyInstance(instance, nullptr);
		}
		else
		{
			reshade::log::message(reshade::log::level::error, "Failed to create temporary Vulkan instance!");
		}
	}

	FreeLibrary(vulkan_module);

	return import_size;
}
#endif

#define gl _dispatch_table

reshade::opengl::device_impl::device_impl(HDC initial_hdc, HGLRC shared_hglrc, const GladGLContext &dispatch_table, bool compatibility_context) :
	api_object_impl(shared_hglrc),
	_dispatch_table(dispatch_table),
	_compatibility_context(compatibility_context)
{
	// The pixel format has to be the same for all device contexts used with this rendering context, so can cache information about it here
	// See https://docs.microsoft.com/windows/win32/api/wingdi/nf-wingdi-wglmakecurrent
	_pixel_format = GetPixelFormat(initial_hdc);

	RECT window_rect = {};
	GetClientRect(WindowFromDC(initial_hdc), &window_rect);

	PIXELFORMATDESCRIPTOR pfd = { sizeof(pfd) };
	DescribePixelFormat(initial_hdc, _pixel_format, sizeof(pfd), &pfd);

	switch (pfd.cDepthBits)
	{
	default:
	case  0:
		_default_depth_format = api::format::unknown; // No depth in this pixel format
		break;
	case 16:
		_default_depth_format = pfd.cStencilBits ? api::format::d16_unorm_s8_uint : api::format::d16_unorm;
		break;
	case 24:
		_default_depth_format = pfd.cStencilBits ? api::format::d24_unorm_s8_uint : api::format::d24_unorm_x8_uint;
		break;
	case 32:
		_default_depth_format = pfd.cStencilBits ? api::format::d32_float_s8_uint : api::format::d32_float;
		break;
	}

	_default_fbo_desc.type = reshade::api::resource_type::surface;
	_default_fbo_desc.texture.width = window_rect.right;
	_default_fbo_desc.texture.height = window_rect.bottom;
	_default_fbo_desc.texture.depth_or_layers = 1;
	_default_fbo_desc.texture.levels = 1;
	_default_fbo_desc.texture.format = convert_pixel_format(pfd);
	_default_fbo_desc.texture.samples = 1;
	_default_fbo_desc.heap = reshade::api::memory_heap::default_;
	_default_fbo_desc.usage = reshade::api::resource_usage::render_target | reshade::api::resource_usage::copy_dest | reshade::api::resource_usage::copy_source | reshade::api::resource_usage::resolve_dest;

	if (pfd.dwFlags & PFD_STEREO)
		_default_fbo_desc.texture.depth_or_layers = 2;

	if (wglGetPixelFormatAttribivARB != nullptr)
	{
		int attrib_names[1] = { 0x2042 /* WGL_SAMPLES_ARB */ }, attrib_values[1] = {};
		if (wglGetPixelFormatAttribivARB(initial_hdc, _pixel_format, 0, 1, attrib_names, attrib_values))
		{
			if (attrib_values[0] != 0)
				_default_fbo_desc.texture.samples = static_cast<uint16_t>(attrib_values[0]);
		}
	}

	// Check for special extension to detect whether this is a compatibility context (https://www.khronos.org/opengl/wiki/OpenGL_Context#OpenGL_3.1_and_ARB_compatibility)
	GLint num_extensions = 0;
	gl.GetIntegerv(GL_NUM_EXTENSIONS, &num_extensions);
	for (GLint i = 0; i < num_extensions; ++i)
	{
		const GLubyte *const extension = gl.GetStringi(GL_EXTENSIONS, i);
		if (std::strcmp(reinterpret_cast<const char *>(extension), "GL_ARB_compatibility") == 0)
		{
			_compatibility_context = true;
			break;
		}
	}

	// Some games use fixed resource names, which can clash with the ones ReShade generates below, since most implementations will return values linearly
	// Reserve a configurable range of resource names in old OpenGL games (which will use a compatibility context) to work around this
	// - Call of Duty uses buffer and texture names in range 0-1500
	// - Call of Duty: United Offensive uses buffer names in range 0-2500
	// - Star Wars Jedi Knight II: Jedi Outcast uses texture names in range 2000-3000
	// - The Chronicles of Riddick: Assault on Dark Athena uses buffer names in range 0-8000
	unsigned int num_reserve_buffer_names = _compatibility_context ? 8000 : 0;
	reshade::global_config().get("APP", "ReserveBufferNames", num_reserve_buffer_names);
	_reserved_buffer_names.resize(num_reserve_buffer_names);
	if (!_reserved_buffer_names.empty())
		gl.GenBuffers(static_cast<GLsizei>(_reserved_buffer_names.size()), _reserved_buffer_names.data());
	unsigned int num_reserve_texture_names = _compatibility_context ? 4000 : 0;
	reshade::global_config().get("APP", "ReserveTextureNames", num_reserve_texture_names);
	_reserved_texture_names.resize(num_reserve_texture_names);
	if (!_reserved_texture_names.empty())
		gl.GenTextures(static_cast<GLsizei>(_reserved_texture_names.size()), _reserved_texture_names.data());

	// Create mipmap generation states used in the 'command_list::generate_mipmaps' implementation
	{
		const resources::data_resource cs = resources::load_data_resource(IDR_MIPMAP_CS_GLSL);

		const int shader_source_length[] = { static_cast<int>(cs.data_size) };
		const char *const shader_source[] = { static_cast<const char *>(cs.data) };

		const GLuint mipmap_cs = gl.CreateShader(GL_COMPUTE_SHADER);
		gl.ShaderSource(mipmap_cs, static_cast<GLsizei>(std::size(shader_source)), shader_source, shader_source_length);
		gl.CompileShader(mipmap_cs);

		_mipmap_program = gl.CreateProgram();
		gl.AttachShader(_mipmap_program, mipmap_cs);
		gl.LinkProgram(_mipmap_program);
		gl.DeleteShader(mipmap_cs);
	}
}
reshade::opengl::device_impl::~device_impl()
{
	assert(_map_lookup.empty());

	// Destroy mipmap generation program
	gl.DeleteProgram(_mipmap_program);

	// Free range of reserved resource names
	gl.DeleteBuffers(static_cast<GLsizei>(_reserved_buffer_names.size()), _reserved_buffer_names.data());
	gl.DeleteTextures(static_cast<GLsizei>(_reserved_texture_names.size()), _reserved_texture_names.data());
}

bool reshade::opengl::device_impl::get_property(api::device_properties property, void *data) const
{
	switch (property)
	{
	case api::device_properties::api_version:
	{
		GLint major = 0, minor = 0;
		gl.GetIntegerv(GL_MAJOR_VERSION, &major);
		gl.GetIntegerv(GL_MINOR_VERSION, &minor);
		*static_cast<uint32_t *>(data) = (major << 12) | (minor << 8);
		return true;
	}
	case api::device_properties::driver_version:
		*static_cast<uint32_t *>(data) = 0;
		return false;
	case api::device_properties::vendor_id:
	case api::device_properties::device_id:
	{
		// Query vendor and device ID from Windows assuming we are running on the primary display device
		// This is done because the information reported by OpenGL is not always reflecting the actual rendering device (e.g. on NVIDIA Optimus laptops)
		DISPLAY_DEVICEA dd = { sizeof(dd) };
		for (DWORD i = 0; EnumDisplayDevicesA(nullptr, i, &dd, 0) != FALSE; ++i)
		{
			if ((dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) != 0)
			{
				return std::sscanf(dd.DeviceID, property == api::device_properties::vendor_id ? "PCI\\VEN_%x&DEV_%*x" : "PCI\\VEN_%*x&DEV_%x", static_cast<uint32_t *>(data)) != 0;
			}
		}
		return false;
	}
	case api::device_properties::description:
	{
		const GLubyte *const name = gl.GetString(GL_RENDERER);
		std::strncpy(static_cast<char *>(data), reinterpret_cast<const char *>(name), 256);
		return true;
	}
	case api::device_properties::adapter_luid:
#if GL_EXT_memory_object
		if (gl.EXT_memory_object)
		{
			gl.GetUnsignedBytevEXT(GL_DEVICE_LUID_EXT, static_cast<GLubyte *>(data));
			return true;
		}
#endif
		return false;
	default:
		return false;
	}
}

bool reshade::opengl::device_impl::check_capability(api::device_caps capability) const
{
	GLint value;

	switch (capability)
	{
	case api::device_caps::compute_shader:
		return true; // OpenGL 4.3
	case api::device_caps::geometry_shader:
		return true; // OpenGL 3.2
	case api::device_caps::hull_and_domain_shader:
		return true; // OpenGL 4.0
	case api::device_caps::logic_op:
		return true; // OpenGL 1.1
	case api::device_caps::dual_source_blend:
		return true; // OpenGL 3.3
	case api::device_caps::independent_blend:
		return true; // OpenGL 4.0
	case api::device_caps::fill_mode_non_solid:
		return true;
	case api::device_caps::conservative_rasterization:
		return false;
	case api::device_caps::bind_render_targets_and_depth_stencil:
	case api::device_caps::multi_viewport:
		return true;
	case api::device_caps::partial_push_constant_updates:
		return false;
	case api::device_caps::partial_push_descriptor_updates:
		return true;
	case api::device_caps::draw_instanced:
		return true; // OpenGL 3.1
	case api::device_caps::draw_or_dispatch_indirect:
		return true; // OpenGL 4.0
	case api::device_caps::copy_buffer_region:
	case api::device_caps::copy_buffer_to_texture:
	case api::device_caps::blit:
	case api::device_caps::resolve_region:
		return true;
	case api::device_caps::copy_query_heap_results:
		return gl.GetQueryBufferObjectui64v != nullptr; // OpenGL 4.5
	case api::device_caps::sampler_compare:
		return true;
	case api::device_caps::sampler_anisotropic:
		gl.GetIntegerv(GL_TEXTURE_MAX_ANISOTROPY, &value); // Core in OpenGL 4.6
		return value > 1;
	case api::device_caps::sampler_with_resource_view:
		return true;
	case api::device_caps::shared_resource:
	case api::device_caps::shared_resource_nt_handle:
#if GL_EXT_memory_object && GL_EXT_memory_object_win32
		return gl.EXT_memory_object && gl.EXT_memory_object_win32;
#else
		return false;
#endif
	case api::device_caps::resolve_depth_stencil:
		return true;
	case api::device_caps::shared_fence:
	case api::device_caps::shared_fence_nt_handle:
#if GL_EXT_semaphore && GL_EXT_semaphore_win32
		return gl.EXT_semaphore && gl.EXT_semaphore_win32;
#else
		return false;
#endif
	case api::device_caps::amplification_and_mesh_shader:
	case api::device_caps::ray_tracing:
		return false;
	case api::device_caps::update_buffer_region_command:
	case api::device_caps::update_texture_region_command:
		return true;
	case api::device_caps::gpu_upload_heap:
	default:
		return false;
	}
}
bool reshade::opengl::device_impl::check_format_support(api::format format, api::resource_usage usage) const
{
	const GLenum internal_format = convert_format(format);
	if (internal_format == GL_NONE)
		return false;

	GLint supported = GL_FALSE;
	gl.GetInternalformativ(GL_TEXTURE_2D, internal_format, GL_INTERNALFORMAT_SUPPORTED, 1, &supported);

	GLint supported_depth = GL_TRUE;
	GLint supported_stencil = GL_TRUE;
	if ((usage & api::resource_usage::depth_stencil) != 0)
	{
		gl.GetInternalformativ(GL_TEXTURE_2D, internal_format, GL_DEPTH_RENDERABLE, 1, &supported_depth);
		gl.GetInternalformativ(GL_TEXTURE_2D, internal_format, GL_STENCIL_RENDERABLE, 1, &supported_stencil);
	}

	GLint supported_color_render = GL_TRUE;
	GLint supported_render_target = GL_CAVEAT_SUPPORT;
	if ((usage & api::resource_usage::render_target) != 0)
	{
		gl.GetInternalformativ(GL_TEXTURE_2D, internal_format, GL_COLOR_RENDERABLE, 1, &supported_color_render);
		gl.GetInternalformativ(GL_TEXTURE_2D, internal_format, GL_FRAMEBUFFER_RENDERABLE, 1, &supported_render_target);
	}

	GLint supported_unordered_access_load = GL_CAVEAT_SUPPORT;
	GLint supported_unordered_access_store = GL_CAVEAT_SUPPORT;
	if ((usage & api::resource_usage::unordered_access) != 0)
	{
		gl.GetInternalformativ(GL_TEXTURE_2D, internal_format, GL_SHADER_IMAGE_LOAD, 1, &supported_unordered_access_load);
		gl.GetInternalformativ(GL_TEXTURE_2D, internal_format, GL_SHADER_IMAGE_STORE, 1, &supported_unordered_access_store);
	}

	return supported && (supported_depth || supported_stencil) && (supported_color_render && supported_render_target) && (supported_unordered_access_load && supported_unordered_access_store);
}

bool reshade::opengl::device_impl::create_sampler(const api::sampler_desc &desc, api::sampler *out_sampler)
{
	GLuint object = 0;
	gl.GenSamplers(1, &object);

	GLenum min_filter = GL_NONE;
	GLenum mag_filter = GL_NONE;
	switch (desc.filter)
	{
	case api::filter_mode::min_mag_mip_point:
	case api::filter_mode::compare_min_mag_mip_point:
		min_filter = GL_NEAREST_MIPMAP_NEAREST;
		mag_filter = GL_NEAREST;
		break;
	case api::filter_mode::min_mag_point_mip_linear:
	case api::filter_mode::compare_min_mag_point_mip_linear:
		min_filter = GL_NEAREST_MIPMAP_LINEAR;
		mag_filter = GL_NEAREST;
		break;
	case api::filter_mode::min_point_mag_linear_mip_point:
	case api::filter_mode::compare_min_point_mag_linear_mip_point:
		min_filter = GL_NEAREST_MIPMAP_NEAREST;
		mag_filter = GL_LINEAR;
		break;
	case api::filter_mode::min_point_mag_mip_linear:
	case api::filter_mode::compare_min_point_mag_mip_linear:
		min_filter = GL_NEAREST_MIPMAP_LINEAR;
		mag_filter = GL_LINEAR;
		break;
	case api::filter_mode::min_linear_mag_mip_point:
	case api::filter_mode::compare_min_linear_mag_mip_point:
		min_filter = GL_LINEAR_MIPMAP_NEAREST;
		mag_filter = GL_NEAREST;
		break;
	case api::filter_mode::min_linear_mag_point_mip_linear:
	case api::filter_mode::compare_min_linear_mag_point_mip_linear:
		min_filter = GL_LINEAR_MIPMAP_LINEAR;
		mag_filter = GL_NEAREST;
		break;
	case api::filter_mode::min_mag_anisotropic_mip_point:
	case api::filter_mode::compare_min_mag_anisotropic_mip_point:
		gl.SamplerParameterf(object, GL_TEXTURE_MAX_ANISOTROPY, desc.max_anisotropy);
		[[fallthrough]];
	case api::filter_mode::min_mag_linear_mip_point:
	case api::filter_mode::compare_min_mag_linear_mip_point:
		min_filter = GL_LINEAR_MIPMAP_NEAREST;
		mag_filter = GL_LINEAR;
		break;
	case api::filter_mode::anisotropic:
	case api::filter_mode::compare_anisotropic:
		gl.SamplerParameterf(object, GL_TEXTURE_MAX_ANISOTROPY, desc.max_anisotropy);
		[[fallthrough]];
	case api::filter_mode::min_mag_mip_linear:
	case api::filter_mode::compare_min_mag_mip_linear:
		min_filter = GL_LINEAR_MIPMAP_LINEAR;
		mag_filter = GL_LINEAR;
		break;
	}

	const auto convert_address_mode = [](api::texture_address_mode value) {
		switch (value)
		{
		case api::texture_address_mode::wrap:
			return GL_REPEAT;
		case api::texture_address_mode::mirror:
			return GL_MIRRORED_REPEAT;
		case api::texture_address_mode::clamp:
			return GL_CLAMP_TO_EDGE;
		case api::texture_address_mode::border:
			return GL_CLAMP_TO_BORDER;
		default:
			return GL_NONE;
		}
	};

	gl.SamplerParameteri(object, GL_TEXTURE_MIN_FILTER, min_filter);
	gl.SamplerParameteri(object, GL_TEXTURE_MAG_FILTER, mag_filter);
	gl.SamplerParameteri(object, GL_TEXTURE_WRAP_S, convert_address_mode(desc.address_u));
	gl.SamplerParameteri(object, GL_TEXTURE_WRAP_T, convert_address_mode(desc.address_v));
	gl.SamplerParameteri(object, GL_TEXTURE_WRAP_R, convert_address_mode(desc.address_w));
	gl.SamplerParameterf(object, GL_TEXTURE_LOD_BIAS, desc.mip_lod_bias);
	gl.SamplerParameteri(object, GL_TEXTURE_COMPARE_MODE, (static_cast<uint32_t>(desc.filter) & 0x80) != 0 ? GL_COMPARE_REF_TO_TEXTURE : GL_NONE);
	gl.SamplerParameteri(object, GL_TEXTURE_COMPARE_FUNC, convert_compare_op(desc.compare_op));
	gl.SamplerParameterf(object, GL_TEXTURE_MIN_LOD, desc.min_lod);
	gl.SamplerParameterf(object, GL_TEXTURE_MAX_LOD, desc.max_lod);

	gl.SamplerParameterfv(object, GL_TEXTURE_BORDER_COLOR, desc.border_color);

	*out_sampler = { static_cast<uint64_t>(object) };
	return true;
}
void reshade::opengl::device_impl::destroy_sampler(api::sampler sampler)
{
	const GLuint object = sampler.handle & 0xFFFFFFFF;
	gl.DeleteSamplers(1, &object);
}

bool reshade::opengl::device_impl::create_resource(const api::resource_desc &desc, const api::subresource_data *initial_data, api::resource_usage, api::resource *out_resource, void **shared_handle)
{
	*out_resource = { 0 };

	GLenum target = GL_NONE;
	switch (desc.type)
	{
	case api::resource_type::buffer:
		switch (desc.usage & (api::resource_usage::index_buffer | api::resource_usage::vertex_buffer | api::resource_usage::constant_buffer | api::resource_usage::stream_output))
		{
		case api::resource_usage::index_buffer:
			target = GL_ELEMENT_ARRAY_BUFFER;
			break;
		case api::resource_usage::vertex_buffer:
			target = GL_ARRAY_BUFFER;
			break;
		case api::resource_usage::constant_buffer:
			target = GL_UNIFORM_BUFFER;
			break;
		case api::resource_usage::stream_output:
			target = GL_TRANSFORM_FEEDBACK_BUFFER;
			break;
		default:
			target = GL_COPY_WRITE_BUFFER;
			if (desc.heap == api::memory_heap::readback)
				target = GL_PIXEL_PACK_BUFFER;
			else if (desc.heap == api::memory_heap::upload)
				target = GL_PIXEL_UNPACK_BUFFER;
			break;
		}
		break;
	case api::resource_type::texture_1d:
		if (desc.texture.samples > 1)
			return false;
		target = desc.texture.depth_or_layers > 1 ? GL_TEXTURE_1D_ARRAY : GL_TEXTURE_1D;
		break;
	case api::resource_type::texture_2d:
		if ((desc.flags & api::resource_flags::cube_compatible) == 0)
		{
			if (desc.texture.samples > 1)
			{
				if (desc.texture.levels > 1)
					return false;
				target = desc.texture.depth_or_layers > 1 ? GL_TEXTURE_2D_MULTISAMPLE_ARRAY : GL_TEXTURE_2D_MULTISAMPLE;
			}
			else
			{
				target = desc.texture.depth_or_layers > 1 ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D;
			}
		}
		else
		{
			if (desc.texture.samples > 1)
				return false;
			target = desc.texture.depth_or_layers > 6 ? GL_TEXTURE_CUBE_MAP_ARRAY : GL_TEXTURE_CUBE_MAP;
		}
		break;
	case api::resource_type::texture_3d:
		if (desc.texture.samples > 1)
			return false;
		target = GL_TEXTURE_3D;
		break;
	case api::resource_type::surface:
		target = GL_RENDERBUFFER;
		break;
	default:
		return false;
	}

	GLenum shared_handle_type = GL_NONE;
	if ((desc.flags & api::resource_flags::shared) != 0)
	{
#if GL_EXT_memory_object && GL_EXT_memory_object_win32
		if (!gl.EXT_memory_object || !gl.EXT_memory_object_win32)
			return false;

		// Only import is supported
		if (shared_handle == nullptr || *shared_handle == nullptr)
			return false;

		assert(initial_data == nullptr);

		if ((desc.flags & api::resource_flags::shared_nt_handle) != 0)
			shared_handle_type = GL_HANDLE_TYPE_OPAQUE_WIN32_EXT;
		else
			shared_handle_type = GL_HANDLE_TYPE_OPAQUE_WIN32_KMT_EXT;
#else
		return false;
#endif
	}

	GLuint object = 0;
	GLuint prev_binding = 0;
	gl.GetIntegerv(get_binding_for_target(target), reinterpret_cast<GLint *>(&prev_binding));

	// Clear any errors that may still be on the stack
	while (gl.GetError() != GL_NO_ERROR)
		continue;
	GLenum status = GL_NO_ERROR;

	if (desc.type == api::resource_type::buffer)
	{
		if (desc.buffer.size == 0)
			return false;

		gl.GenBuffers(1, &object);
		gl.BindBuffer(target, object);

		GLsizeiptr buffer_size = 0;
		GLbitfield storage_flags = GL_NONE;
		convert_resource_desc(desc, buffer_size, storage_flags);

#if GL_EXT_memory_object && GL_EXT_memory_object_win32
		if (shared_handle_type != GL_NONE)
		{
			GLuint mem = 0;
			gl.CreateMemoryObjectsEXT(1, &mem);
			gl.ImportMemoryWin32HandleEXT(mem, buffer_size, shared_handle_type, *shared_handle);

			gl.BufferStorageMemEXT(target, buffer_size, mem, 0);

			gl.DeleteMemoryObjectsEXT(1, &mem);
		}
		else
#endif
		{
			// Upload of initial data is using 'glBufferSubData', which requires the dynamic storage flag
			if (initial_data != nullptr)
				storage_flags |= GL_DYNAMIC_STORAGE_BIT;

			if (gl.VERSION_4_4)
				gl.BufferStorage(target, buffer_size, nullptr, storage_flags);
			else
				gl.BufferData(target, buffer_size, nullptr, GL_DYNAMIC_DRAW);
		}

		status = gl.GetError();

		if (initial_data != nullptr && status == GL_NO_ERROR)
		{
			update_buffer_region(initial_data->data, make_resource_handle(GL_BUFFER, object), 0, desc.buffer.size);
		}

		gl.BindBuffer(target, prev_binding);

		// Handles to buffer resources always have the target set to 'GL_BUFFER'
		target = GL_BUFFER;

		if (status != GL_NO_ERROR)
		{
			gl.DeleteBuffers(1, &object);
			return false;
		}
	}
	else if (desc.type != api::resource_type::surface)
	{
		GLint swizzle_mask[4] = { GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA };

		const GLenum internal_format = convert_format(desc.texture.format, swizzle_mask);
		if (desc.texture.width == 0 || internal_format == GL_NONE)
			return false;

		gl.GenTextures(1, &object);
		gl.BindTexture(target, object);

		GLuint levels = desc.texture.levels;
		if (levels == 0)
		{
			DWORD bit_index = 0;
			BitScanReverse(&bit_index, std::max(desc.texture.width, desc.texture.height));
			levels = static_cast<GLuint>(bit_index) + 1;
		}

		GLuint depth_or_layers = desc.texture.depth_or_layers;

#if GL_EXT_memory_object && GL_EXT_memory_object_win32
		if (shared_handle_type != GL_NONE)
		{
			GLuint mem = 0;
			gl.CreateMemoryObjectsEXT(1, &mem);

#if RESHADE_OPENGL_IMPORT_WITH_VULKAN
			GLubyte device_luid[8] = {};
			gl.GetUnsignedBytevEXT(GL_DEVICE_LUID_EXT, device_luid);

			GLuint64 import_size = get_resource_import_size(desc, device_luid);
			// Fall back to naive calculation if querying the actual resource size was not successful
			if (import_size == 0)
#else
			GLuint64 import_size = 0;
#endif
			{
				for (uint32_t level = 0, width = desc.texture.width, height = desc.texture.height; level < levels; ++level, width /= 2, height /= 2)
					import_size += api::format_slice_pitch(desc.texture.format, api::format_row_pitch(desc.texture.format, width), height);
				import_size *= desc.texture.depth_or_layers;
			}

			gl.ImportMemoryWin32HandleEXT(mem, import_size, shared_handle_type, *shared_handle);

			switch (target)
			{
			case GL_TEXTURE_1D:
				gl.TexStorageMem1DEXT(target, levels, internal_format, desc.texture.width, mem, 0);
				break;
			case GL_TEXTURE_1D_ARRAY:
				gl.TexStorageMem2DEXT(target, levels, internal_format, desc.texture.width, depth_or_layers, mem, 0);
				break;
			case GL_TEXTURE_CUBE_MAP:
				assert(depth_or_layers == 6);
				[[fallthrough]];
			case GL_TEXTURE_2D:
				gl.TexStorageMem2DEXT(target, levels, internal_format, desc.texture.width, desc.texture.height, mem, 0);
				break;
			case GL_TEXTURE_2D_MULTISAMPLE:
				gl.TexStorageMem2DMultisampleEXT(target, desc.texture.samples, internal_format, desc.texture.width, desc.texture.height, GL_FALSE, mem, 0);
				break;
			case GL_TEXTURE_CUBE_MAP_ARRAY:
				assert((depth_or_layers % 6) == 0);
				[[fallthrough]];
			case GL_TEXTURE_2D_ARRAY:
			case GL_TEXTURE_3D:
				gl.TexStorageMem3DEXT(target, levels, internal_format, desc.texture.width, desc.texture.height, depth_or_layers, mem, 0);
				break;
			case GL_TEXTURE_2D_MULTISAMPLE_ARRAY:
				gl.TexStorageMem3DMultisampleEXT(target, desc.texture.samples, internal_format, desc.texture.width, desc.texture.height, depth_or_layers, GL_FALSE, mem, 0);
				break;
			}

			gl.DeleteMemoryObjectsEXT(1, &mem);
		}
		else
#endif
		{
			switch (target)
			{
			case GL_TEXTURE_1D:
				gl.TexStorage1D(target, levels, internal_format, desc.texture.width);
				break;
			case GL_TEXTURE_1D_ARRAY:
				gl.TexStorage2D(target, levels, internal_format, desc.texture.width, depth_or_layers);
				break;
			case GL_TEXTURE_CUBE_MAP:
				assert(depth_or_layers == 6);
				[[fallthrough]];
			case GL_TEXTURE_2D:
				gl.TexStorage2D(target, levels, internal_format, desc.texture.width, desc.texture.height);
				break;
			case GL_TEXTURE_2D_MULTISAMPLE:
				gl.TexStorage2DMultisample(target, desc.texture.samples, internal_format, desc.texture.width, desc.texture.height, GL_FALSE);
				break;
			case GL_TEXTURE_CUBE_MAP_ARRAY:
				assert((depth_or_layers % 6) == 0);
				[[fallthrough]];
			case GL_TEXTURE_2D_ARRAY:
			case GL_TEXTURE_3D:
				gl.TexStorage3D(target, levels, internal_format, desc.texture.width, desc.texture.height, depth_or_layers);
				break;
			case GL_TEXTURE_2D_MULTISAMPLE_ARRAY:
				gl.TexStorage3DMultisample(target, desc.texture.samples, internal_format, desc.texture.width, desc.texture.height, depth_or_layers, GL_FALSE);
				break;
			}
		}

		status = gl.GetError();

		gl.TexParameteriv(target, GL_TEXTURE_SWIZZLE_RGBA, swizzle_mask);

		if (initial_data != nullptr && status == GL_NO_ERROR)
		{
			// Only the first level of each layer is uploaded if the number of levels was chosen automatically
			for (uint32_t subresource = 0; subresource < (desc.type == api::resource_type::texture_3d ? 1u : static_cast<uint32_t>(desc.texture.depth_or_layers)) * (desc.texture.levels == 0 ? 1u : static_cast<uint32_t>(desc.texture.levels)); ++subresource)
				update_texture_region(initial_data[subresource], make_resource_handle(target, object), desc.texture.levels == 0 ? subresource * levels : subresource, nullptr);

			if (desc.texture.levels == 0 && (desc.flags & api::resource_flags::generate_mipmaps) != 0)
				gl.GenerateMipmap(target);
		}

		gl.BindTexture(target, prev_binding);

		if (status != GL_NO_ERROR)
		{
			gl.DeleteTextures(1, &object);
			return false;
		}
	}
	else
	{
		const GLenum internal_format = convert_format(desc.texture.format);
		if (desc.texture.width == 0 || desc.texture.height == 0 || internal_format == GL_NONE)
			return false;

		gl.GenRenderbuffers(1, &object);
		gl.BindRenderbuffer(target, object);

		if (desc.texture.samples > 1)
			gl.RenderbufferStorageMultisample(target, desc.texture.samples, internal_format, desc.texture.width, desc.texture.height);
		else
			gl.RenderbufferStorage(target, internal_format, desc.texture.width, desc.texture.height);

		status = gl.GetError();

		gl.BindRenderbuffer(target, prev_binding);

		if (status != GL_NO_ERROR)
		{
			gl.DeleteRenderbuffers(1, &object);
			return false;
		}
	}

	*out_resource = make_resource_handle(target, object);
	return true;
}
void reshade::opengl::device_impl::destroy_resource(api::resource resource)
{
	const GLuint object = resource.handle & 0xFFFFFFFF;
	switch (resource.handle >> 40)
	{
	case GL_BUFFER:
		gl.DeleteBuffers(1, &object);
		break;
	case GL_TEXTURE_BUFFER:
	case GL_TEXTURE_1D:
	case GL_TEXTURE_1D_ARRAY:
	case GL_TEXTURE_2D:
	case GL_TEXTURE_2D_ARRAY:
	case GL_TEXTURE_2D_MULTISAMPLE:
	case GL_TEXTURE_2D_MULTISAMPLE_ARRAY:
	case GL_TEXTURE_3D:
	case GL_TEXTURE_CUBE_MAP:
	case GL_TEXTURE_CUBE_MAP_ARRAY:
	case GL_TEXTURE_RECTANGLE:
		gl.DeleteTextures(1, &object);
		break;
	case GL_RENDERBUFFER:
		gl.DeleteRenderbuffers(1, &object);
		break;
	case GL_FRAMEBUFFER_DEFAULT:
		assert(false); // It is not allowed to destroy the default frame buffer
		break;
	default:
		assert(object == 0);
		break;
	}
}

reshade::api::resource_desc reshade::opengl::device_impl::get_resource_desc(api::resource resource) const
{
	const GLenum target = resource.handle >> 40;
	const GLuint object = resource.handle & 0xFFFFFFFF;

	api::resource_desc desc;

	switch (target)
	{
	case GL_BUFFER:
		{
#ifndef _WIN64
			GLint size = 0;
#else
			GLint64 size = 0;
#endif
			GLbitfield storage_flags = GL_NONE;

			if (gl.VERSION_4_5)
			{
#ifndef _WIN64
				gl.GetNamedBufferParameteriv(object, GL_BUFFER_SIZE, &size);
#else
				gl.GetNamedBufferParameteri64v(object, GL_BUFFER_SIZE, &size);
#endif
				gl.GetNamedBufferParameteriv(object, GL_BUFFER_STORAGE_FLAGS, reinterpret_cast<GLint *>(&storage_flags));
			}
			else
			{
				GLuint prev_binding = 0;
				gl.GetIntegerv(GL_COPY_READ_BUFFER_BINDING, reinterpret_cast<GLint *>(&prev_binding));
				if (object != prev_binding)
					gl.BindBuffer(GL_COPY_READ_BUFFER, object);

#ifndef _WIN64
				gl.GetBufferParameteriv(GL_COPY_READ_BUFFER, GL_BUFFER_SIZE, &size);
#else
				gl.GetBufferParameteri64v(GL_COPY_READ_BUFFER, GL_BUFFER_SIZE, &size);
#endif
				gl.GetBufferParameteriv(GL_COPY_READ_BUFFER, GL_BUFFER_STORAGE_FLAGS, reinterpret_cast<GLint *>(&storage_flags));

				if (object != prev_binding)
					gl.BindBuffer(GL_COPY_READ_BUFFER, prev_binding);
			}

			desc = convert_resource_desc(target, size, storage_flags);
		}
		break;
	case GL_TEXTURE_BUFFER:
	case GL_TEXTURE_1D:
	case GL_TEXTURE_1D_ARRAY:
	case GL_TEXTURE_2D:
	case GL_TEXTURE_2D_ARRAY:
	case GL_TEXTURE_2D_MULTISAMPLE:
	case GL_TEXTURE_2D_MULTISAMPLE_ARRAY:
	case GL_TEXTURE_3D:
	case GL_TEXTURE_CUBE_MAP:
	case GL_TEXTURE_CUBE_MAP_ARRAY:
	case GL_TEXTURE_RECTANGLE:
		{
			GLint width = 0, height = 1, depth = 1, levels = 1, samples = 1, internal_format = GL_NONE;
			GLint swizzle_mask[4] = { GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA };

			if (gl.VERSION_4_5)
			{
				gl.GetTextureLevelParameteriv(object, 0, GL_TEXTURE_WIDTH, &width);
				gl.GetTextureLevelParameteriv(object, 0, GL_TEXTURE_HEIGHT, &height);
				gl.GetTextureLevelParameteriv(object, 0, GL_TEXTURE_DEPTH, &depth);
				gl.GetTextureLevelParameteriv(object, 0, GL_TEXTURE_INTERNAL_FORMAT, &internal_format);
				gl.GetTextureLevelParameteriv(object, 0, GL_TEXTURE_SAMPLES, &samples);

				// Buffer, rectangle and multisample textures do not have mipmaps
				if (target != GL_TEXTURE_BUFFER)
				{
					if (target != GL_TEXTURE_RECTANGLE && target != GL_TEXTURE_2D_MULTISAMPLE && target != GL_TEXTURE_2D_MULTISAMPLE_ARRAY)
					{
						gl.GetTextureParameteriv(object, GL_TEXTURE_IMMUTABLE_LEVELS, &levels);
						if (levels == 0)
						{
							// If number of mipmap levels is not immutable, need to walk through the mipmap chain and check how many actually exist
							GLint max_level = 0;
							gl.GetTextureParameteriv(object, GL_TEXTURE_MAX_LEVEL, &max_level);
							for (levels = 1; levels <= max_level; ++levels)
							{
								GLint level_w = 0;
								// Check if this mipmap level does exist
								gl.GetTextureLevelParameteriv(object, levels, GL_TEXTURE_WIDTH, &level_w);
								if (0 == level_w)
									break;
							}
						}
					}

					gl.GetTextureParameteriv(object, GL_TEXTURE_SWIZZLE_RGBA, swizzle_mask);
				}
			}
			else
			{
				GLuint prev_binding = 0;
				gl.GetIntegerv(get_binding_for_target(target), reinterpret_cast<GLint *>(&prev_binding));
				if (object != prev_binding)
					gl.BindTexture(target, object);

				GLenum level_target = target;
				if (target == GL_TEXTURE_CUBE_MAP)
					level_target = GL_TEXTURE_CUBE_MAP_POSITIVE_X;

				gl.GetTexLevelParameteriv(level_target, 0, GL_TEXTURE_WIDTH, &width);
				gl.GetTexLevelParameteriv(level_target, 0, GL_TEXTURE_HEIGHT, &height);
				gl.GetTexLevelParameteriv(level_target, 0, GL_TEXTURE_DEPTH, &depth);
				gl.GetTexLevelParameteriv(level_target, 0, GL_TEXTURE_INTERNAL_FORMAT, &internal_format);
				gl.GetTexLevelParameteriv(level_target, 0, GL_TEXTURE_SAMPLES, &samples);

				if (target != GL_TEXTURE_BUFFER)
				{
					if (target != GL_TEXTURE_RECTANGLE && target != GL_TEXTURE_2D_MULTISAMPLE && target != GL_TEXTURE_2D_MULTISAMPLE_ARRAY)
					{
						gl.GetTexParameteriv(target, GL_TEXTURE_IMMUTABLE_LEVELS, &levels);
						if (levels == 0)
						{
							GLint max_level = 0;
							gl.GetTexParameteriv(target, GL_TEXTURE_MAX_LEVEL, &max_level);
							for (levels = 1; levels <= max_level; ++levels)
							{
								GLint level_w = 0;
								gl.GetTexLevelParameteriv(level_target, levels, GL_TEXTURE_WIDTH, &level_w);
								if (0 == level_w)
									break;
							}
						}
					}

					gl.GetTexParameteriv(target, GL_TEXTURE_SWIZZLE_RGBA, swizzle_mask);
				}

				if (object != prev_binding)
					gl.BindTexture(target, prev_binding);
			}

			if (0 == levels)
				levels = 1;
			if (0 == samples)
				samples = 1;

			assert(width != 0);

			desc = convert_resource_desc(target, levels, samples, internal_format, width, height, depth, swizzle_mask);
		}
		break;
	case GL_RENDERBUFFER:
		{
			GLint width = 0, height = 1, samples = 1, internal_format = GL_NONE;

			if (gl.VERSION_4_5)
			{
				gl.GetNamedRenderbufferParameteriv(object, GL_RENDERBUFFER_WIDTH, &width);
				gl.GetNamedRenderbufferParameteriv(object, GL_RENDERBUFFER_HEIGHT, &height);
				gl.GetNamedRenderbufferParameteriv(object, GL_RENDERBUFFER_INTERNAL_FORMAT, &internal_format);
				gl.GetNamedRenderbufferParameteriv(object, GL_RENDERBUFFER_SAMPLES, &samples);
			}
			else
			{
				GLuint prev_binding = 0;
				gl.GetIntegerv(GL_RENDERBUFFER_BINDING, reinterpret_cast<GLint *>(&prev_binding));
				if (object != prev_binding)
					gl.BindRenderbuffer(GL_RENDERBUFFER, object);

				gl.GetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_WIDTH, &width);
				gl.GetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_HEIGHT, &height);
				gl.GetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_INTERNAL_FORMAT, &internal_format);
				gl.GetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_SAMPLES, &samples);

				if (object != prev_binding)
					gl.BindRenderbuffer(GL_RENDERBUFFER, prev_binding);
			}

			if (0 == samples)
				samples = 1;

			assert(width != 0);

			desc = convert_resource_desc(target, 1, samples, internal_format, width, height);
		}
		break;
	case GL_FRAMEBUFFER_DEFAULT:
		{
			desc = _default_fbo_desc;

			if (object == GL_DEPTH_STENCIL_ATTACHMENT || object == GL_DEPTH_ATTACHMENT || object == GL_STENCIL_ATTACHMENT)
			{
				desc.texture.format = _default_depth_format;
				desc.usage = (desc.usage & ~reshade::api::resource_usage::render_target) | reshade::api::resource_usage::depth_stencil;
			}
		}
		break;
	default:
		assert(false); // Not implemented
		break;
	}

	return desc;
}

bool reshade::opengl::device_impl::create_resource_view(api::resource resource, api::resource_usage, const api::resource_view_desc &desc, api::resource_view *out_view)
{
	*out_view = { 0 };

	if (resource == 0)
		return false;

	const GLenum resource_target = resource.handle >> 40;
	const GLenum resource_object = resource.handle & 0xFFFFFFFF;
	if (resource_target == GL_FRAMEBUFFER_DEFAULT && _default_fbo_desc.texture.depth_or_layers == 2 && desc.texture.layers == 1)
	{
		*out_view = make_resource_view_handle(resource_target, desc.texture.first_layer == 0 ? GL_BACK_LEFT : GL_BACK_RIGHT);
		return true;
	}
	else if (resource_target == GL_FRAMEBUFFER_DEFAULT || resource_target == GL_RENDERBUFFER)
	{
		*out_view = make_resource_view_handle(resource_target, resource_object);
		return true;
	}

	GLenum target = GL_NONE;
	switch (desc.type)
	{
	case api::resource_view_type::buffer:
		assert(resource_target == GL_BUFFER);
		target = GL_TEXTURE_BUFFER;
		break;
	case api::resource_view_type::texture_1d:
		target = GL_TEXTURE_1D;
		break;
	case api::resource_view_type::texture_1d_array:
		target = GL_TEXTURE_1D_ARRAY;
		break;
	case api::resource_view_type::texture_2d:
		target = GL_TEXTURE_2D;
		break;
	case api::resource_view_type::texture_2d_array:
		target = GL_TEXTURE_2D_ARRAY;
		break;
	case api::resource_view_type::texture_2d_multisample:
		target = GL_TEXTURE_2D_MULTISAMPLE;
		break;
	case api::resource_view_type::texture_2d_multisample_array:
		target = GL_TEXTURE_2D_MULTISAMPLE_ARRAY;
		break;
	case api::resource_view_type::texture_3d:
		target = GL_TEXTURE_3D;
		break;
	case api::resource_view_type::texture_cube:
		target = GL_TEXTURE_CUBE_MAP;
		break;
	case api::resource_view_type::texture_cube_array:
		target = GL_TEXTURE_CUBE_MAP_ARRAY;
		break;
	default:
		return false;
	}

	GLint texture_swizzle[4] = { GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA };

	const GLenum internal_format = convert_format(desc.format, texture_swizzle);
	if (internal_format == GL_NONE)
		return false;

	if (target == resource_target &&
		desc.texture.first_level == 0 && desc.texture.first_layer == 0 &&
		desc.format == get_resource_format(resource_target, resource_object))
	{
		assert(target != GL_TEXTURE_BUFFER);

		// No need to create a view, so use resource directly, but set a bit so to not destroy it twice via 'destroy_resource_view'
		*out_view = make_resource_view_handle(target, resource_object);
		return true;
	}
	else if (resource_target == GL_TEXTURE_CUBE_MAP && target == GL_TEXTURE_2D && desc.texture.first_level == 0 && desc.texture.layers == 1)
	{
		// Cube map face is handled via special target
		*out_view = make_resource_view_handle(GL_TEXTURE_CUBE_MAP_POSITIVE_X + desc.texture.first_layer, resource_object);
		return true;
	}

	GLuint object = 0;
	GLuint prev_binding = 0;
	gl.GetIntegerv(get_binding_for_target(target), reinterpret_cast<GLint *>(&prev_binding));

	// Clear any errors that may still be on the stack
	while (gl.GetError() != GL_NO_ERROR)
		continue;
	GLenum status = GL_NO_ERROR;

	gl.GenTextures(1, &object);

	if (desc.type == reshade::api::resource_view_type::buffer)
	{
		gl.BindTexture(target, object);

		if (desc.buffer.offset == 0 && desc.buffer.size == UINT64_MAX)
		{
			gl.TexBuffer(target, internal_format, resource_object);
		}
		else
		{
			uint64_t size = desc.buffer.size;
			if (UINT64_MAX == size)
				size = get_buffer_size(resource_object) - desc.buffer.offset;

			assert(desc.buffer.offset <= static_cast<uint64_t>(std::numeric_limits<GLintptr>::max()));
			assert(size <= static_cast<uint64_t>(std::numeric_limits<GLsizeiptr>::max()));
			gl.TexBufferRange(target, internal_format, resource_object, static_cast<GLintptr>(desc.buffer.offset), static_cast<GLsizeiptr>(size));
		}
	}
	else
	{
		// Number of levels and layers are clamped to those of the original texture (except for non-array textures where the number of layers has to be one)
		GLuint layers = 1u;
		if (desc.type == api::resource_view_type::texture_1d_array ||
			desc.type == api::resource_view_type::texture_2d_array ||
			desc.type == api::resource_view_type::texture_2d_multisample_array ||
			desc.type == api::resource_view_type::texture_cube ||
			desc.type == api::resource_view_type::texture_cube_array)
			layers = desc.texture.layers;

		gl.TextureView(object, target, resource_object, internal_format, desc.texture.first_level, desc.texture.levels, desc.texture.first_layer, layers);

		gl.BindTexture(target, object);
		gl.TexParameteriv(target, GL_TEXTURE_SWIZZLE_RGBA, texture_swizzle);
	}

	status = gl.GetError();

	gl.BindTexture(target, prev_binding);

	if (status != GL_NO_ERROR)
	{
		gl.DeleteTextures(1, &object);
		return false;
	}

	register_resource_view(target, object, resource);

	*out_view = make_resource_view_handle(target, object, true);
	return true;
}
void reshade::opengl::device_impl::destroy_resource_view(api::resource_view view)
{
	// Check if this is a standalone object (see 'make_resource_view_handle')
	if (((view.handle >> 32) & 0x1) != 0)
	{
		destroy_resource({ view.handle });

		unregister_resource_view(view.handle & 0xFFFFFFFF);
	}

	// Force all framebuffers to be destroyed, to ensure they are recreated even if a resource view handle is reused
	// This is necessary since framebuffers include dimension information, so 'glBlitFramebuffer' etc. will clip the image if an outdated one is used
	_fbo_lookup_version++;
}

uint64_t reshade::opengl::device_impl::get_buffer_size(GLuint object) const
{
	if (gl.VERSION_4_5)
	{
#ifndef _WIN64
		GLint max_size = 0;
		gl.GetNamedBufferParameteriv(object, GL_BUFFER_SIZE, &max_size);
#else
		GLint64 max_size = 0;
		gl.GetNamedBufferParameteri64v(object, GL_BUFFER_SIZE, &max_size);
#endif
		return max_size;
	}
	else
	{
		GLuint prev_binding = 0;
		gl.GetIntegerv(GL_COPY_WRITE_BUFFER_BINDING, reinterpret_cast<GLint *>(&prev_binding));
		if (object != prev_binding)
			gl.BindBuffer(GL_COPY_WRITE_BUFFER, object);

#ifndef _WIN64
		GLint max_size = 0;
		gl.GetBufferParameteriv(GL_COPY_WRITE_BUFFER, GL_BUFFER_SIZE, &max_size);
#else
		GLint64 max_size = 0;
		gl.GetBufferParameteri64v(GL_COPY_WRITE_BUFFER, GL_BUFFER_SIZE, &max_size);
#endif

		// The 'GL_COPY_WRITE_BUFFER' target does not affect other OpenGL state, so should be fine to leave it bound

		return max_size;
	}
}
reshade::api::format reshade::opengl::device_impl::get_resource_format(GLenum target, GLuint object) const
{
	GLint internal_format = GL_NONE;
	GLint swizzle_mask[4] = { GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA };

	switch (target)
	{
	case GL_TEXTURE_BUFFER:
	case GL_TEXTURE_1D:
	case GL_TEXTURE_1D_ARRAY:
	case GL_TEXTURE_2D:
	case GL_TEXTURE_2D_ARRAY:
	case GL_TEXTURE_2D_MULTISAMPLE:
	case GL_TEXTURE_2D_MULTISAMPLE_ARRAY:
	case GL_TEXTURE_3D:
	case GL_TEXTURE_CUBE_MAP:
	case GL_TEXTURE_CUBE_MAP_ARRAY:
	case GL_TEXTURE_RECTANGLE:
	case GL_TEXTURE_CUBE_MAP_POSITIVE_X:
	case GL_TEXTURE_CUBE_MAP_NEGATIVE_X:
	case GL_TEXTURE_CUBE_MAP_POSITIVE_Y:
	case GL_TEXTURE_CUBE_MAP_NEGATIVE_Y:
	case GL_TEXTURE_CUBE_MAP_POSITIVE_Z:
	case GL_TEXTURE_CUBE_MAP_NEGATIVE_Z:
		if (gl.VERSION_4_5)
		{
			gl.GetTextureLevelParameteriv(object, 0, GL_TEXTURE_INTERNAL_FORMAT, &internal_format);
			if (target != GL_TEXTURE_BUFFER)
				gl.GetTextureParameteriv(object, GL_TEXTURE_SWIZZLE_RGBA, swizzle_mask);
		}
		else
		{
			GLuint prev_binding = 0;
			gl.GetIntegerv(get_binding_for_target(target), reinterpret_cast<GLint *>(&prev_binding));
			if (object != prev_binding)
				gl.BindTexture(target, object);

			GLenum level_target = target;
			if (target == GL_TEXTURE_CUBE_MAP)
				level_target = GL_TEXTURE_CUBE_MAP_POSITIVE_X;

			gl.GetTexLevelParameteriv(level_target, 0, GL_TEXTURE_INTERNAL_FORMAT, &internal_format);
			if (target != GL_TEXTURE_BUFFER)
				gl.GetTexParameteriv(target, GL_TEXTURE_SWIZZLE_RGBA, swizzle_mask);

			if (object != prev_binding)
				gl.BindTexture(target, prev_binding);
		}
		break;
	case GL_RENDERBUFFER:
		if (gl.VERSION_4_5)
		{
			gl.GetNamedRenderbufferParameteriv(object, GL_RENDERBUFFER_INTERNAL_FORMAT, &internal_format);
		}
		else
		{
			GLuint prev_binding = 0;
			gl.GetIntegerv(GL_RENDERBUFFER_BINDING, reinterpret_cast<GLint *>(&prev_binding));
			if (object != prev_binding)
				gl.BindRenderbuffer(GL_RENDERBUFFER, object);

			gl.GetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_INTERNAL_FORMAT, &internal_format);

			if (object != prev_binding)
				gl.BindRenderbuffer(GL_RENDERBUFFER, prev_binding);
		}
		break;
	case GL_FRAMEBUFFER_DEFAULT:
		return (object == GL_DEPTH_STENCIL_ATTACHMENT || object == GL_DEPTH_ATTACHMENT || object == GL_STENCIL_ATTACHMENT) ? _default_depth_format : _default_fbo_desc.texture.format;
	default:
		assert(false);
		return api::format::unknown;
	}

	return convert_format(internal_format, swizzle_mask);
}

void reshade::opengl::device_impl::register_resource_view(GLenum target, GLuint object, api::resource resource)
{
	if (target == GL_TEXTURE_BUFFER)
		return;

	_texture_view_lookup[object] = resource;
}
void reshade::opengl::device_impl::unregister_resource_view(GLuint object)
{
	_texture_view_lookup.erase(object);
}

reshade::api::resource reshade::opengl::device_impl::get_resource_from_view(api::resource_view view) const
{
	assert(view != 0);

	const GLenum target = view.handle >> 40;
	const GLuint object = view.handle & 0xFFFFFFFF;

	if (target >= GL_TEXTURE_CUBE_MAP_POSITIVE_X && target <= GL_TEXTURE_CUBE_MAP_NEGATIVE_Z)
		return make_resource_handle(GL_TEXTURE_CUBE_MAP, object);

	if (target != GL_TEXTURE_BUFFER)
	{
		if (const auto it = _texture_view_lookup.find(object);
			it != _texture_view_lookup.end())
			return it->second;

		return make_resource_handle(target, object);
	}
	else
	{
		GLint binding = 0;

		if (gl.VERSION_4_5)
		{
			gl.GetTextureLevelParameteriv(object, 0, GL_TEXTURE_BUFFER_DATA_STORE_BINDING, &binding);
		}
		else
		{
			GLuint prev_binding = 0;
			gl.GetIntegerv(get_binding_for_target(target), reinterpret_cast<GLint *>(&prev_binding));
			if (object != prev_binding)
				gl.BindTexture(target, object);

			gl.GetTexLevelParameteriv(target, 0, GL_TEXTURE_BUFFER_DATA_STORE_BINDING, &binding);

			if (object != prev_binding)
				gl.BindTexture(target, prev_binding);
		}

		return make_resource_handle(GL_BUFFER, binding);
	}
}
reshade::api::resource_view_desc reshade::opengl::device_impl::get_resource_view_desc(api::resource_view view) const
{
	assert(view != 0);

	const GLenum target = view.handle >> 40;
	const GLuint object = view.handle & 0xFFFFFFFF;

	if (target >= GL_TEXTURE_CUBE_MAP_POSITIVE_X && target <= GL_TEXTURE_CUBE_MAP_NEGATIVE_Z)
		return api::resource_view_desc(get_resource_format(target, object), 0, UINT32_MAX, target - GL_TEXTURE_CUBE_MAP_POSITIVE_X, 1);
	if (((view.handle >> 32) & 0x1) == 0)
		return api::resource_view_desc(get_resource_format(target, object), 0, UINT32_MAX, 0, UINT32_MAX);

	if (target != GL_TEXTURE_BUFFER)
	{
		GLint min_level = 0, min_layer = 0, num_levels = 0, num_layers = 0, internal_format = GL_NONE;

		if (gl.VERSION_4_5)
		{
			gl.GetTextureParameteriv(object, GL_TEXTURE_VIEW_MIN_LEVEL, &min_level);
			gl.GetTextureParameteriv(object, GL_TEXTURE_VIEW_MIN_LAYER, &min_layer);
			gl.GetTextureParameteriv(object, GL_TEXTURE_VIEW_NUM_LEVELS, &num_levels);
			gl.GetTextureParameteriv(object, GL_TEXTURE_VIEW_NUM_LAYERS, &num_layers);
			gl.GetTextureLevelParameteriv(object, 0, GL_TEXTURE_INTERNAL_FORMAT, &internal_format);
		}
		else
		{
			GLuint prev_binding = 0;
			gl.GetIntegerv(get_binding_for_target(target), reinterpret_cast<GLint *>(&prev_binding));
			if (object != prev_binding)
				gl.BindTexture(target, object);

			gl.GetTexParameteriv(target, GL_TEXTURE_VIEW_MIN_LEVEL, &min_level);
			gl.GetTexParameteriv(target, GL_TEXTURE_VIEW_MIN_LAYER, &min_layer);
			gl.GetTexParameteriv(target, GL_TEXTURE_VIEW_NUM_LEVELS, &num_levels);
			gl.GetTexParameteriv(target, GL_TEXTURE_VIEW_NUM_LAYERS, &num_layers);
			gl.GetTexLevelParameteriv(target, 0, GL_TEXTURE_INTERNAL_FORMAT, &internal_format);

			if (object != prev_binding)
				gl.BindTexture(target, prev_binding);
		}

		return convert_resource_view_desc(target, internal_format, min_level, num_levels, min_layer, num_layers);
	}
	else
	{
		GLint offset = 0, size = 0, internal_format = GL_NONE;

		if (gl.VERSION_4_5)
		{
			gl.GetTextureLevelParameteriv(object, 0, GL_TEXTURE_BUFFER_OFFSET, &offset);
			gl.GetTextureLevelParameteriv(object, 0, GL_TEXTURE_BUFFER_SIZE, &size);
			gl.GetTextureLevelParameteriv(object, 0, GL_TEXTURE_INTERNAL_FORMAT, &internal_format);
		}
		else
		{
			GLuint prev_binding = 0;
			gl.GetIntegerv(get_binding_for_target(target), reinterpret_cast<GLint *>(&prev_binding));
			if (object != prev_binding)
				gl.BindTexture(target, object);

			gl.GetTexLevelParameteriv(target, 0, GL_TEXTURE_BUFFER_OFFSET, &offset);
			gl.GetTexLevelParameteriv(target, 0, GL_TEXTURE_BUFFER_SIZE, &size);
			gl.GetTexLevelParameteriv(target, 0, GL_TEXTURE_INTERNAL_FORMAT, &internal_format);

			if (object != prev_binding)
				gl.BindTexture(target, prev_binding);
		}

		return convert_resource_view_desc(target, internal_format, offset, size);
	}
}

reshade::api::resource_view reshade::opengl::device_impl::get_framebuffer_attachment(GLuint fbo, GLenum type, uint32_t index) const
{
	// Zero is valid too, in which case the default frame buffer is referenced, instead of a FBO
	if (fbo == 0)
	{
		if (index == 0)
		{
			if (type == GL_COLOR || type == GL_COLOR_BUFFER_BIT || type == GL_READ_BUFFER || type == GL_DRAW_BUFFER)
				return make_resource_view_handle(GL_FRAMEBUFFER_DEFAULT, GL_BACK);

			if (_default_depth_format != api::format::unknown)
				return make_resource_view_handle(GL_FRAMEBUFFER_DEFAULT, GL_DEPTH_STENCIL_ATTACHMENT);
		}

		return { 0 };
	}

	GLuint prev_binding = 0;
	GLenum attachment = type;
	switch (type)
	{
	case GL_READ_BUFFER:
	case GL_DRAW_BUFFER:
	case GL_COLOR:
	case GL_COLOR_BUFFER_BIT:
		gl.GetIntegerv(type == GL_READ_BUFFER ? GL_READ_FRAMEBUFFER_BINDING : GL_DRAW_FRAMEBUFFER_BINDING, reinterpret_cast<GLint *>(&prev_binding));
		if (fbo != prev_binding)
			gl.BindFramebuffer(type == GL_READ_BUFFER ? GL_READ_FRAMEBUFFER : GL_DRAW_FRAMEBUFFER, fbo);
		gl.GetIntegerv(type == GL_READ_BUFFER ? GL_READ_BUFFER : GL_DRAW_BUFFER0 + index, reinterpret_cast<GLint *>(&attachment));
		if (fbo != prev_binding)
			gl.BindFramebuffer(type == GL_READ_BUFFER ? GL_READ_FRAMEBUFFER : GL_DRAW_FRAMEBUFFER, prev_binding);
		[[fallthrough]];
	default:
		if (attachment < GL_COLOR_ATTACHMENT0 || attachment > GL_COLOR_ATTACHMENT31)
			return { 0 };
		break;
	case GL_DEPTH:
	case GL_DEPTH_BUFFER_BIT:
		attachment = GL_DEPTH_ATTACHMENT;
		break;
	case GL_STENCIL:
	case GL_STENCIL_BUFFER_BIT:
		attachment = GL_STENCIL_ATTACHMENT;
		break;
	case GL_DEPTH_STENCIL:
	case GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT:
		// Only return the depth attachment in case there are different depth and stencil attachments, since calling 'glGetNamedFramebufferAttachmentParameteriv' with 'GL_DEPTH_STENCIL_ATTACHMENT' would fail in that case
		attachment = GL_DEPTH_ATTACHMENT;
		break;
	}

	GLenum target = GL_NONE, object = 0;
	if (gl.VERSION_4_5 || gl.ARB_direct_state_access)
	{
		gl.GetNamedFramebufferAttachmentParameteriv(fbo, attachment, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, reinterpret_cast<GLint *>(&target));

		// Check if FBO does have this attachment
		if (target != GL_NONE)
		{
			gl.GetNamedFramebufferAttachmentParameteriv(fbo, attachment, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, reinterpret_cast<GLint *>(&object));

			// Get actual texture target from the texture object
			if (target == GL_TEXTURE)
			{
				gl.GetTextureParameteriv(object, GL_TEXTURE_TARGET, reinterpret_cast<GLint *>(&target));
				if (target == GL_TEXTURE)
				{
					// Object does not have a texture target and is therefore likely no longer valid
					assert(!gl.IsTexture(object));
					return { 0 };
				}

				// Layered attachments are only valid for texture target types
				GLint layered = GL_FALSE;
				gl.GetNamedFramebufferAttachmentParameteriv(fbo, attachment, GL_FRAMEBUFFER_ATTACHMENT_LAYERED, &layered);

				if (target == GL_TEXTURE_CUBE_MAP && !layered)
				{
					gl.GetNamedFramebufferAttachmentParameteriv(fbo, attachment, GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_CUBE_MAP_FACE, reinterpret_cast<GLint *>(&target));
					assert(target >= GL_TEXTURE_CUBE_MAP_POSITIVE_X && target <= GL_TEXTURE_CUBE_MAP_NEGATIVE_Z);
				}
			}
		}
	}
	else
	{
		gl.GetIntegerv(GL_READ_FRAMEBUFFER_BINDING, reinterpret_cast<GLint *>(&prev_binding));
		// Must not bind framebuffer again if this was called from 'glBindFramebuffer' hook, or else black screen occurs in Jak Project for some reason
		if (fbo != prev_binding)
			gl.BindFramebuffer(GL_READ_FRAMEBUFFER, fbo);

		gl.GetFramebufferAttachmentParameteriv(GL_READ_FRAMEBUFFER, attachment, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, reinterpret_cast<GLint *>(&target));

		if (target != GL_NONE)
		{
			gl.GetFramebufferAttachmentParameteriv(GL_READ_FRAMEBUFFER, attachment, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, reinterpret_cast<GLint *>(&object));

			if (target == GL_TEXTURE)
			{
				// Assume this is a 2D texture attachment since it cannot be queried
				target = GL_TEXTURE_2D;
			}
		}

		if (fbo != prev_binding)
			gl.BindFramebuffer(GL_READ_FRAMEBUFFER, prev_binding);
	}

	if (target != GL_NONE)
		// TODO: Create view based on 'GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL' and 'GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LAYER'
		return make_resource_view_handle(target, object);
	else if (type == GL_DEPTH_STENCIL || type == (GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT))
		// Try and check the stencil attachment if there is no depth attachment
		return get_framebuffer_attachment(fbo, GL_STENCIL, index);
	else
		return { 0 };
}

bool reshade::opengl::device_impl::map_buffer_region(api::resource resource, uint64_t offset, uint64_t size, api::map_access access, void **out_data)
{
	if (out_data == nullptr)
		return false;

	assert(resource != 0 && (resource.handle >> 40) == GL_BUFFER);

	const GLuint object = resource.handle & 0xFFFFFFFF;

	assert(offset <= static_cast<uint64_t>(std::numeric_limits<GLintptr>::max()) && (size == UINT64_MAX || size <= static_cast<uint64_t>(std::numeric_limits<GLsizeiptr>::max())));

	if (UINT64_MAX == size)
		size = get_buffer_size(object) - offset;

	if (gl.VERSION_4_5)
	{
		*out_data = gl.MapNamedBufferRange(object, static_cast<GLintptr>(offset), static_cast<GLsizeiptr>(size), convert_access_flags(access));
	}
	else
	{
		GLuint prev_binding = 0;
		gl.GetIntegerv(GL_COPY_WRITE_BUFFER_BINDING, reinterpret_cast<GLint *>(&prev_binding));
		if (object != prev_binding)
			gl.BindBuffer(GL_COPY_WRITE_BUFFER, object);

		*out_data = gl.MapBufferRange(GL_COPY_WRITE_BUFFER, static_cast<GLintptr>(offset), static_cast<GLsizeiptr>(size), convert_access_flags(access));

		// The 'GL_COPY_WRITE_BUFFER' target does not affect other OpenGL state, so should be fine to leave it bound
	}

	return *out_data != nullptr;
}
void reshade::opengl::device_impl::unmap_buffer_region(api::resource resource)
{
	assert(resource != 0 && (resource.handle >> 40) == GL_BUFFER);

	const GLuint object = resource.handle & 0xFFFFFFFF;

	if (gl.VERSION_4_5)
	{
		gl.UnmapNamedBuffer(object);
	}
	else
	{
		GLuint prev_binding = 0;
		gl.GetIntegerv(GL_COPY_WRITE_BUFFER_BINDING, reinterpret_cast<GLint *>(&prev_binding));
		if (object != prev_binding)
			gl.BindBuffer(GL_COPY_WRITE_BUFFER, object);

		gl.UnmapBuffer(GL_COPY_WRITE_BUFFER);

		// The 'GL_COPY_WRITE_BUFFER' target does not affect other OpenGL state, so should be fine to leave it bound
	}
}
bool reshade::opengl::device_impl::map_texture_region(api::resource resource, uint32_t subresource, const api::subresource_box *box, api::map_access access, api::subresource_data *out_data)
{
	if (out_data == nullptr)
		return false;

	out_data->data = nullptr;
	out_data->row_pitch = 0;
	out_data->slice_pitch = 0;

	assert(resource != 0);

	size_t hash = 0;
	hash_combine(hash, resource.handle);
	hash_combine(hash, subresource);

	if (const auto it = _map_lookup.find(hash);
		it != _map_lookup.end())
		return false; // Cannot map a subresource that is already mapped

	const api::resource_desc desc = get_resource_desc(resource);

	const GLuint level = subresource % desc.texture.levels;
	const GLuint layer = subresource / desc.texture.levels;

	GLuint xoffset, yoffset, zoffset, width, height, depth;
	if (box != nullptr)
	{
		xoffset = box->left;
		yoffset = box->top;
		zoffset = box->front;
		width   = box->width();
		height  = box->height();
		depth   = box->depth();
	}
	else
	{
		xoffset = yoffset = zoffset = 0;
		width   = std::max(1u, desc.texture.width >> level);
		height  = std::max(1u, desc.texture.height >> level);
		depth   = (desc.type == api::resource_type::texture_3d ? std::max(1u, static_cast<uint32_t>(desc.texture.depth_or_layers) >> level) : 1u);
	}

	const auto row_pitch = api::format_row_pitch(desc.texture.format, width);
	const auto slice_pitch = api::format_slice_pitch(desc.texture.format, row_pitch, height);
	const auto total_image_size = depth * static_cast<size_t>(slice_pitch);

	uint8_t *const pixels = new uint8_t[total_image_size];

	out_data->data = pixels;
	out_data->row_pitch = row_pitch;
	out_data->slice_pitch = slice_pitch;

	_map_lookup.emplace(hash, map_info {
		*out_data, {
			xoffset,
			yoffset,
			zoffset,
			xoffset + width,
			yoffset + height,
			zoffset + depth
		}, access });

	if (access == api::map_access::write_only || access == api::map_access::write_discard)
		return true;

	const GLenum target = resource.handle >> 40;
	const GLuint object = resource.handle & 0xFFFFFFFF;

	// Get current state
	GLint prev_pack_lsb = GL_FALSE;
	GLint prev_pack_swap = GL_FALSE;
	GLint prev_pack_alignment = 0;
	GLint prev_pack_row_length = 0;
	GLint prev_pack_image_height = 0;
	GLint prev_pack_skip_rows = 0;
	GLint prev_pack_skip_pixels = 0;
	GLint prev_pack_skip_images = 0;
	gl.GetIntegerv(GL_PACK_LSB_FIRST, &prev_pack_lsb);
	gl.GetIntegerv(GL_PACK_SWAP_BYTES, &prev_pack_swap);
	gl.GetIntegerv(GL_PACK_ALIGNMENT, &prev_pack_alignment);
	gl.GetIntegerv(GL_PACK_ROW_LENGTH, &prev_pack_row_length);
	gl.GetIntegerv(GL_PACK_IMAGE_HEIGHT, &prev_pack_image_height);
	gl.GetIntegerv(GL_PACK_SKIP_ROWS, &prev_pack_skip_rows);
	gl.GetIntegerv(GL_PACK_SKIP_PIXELS, &prev_pack_skip_pixels);
	gl.GetIntegerv(GL_PACK_SKIP_IMAGES, &prev_pack_skip_images);

	GLuint prev_pack_binding = 0;
	gl.GetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, reinterpret_cast<GLint *>(&prev_pack_binding));

	GLuint prev_binding = 0;
	gl.GetIntegerv(get_binding_for_target(target), reinterpret_cast<GLint *>(&prev_binding));

	// Unset any existing pack buffer so pointer is not interpreted as an offset
	if (prev_pack_binding != 0)
		gl.BindBuffer(GL_PIXEL_PACK_BUFFER, 0);

	// Clear pixel storage modes to defaults (texture downloads can break otherwise)
	gl.PixelStorei(GL_PACK_SWAP_BYTES, GL_FALSE);
	gl.PixelStorei(GL_PACK_LSB_FIRST, GL_FALSE);
	gl.PixelStorei(GL_PACK_ALIGNMENT, 1);
	gl.PixelStorei(GL_PACK_ROW_LENGTH, 0);
	gl.PixelStorei(GL_PACK_IMAGE_HEIGHT, 0);
	gl.PixelStorei(GL_PACK_SKIP_ROWS, 0);
	gl.PixelStorei(GL_PACK_SKIP_PIXELS, 0);
	gl.PixelStorei(GL_PACK_SKIP_IMAGES, 0);

	// Bind and download texture data
	if (object != prev_binding)
		gl.BindTexture(target, object);

	GLenum type, format = convert_upload_format(desc.texture.format, type);

	assert(total_image_size <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()));

	// 'glGetTexImage' always downloads all layers of array textures, so a single layer (or any sub-region) can only be downloaded via 'glGetTextureSubImage'
	const bool is_array_target = (target == GL_TEXTURE_1D_ARRAY || target == GL_TEXTURE_2D_ARRAY || target == GL_TEXTURE_CUBE_MAP_ARRAY);

	if (box == nullptr && !is_array_target)
	{
		// Cube map faces have to be downloaded individually via their face target
		GLenum level_target = target;
		if (target == GL_TEXTURE_CUBE_MAP)
			level_target = GL_TEXTURE_CUBE_MAP_POSITIVE_X + (layer % 6);
		else
			assert(layer == 0);

		if (type != GL_COMPRESSED_TEXTURE_FORMATS)
			gl.GetTexImage(level_target, level, format, type, pixels);
		else
			gl.GetCompressedTexImage(level_target, level, pixels);
	}
	else if (gl.VERSION_4_5)
	{
		// 'glGetTextureSubImage' addresses array layers (and cube map faces) via the y or z offset
		switch (target)
		{
		case GL_TEXTURE_1D_ARRAY:
			yoffset += layer;
			break;
		case GL_TEXTURE_2D_ARRAY:
		case GL_TEXTURE_CUBE_MAP:
		case GL_TEXTURE_CUBE_MAP_ARRAY:
			zoffset += layer;
			break;
		}

		if (type != GL_COMPRESSED_TEXTURE_FORMATS)
			gl.GetTextureSubImage(object, level, xoffset, yoffset, zoffset, width, height, depth, format, type, static_cast<GLsizei>(total_image_size), pixels);
		else
			gl.GetCompressedTextureSubImage(object, level, xoffset, yoffset, zoffset, width, height, depth, static_cast<GLsizei>(total_image_size), pixels);
	}

	// Restore previous state from application
	if (object != prev_binding)
		gl.BindTexture(target, prev_binding);

	if (prev_pack_binding != 0)
		gl.BindBuffer(GL_PIXEL_PACK_BUFFER, prev_pack_binding);

	gl.PixelStorei(GL_PACK_LSB_FIRST, prev_pack_lsb);
	gl.PixelStorei(GL_PACK_SWAP_BYTES, prev_pack_swap);
	gl.PixelStorei(GL_PACK_ALIGNMENT, prev_pack_alignment);
	gl.PixelStorei(GL_PACK_ROW_LENGTH, prev_pack_row_length);
	gl.PixelStorei(GL_PACK_IMAGE_HEIGHT, prev_pack_image_height);
	gl.PixelStorei(GL_PACK_SKIP_ROWS, prev_pack_skip_rows);
	gl.PixelStorei(GL_PACK_SKIP_PIXELS, prev_pack_skip_pixels);
	gl.PixelStorei(GL_PACK_SKIP_IMAGES, prev_pack_skip_images);

	return true;
}
void reshade::opengl::device_impl::unmap_texture_region(api::resource resource, uint32_t subresource)
{
	assert(resource != 0);

	size_t hash = 0;
	hash_combine(hash, resource.handle);
	hash_combine(hash, subresource);

	if (const auto it = _map_lookup.find(hash);
		it != _map_lookup.end())
	{
		if (it->second.access != api::map_access::read_only)
			update_texture_region(it->second.data, resource, subresource, &it->second.box);

		delete[] static_cast<uint8_t *>(it->second.data.data);

		_map_lookup.erase(it);
	}
	else
	{
		assert(false);
	}
}

void reshade::opengl::device_impl::update_buffer_region(const void *data, api::resource dest, uint64_t dest_offset, uint64_t size)
{
	assert(dest != 0 && (dest.handle >> 40) == GL_BUFFER);
	assert(dest_offset <= static_cast<uint64_t>(std::numeric_limits<GLintptr>::max()) && (size == UINT64_MAX || size <= static_cast<uint64_t>(std::numeric_limits<GLsizeiptr>::max())));

	if (data == nullptr)
		return;

	const GLuint object = dest.handle & 0xFFFFFFFF;

	if (UINT64_MAX == size)
		size = get_buffer_size(object) - dest_offset;

	if (gl.VERSION_4_5)
	{
		gl.NamedBufferSubData(object, static_cast<GLintptr>(dest_offset), static_cast<GLsizeiptr>(size), data);
	}
	else
	{
		GLuint prev_binding = 0;
		gl.GetIntegerv(GL_COPY_WRITE_BUFFER_BINDING, reinterpret_cast<GLint *>(&prev_binding));
		if (object != prev_binding)
			gl.BindBuffer(GL_COPY_WRITE_BUFFER, object);

		gl.BufferSubData(GL_COPY_WRITE_BUFFER, static_cast<GLintptr>(dest_offset), static_cast<GLsizeiptr>(size), data);

		// The 'GL_COPY_WRITE_BUFFER' target does not affect other OpenGL state, so should be fine to leave it bound
	}
}
void reshade::opengl::device_impl::update_texture_region(const api::subresource_data &data, api::resource dst, uint32_t dst_subresource, const api::subresource_box *dst_box)
{
	assert(dst != 0);

	if (data.data == nullptr)
		return;

	const GLenum target = dst.handle >> 40;
	const GLuint object = dst.handle & 0xFFFFFFFF;

	// Get current state
	GLint prev_unpack_lsb = GL_FALSE;
	GLint prev_unpack_swap = GL_FALSE;
	GLint prev_unpack_alignment = 0;
	GLint prev_unpack_row_length = 0;
	GLint prev_unpack_slice_height = 0;
	GLint prev_unpack_skip_pixels = 0;
	GLint prev_unpack_skip_rows = 0;
	GLint prev_unpack_skip_slices = 0;
	gl.GetIntegerv(GL_UNPACK_LSB_FIRST, &prev_unpack_lsb);
	gl.GetIntegerv(GL_UNPACK_SWAP_BYTES, &prev_unpack_swap);
	gl.GetIntegerv(GL_UNPACK_ALIGNMENT, &prev_unpack_alignment);
	gl.GetIntegerv(GL_UNPACK_ROW_LENGTH, &prev_unpack_row_length);
	gl.GetIntegerv(GL_UNPACK_IMAGE_HEIGHT, &prev_unpack_slice_height);
	gl.GetIntegerv(GL_UNPACK_SKIP_PIXELS, &prev_unpack_skip_pixels);
	gl.GetIntegerv(GL_UNPACK_SKIP_ROWS, &prev_unpack_skip_rows);
	gl.GetIntegerv(GL_UNPACK_SKIP_IMAGES, &prev_unpack_skip_slices);

	GLuint prev_unpack_binding = 0;
	gl.GetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, reinterpret_cast<GLint *>(&prev_unpack_binding));

	GLuint prev_binding = 0;
	gl.GetIntegerv(get_binding_for_target(target), reinterpret_cast<GLint *>(&prev_binding));

	// Unset any existing unpack buffer so pointer is not interpreted as an offset
	if (prev_unpack_binding != 0)
		gl.BindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);

	// Clear pixel storage modes to defaults (texture uploads can break otherwise)
	gl.PixelStorei(GL_UNPACK_LSB_FIRST, GL_FALSE);
	gl.PixelStorei(GL_UNPACK_SWAP_BYTES, GL_FALSE);
	gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
	gl.PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
	gl.PixelStorei(GL_UNPACK_IMAGE_HEIGHT, 0);
	gl.PixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
	gl.PixelStorei(GL_UNPACK_SKIP_ROWS, 0);
	gl.PixelStorei(GL_UNPACK_SKIP_IMAGES, 0);

	// Bind and upload texture data
	if (object != prev_binding)
		gl.BindTexture(target, object);

	const api::resource_desc desc = get_resource_desc(dst);

	const GLuint level = dst_subresource % desc.texture.levels;
	const GLuint layer = dst_subresource / desc.texture.levels;

	GLuint xoffset, yoffset, zoffset, width, height, depth;
	if (dst_box != nullptr)
	{
		xoffset = dst_box->left;
		yoffset = dst_box->top;
		zoffset = dst_box->front;
		width   = dst_box->width();
		height  = dst_box->height();
		depth   = dst_box->depth();
	}
	else
	{
		xoffset = yoffset = zoffset = 0;
		width   = std::max(1u, desc.texture.width >> level);
		height  = std::max(1u, desc.texture.height >> level);
		depth   = (desc.type == api::resource_type::texture_3d ? std::max(1u, static_cast<uint32_t>(desc.texture.depth_or_layers) >> level) : 1u);
	}

	// Cube map faces have to be uploaded individually via their face target
	GLenum level_target = target;
	if (target == GL_TEXTURE_CUBE_MAP)
		level_target = GL_TEXTURE_CUBE_MAP_POSITIVE_X + layer + zoffset;

	GLenum type, format = convert_upload_format(desc.texture.format, type);

	const auto row_pitch = api::format_row_pitch(desc.texture.format, width);
	const auto slice_pitch = api::format_slice_pitch(desc.texture.format, row_pitch, height);
	const auto total_image_size = static_cast<size_t>(depth) * static_cast<size_t>(slice_pitch);

	const bool packed_data_layout =
		(row_pitch == data.row_pitch || height == 1) &&
		(slice_pitch == data.slice_pitch || depth == 1);

	assert(total_image_size <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()));

	std::vector<uint8_t> temp_pixels;
	const uint8_t *pixels = static_cast<const uint8_t *>(data.data);

	if (!packed_data_layout)
	{
		temp_pixels.resize(total_image_size);

		const size_t row_size = std::min(row_pitch, data.row_pitch);
		// Block compressed formats have a row of blocks, rather than a row of pixels
		const size_t num_rows = api::format_slice_pitch(desc.texture.format, 1, height);

		for (size_t z = 0; z < depth; ++z)
		{
			const auto dst_slice = temp_pixels.data() + z * slice_pitch;
			const auto src_slice = pixels + z * data.slice_pitch;

			for (size_t y = 0; y < num_rows; ++y)
			{
				std::memcpy(
					dst_slice + y * row_pitch,
					src_slice + y * data.row_pitch,
					row_size);
			}
		}

		pixels = temp_pixels.data();
	}

	switch (level_target)
	{
	case GL_TEXTURE_1D:
		if (type != GL_COMPRESSED_TEXTURE_FORMATS)
			gl.TexSubImage1D(level_target, level, xoffset, width, format, type, pixels);
		else
			gl.CompressedTexSubImage1D(level_target, level, xoffset, width, format, static_cast<GLsizei>(total_image_size), pixels);
		break;
	case GL_TEXTURE_1D_ARRAY:
		yoffset += layer;
		[[fallthrough]];
	case GL_TEXTURE_2D:
	case GL_TEXTURE_RECTANGLE:
	case GL_TEXTURE_CUBE_MAP_POSITIVE_X:
	case GL_TEXTURE_CUBE_MAP_NEGATIVE_X:
	case GL_TEXTURE_CUBE_MAP_POSITIVE_Y:
	case GL_TEXTURE_CUBE_MAP_NEGATIVE_Y:
	case GL_TEXTURE_CUBE_MAP_POSITIVE_Z:
	case GL_TEXTURE_CUBE_MAP_NEGATIVE_Z:
		// Upload multiple cube map faces one after another (depth is 1 for all other targets)
		for (GLuint z = 0; z < depth; ++z)
		{
			if (type != GL_COMPRESSED_TEXTURE_FORMATS)
				gl.TexSubImage2D(level_target + z, level, xoffset, yoffset, width, height, format, type, pixels + static_cast<size_t>(z) * slice_pitch);
			else
				gl.CompressedTexSubImage2D(level_target + z, level, xoffset, yoffset, width, height, format, static_cast<GLsizei>(slice_pitch), pixels + static_cast<size_t>(z) * slice_pitch);
		}
		break;
	case GL_TEXTURE_2D_ARRAY:
	case GL_TEXTURE_CUBE_MAP_ARRAY:
		zoffset += layer;
		[[fallthrough]];
	case GL_TEXTURE_3D:
		if (type != GL_COMPRESSED_TEXTURE_FORMATS)
			gl.TexSubImage3D(level_target, level, xoffset, yoffset, zoffset, width, height, depth, format, type, pixels);
		else
			gl.CompressedTexSubImage3D(level_target, level, xoffset, yoffset, zoffset, width, height, depth, format, static_cast<GLsizei>(total_image_size), pixels);
		break;
	}

	// Restore previous state from application
	if (object != prev_binding)
		gl.BindTexture(target, prev_binding);

	if (prev_unpack_binding != 0)
		gl.BindBuffer(GL_PIXEL_UNPACK_BUFFER, prev_unpack_binding);

	gl.PixelStorei(GL_UNPACK_LSB_FIRST, prev_unpack_lsb);
	gl.PixelStorei(GL_UNPACK_SWAP_BYTES, prev_unpack_swap);
	gl.PixelStorei(GL_UNPACK_ALIGNMENT, prev_unpack_alignment);
	gl.PixelStorei(GL_UNPACK_ROW_LENGTH, prev_unpack_row_length);
	gl.PixelStorei(GL_UNPACK_IMAGE_HEIGHT, prev_unpack_slice_height);
	gl.PixelStorei(GL_UNPACK_SKIP_PIXELS, prev_unpack_skip_pixels);
	gl.PixelStorei(GL_UNPACK_SKIP_ROWS, prev_unpack_skip_rows);
	gl.PixelStorei(GL_UNPACK_SKIP_IMAGES, prev_unpack_skip_slices);
}

bool reshade::opengl::device_impl::create_shader(GLenum type, const reshade::api::shader_desc &desc, GLuint &out_shader)
{
	if (desc.code_size > 5 && std::strncmp(static_cast<const char *>(desc.code), "!!ARB", 5) == 0)
	{
		// Not implemented
		return false;
	}

	out_shader = gl.CreateShader(type);

	if (desc.code_size > 4 && *static_cast<const uint32_t *>(desc.code) == 0x07230203) // Check for SPIR-V magic number
	{
		assert(desc.code_size <= static_cast<size_t>(std::numeric_limits<GLsizei>::max()));

		gl.ShaderBinary(1, &out_shader, GL_SHADER_BINARY_FORMAT_SPIR_V, desc.code, static_cast<GLsizei>(desc.code_size));
		gl.SpecializeShader(out_shader, desc.entry_point != nullptr ? desc.entry_point : "main", desc.spec_constants, desc.spec_constant_ids, desc.spec_constant_values);
	}
	else
	{
		assert(desc.entry_point == nullptr || std::strcmp(desc.entry_point, "main") == 0);

		if (desc.spec_constants != 0)
		{
			const std::string_view source_view(static_cast<const char *>(desc.code), desc.code_size);

			// Specialization constants in GLSL are 'SPEC_CONSTANT_<ID>' macros holding a 32-bit pattern, so define them right after the version directive (which has to come first)
			std::string spec_constants;
			for (uint32_t i = 0; i < desc.spec_constants; ++i)
				spec_constants += "#define SPEC_CONSTANT_" + std::to_string(desc.spec_constant_ids[i]) + ' ' + std::to_string(desc.spec_constant_values[i]) + "u\n";

			size_t version_len = 0;
			if (const size_t version_beg = source_view.find("#version");
				version_beg != std::string_view::npos && source_view.find_first_not_of(" \t\r\n") == version_beg)
			{
				const size_t version_end = source_view.find('\n', version_beg);
				version_len = (version_end != std::string_view::npos) ? version_end + 1 : source_view.size();
			}

			const char *const sources[3] = { source_view.data(), spec_constants.c_str(), source_view.data() + version_len };
			const GLint source_lengths[3] = { static_cast<GLint>(version_len), static_cast<GLint>(spec_constants.size()), static_cast<GLint>(source_view.size() - version_len) };

			gl.ShaderSource(out_shader, 3, sources, source_lengths);
		}
		else
		{
			const auto source = static_cast<const char *>(desc.code);
			const auto source_len = static_cast<GLint>(desc.code_size);

			gl.ShaderSource(out_shader, 1, &source, &source_len);
		}

		gl.CompileShader(out_shader);
	}

	GLint status = GL_FALSE;
	gl.GetShaderiv(out_shader, GL_COMPILE_STATUS, &status);

	if (GL_FALSE == status)
	{
		GLint log_size = 0;
		gl.GetShaderiv(out_shader, GL_INFO_LOG_LENGTH, &log_size);

		if (0 < log_size)
		{
			std::vector<char> log(log_size);
			gl.GetShaderInfoLog(out_shader, log_size, nullptr, log.data());

			reshade::log::message(reshade::log::level::error, "Failed to compile GLSL shader:\n%s", log.data());
		}

		return false;
	}

	return true;
}

bool reshade::opengl::device_impl::create_pipeline(api::pipeline_layout, uint32_t subobject_count, const api::pipeline_subobject *subobjects, api::pipeline *out_pipeline)
{
	std::vector<GLuint> shaders;
	api::pipeline_subobject input_layout_desc = {};
	api::blend_desc blend_desc = {};
	api::rasterizer_desc rasterizer_desc = {};
	api::depth_stencil_desc depth_stencil_desc = {};
	api::primitive_topology topology = api::primitive_topology::undefined;
	uint32_t sample_mask = UINT32_MAX;

	for (uint32_t i = 0; i < subobject_count; ++i)
	{
		if (subobjects[i].count == 0)
			continue;

		switch (subobjects[i].type)
		{
		case api::pipeline_subobject_type::vertex_shader:
			assert(subobjects[i].count == 1);
			if (static_cast<const api::shader_desc *>(subobjects[i].data)->code_size == 0)
				break;
			if (!create_shader(GL_VERTEX_SHADER, *static_cast<const api::shader_desc *>(subobjects[i].data), shaders.emplace_back()))
				goto exit_failure;
			break;
		case api::pipeline_subobject_type::hull_shader:
			assert(subobjects[i].count == 1);
			if (static_cast<const api::shader_desc *>(subobjects[i].data)->code_size == 0)
				break;
			if (!create_shader(GL_TESS_CONTROL_SHADER, *static_cast<const api::shader_desc *>(subobjects[i].data), shaders.emplace_back()))
				goto exit_failure;
			break;
		case api::pipeline_subobject_type::domain_shader:
			assert(subobjects[i].count == 1);
			if (static_cast<const api::shader_desc *>(subobjects[i].data)->code_size == 0)
				break;
			if (!create_shader(GL_TESS_EVALUATION_SHADER, *static_cast<const api::shader_desc *>(subobjects[i].data), shaders.emplace_back()))
				goto exit_failure;
			break;
		case api::pipeline_subobject_type::geometry_shader:
			assert(subobjects[i].count == 1);
			if (static_cast<const api::shader_desc *>(subobjects[i].data)->code_size == 0)
				break;
			if (!create_shader(GL_GEOMETRY_SHADER, *static_cast<const api::shader_desc *>(subobjects[i].data), shaders.emplace_back()))
				goto exit_failure;
			break;
		case api::pipeline_subobject_type::pixel_shader:
			assert(subobjects[i].count == 1);
			if (static_cast<const api::shader_desc *>(subobjects[i].data)->code_size == 0)
				break;
			if (!create_shader(GL_FRAGMENT_SHADER, *static_cast<const api::shader_desc *>(subobjects[i].data), shaders.emplace_back()))
				goto exit_failure;
			break;
		case api::pipeline_subobject_type::compute_shader:
			assert(subobjects[i].count == 1);
			if (static_cast<const api::shader_desc *>(subobjects[i].data)->code_size == 0)
				break;
			if (!create_shader(GL_COMPUTE_SHADER, *static_cast<const api::shader_desc *>(subobjects[i].data), shaders.emplace_back()))
				goto exit_failure;
			break;
		case api::pipeline_subobject_type::input_layout:
			input_layout_desc = subobjects[i];
			break;
		case api::pipeline_subobject_type::stream_output_state:
			assert(subobjects[i].count == 1);
			goto exit_failure; // Not implemented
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
			break;
		case api::pipeline_subobject_type::dynamic_pipeline_states:
			break; // Ignored
		case api::pipeline_subobject_type::max_vertex_count:
			assert(subobjects[i].count == 1);
			break; // Ignored
		default:
			assert(false);
			goto exit_failure;
		}
	}

	pipeline_impl *const impl = new pipeline_impl();

	if (!shaders.empty())
	{
		impl->program = gl.CreateProgram();

		for (const GLuint shader : shaders)
		{
			gl.AttachShader(impl->program, shader);
		}

		gl.LinkProgram(impl->program);

		for (const GLuint shader : shaders)
		{
			gl.DetachShader(impl->program, shader);
			gl.DeleteShader(shader);
		}

		shaders.clear();

		GLint status = GL_FALSE;
		gl.GetProgramiv(impl->program, GL_LINK_STATUS, &status);

		if (GL_FALSE == status)
		{
			GLint log_size = 0;
			gl.GetProgramiv(impl->program, GL_INFO_LOG_LENGTH, &log_size);

			if (0 < log_size)
			{
				std::vector<char> log(log_size);
				gl.GetProgramInfoLog(impl->program, log_size, nullptr, log.data());

				reshade::log::message(reshade::log::level::error, "Failed to link GLSL program:\n%s", log.data());
			}

			gl.DeleteProgram(impl->program);
			delete impl;

			*out_pipeline = { 0 };
			return false;
		}
	}
	else
	{
		impl->program = 0;
	}

	impl->input_elements.assign(
		static_cast<const api::input_element *>(input_layout_desc.data),
		static_cast<const api::input_element *>(input_layout_desc.data) + input_layout_desc.count);
	impl->topology = topology;

	impl->sample_alpha_to_coverage = blend_desc.alpha_to_coverage_enable;
	for (int i = 0; i < 8; ++i)
	{
		impl->blend_enable[i] = blend_desc.blend_enable[i];
		impl->blend_src[i] = convert_blend_factor(blend_desc.source_color_blend_factor[i]);
		impl->blend_dst[i] = convert_blend_factor(blend_desc.dest_color_blend_factor[i]);
		impl->blend_src_alpha[i] = convert_blend_factor(blend_desc.source_alpha_blend_factor[i]);
		impl->blend_dst_alpha[i] = convert_blend_factor(blend_desc.dest_alpha_blend_factor[i]);
		impl->blend_eq[i] = convert_blend_op(blend_desc.color_blend_op[i]);
		impl->blend_eq_alpha[i] = convert_blend_op(blend_desc.alpha_blend_op[i]);
		impl->color_write_mask[i][0] = (blend_desc.render_target_write_mask[i] & (1 << 0)) != 0;
		impl->color_write_mask[i][1] = (blend_desc.render_target_write_mask[i] & (1 << 1)) != 0;
		impl->color_write_mask[i][2] = (blend_desc.render_target_write_mask[i] & (1 << 2)) != 0;
		impl->color_write_mask[i][3] = (blend_desc.render_target_write_mask[i] & (1 << 3)) != 0;
	}
	std::copy_n(blend_desc.blend_constant, 4, impl->blend_constant);
	impl->logic_op_enable = blend_desc.logic_op_enable[0]; // Logic operation applies to all attachments
	impl->logic_op = convert_logic_op(blend_desc.logic_op[0]);
	impl->sample_mask = sample_mask;

	impl->polygon_mode = convert_fill_mode(rasterizer_desc.fill_mode);
	impl->cull_mode = convert_cull_mode(rasterizer_desc.cull_mode);
	impl->front_face = rasterizer_desc.front_counter_clockwise ? GL_CCW : GL_CW;
	impl->depth_clamp = !rasterizer_desc.depth_clip_enable;
	impl->scissor_test = rasterizer_desc.scissor_enable;
	impl->multisample_enable = rasterizer_desc.multisample_enable;
	impl->line_smooth_enable = rasterizer_desc.antialiased_line_enable;

	// Polygon offset is not currently implemented
	assert(rasterizer_desc.depth_bias == 0 && rasterizer_desc.depth_bias_clamp == 0 && rasterizer_desc.slope_scaled_depth_bias == 0);

	impl->depth_test = depth_stencil_desc.depth_enable;
	impl->depth_mask = depth_stencil_desc.depth_write_mask;
	impl->depth_func = convert_compare_op(depth_stencil_desc.depth_func);
	impl->stencil_test = depth_stencil_desc.stencil_enable;
	impl->front_stencil_read_mask = depth_stencil_desc.front_stencil_read_mask;
	impl->front_stencil_write_mask = depth_stencil_desc.front_stencil_write_mask;
	impl->front_stencil_reference_value = depth_stencil_desc.front_stencil_reference_value;
	impl->front_stencil_func = convert_compare_op(depth_stencil_desc.front_stencil_func);
	impl->front_stencil_pass_op = convert_stencil_op(depth_stencil_desc.front_stencil_pass_op);
	impl->front_stencil_fail_op = convert_stencil_op(depth_stencil_desc.front_stencil_fail_op);
	impl->front_stencil_depth_fail_op = convert_stencil_op(depth_stencil_desc.front_stencil_depth_fail_op);
	impl->back_stencil_read_mask = depth_stencil_desc.back_stencil_read_mask;
	impl->back_stencil_write_mask = depth_stencil_desc.back_stencil_write_mask;
	impl->back_stencil_reference_value = depth_stencil_desc.back_stencil_reference_value;
	impl->back_stencil_func = convert_compare_op(depth_stencil_desc.back_stencil_func);
	impl->back_stencil_pass_op = convert_stencil_op(depth_stencil_desc.back_stencil_pass_op);
	impl->back_stencil_fail_op = convert_stencil_op(depth_stencil_desc.back_stencil_fail_op);
	impl->back_stencil_depth_fail_op = convert_stencil_op(depth_stencil_desc.back_stencil_depth_fail_op);

	*out_pipeline = { reinterpret_cast<uintptr_t>(impl) };
	return true;

exit_failure:
	for (const GLuint shader : shaders)
		gl.DeleteShader(shader);

	*out_pipeline = { 0 };
	return false;
}
void reshade::opengl::device_impl::destroy_pipeline(api::pipeline pipeline)
{
	if (pipeline == 0)
		return;

	// It is not allowed to destroy application pipeline handles
	assert(
		(pipeline.handle >> 40) != GL_PROGRAM &&
		(pipeline.handle >> 40) != GL_VERTEX_ARRAY);

	const auto impl = reinterpret_cast<pipeline_impl *>(pipeline.handle);

	gl.DeleteProgram(impl->program);

	// Force all vertex array objects to be destroyed, to ensure they are recreated with the right vertex attributes when the pipeline handle is reused
	_vao_lookup_version++;

	delete impl;
}

bool reshade::opengl::device_impl::create_pipeline_layout(uint32_t param_count, const api::pipeline_layout_param *params, api::pipeline_layout *out_layout)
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
			if (merged_range.count == UINT32_MAX || merged_range.array_size > 1)
				return false;

			for (uint32_t k = 1; k < params[i].descriptor_table.count; ++k)
			{
				const api::descriptor_range &range = params[i].descriptor_table.ranges[k];

				if (range.type != merged_range.type || range.count == UINT32_MAX || range.array_size > 1 || range.dx_register_space != merged_range.dx_register_space)
					return false;

				if (range.binding >= merged_range.binding)
				{
					const uint32_t distance = range.binding - merged_range.binding;

					if (merged_range.count > distance)
						return false; // Overlapping ranges are not supported

					merged_range.count = distance + range.count;
					merged_range.visibility |= range.visibility;
				}
				else
				{
					const uint32_t distance = merged_range.binding - range.binding;

					if (range.count > distance)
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
			break;
		case api::pipeline_layout_param_type::push_constants:
			merged_range.binding = params[i].push_constants.binding;
			merged_range.visibility = params[i].push_constants.visibility;
			merged_range.type = api::descriptor_type::constant_buffer;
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
void reshade::opengl::device_impl::destroy_pipeline_layout(api::pipeline_layout layout)
{
	delete reinterpret_cast<pipeline_layout_impl *>(layout.handle);
}

bool reshade::opengl::device_impl::allocate_descriptor_tables(uint32_t count, api::pipeline_layout layout, uint32_t layout_param, api::descriptor_table *out_tables)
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
			case api::descriptor_type::sampler_with_resource_view:
				table_impl->descriptors.resize(table_impl->count * 2);
				break;
			case api::descriptor_type::constant_buffer:
			case api::descriptor_type::shader_storage_buffer:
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
void reshade::opengl::device_impl::free_descriptor_tables(uint32_t count, const api::descriptor_table *tables)
{
	for (uint32_t i = 0; i < count; ++i)
		delete reinterpret_cast<descriptor_table_impl *>(tables[i].handle);
}

void reshade::opengl::device_impl::get_descriptor_heap_offset(api::descriptor_table table, uint32_t binding, uint32_t array_offset, api::descriptor_heap *heap, uint32_t *offset) const
{
	assert(table != 0 && array_offset == 0 && heap != nullptr);

	*heap = { 0 }; // Not implemented
	if (offset != nullptr)
		*offset = binding;
}

void reshade::opengl::device_impl::copy_descriptor_tables(uint32_t count, const api::descriptor_table_copy *copies)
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
		case api::descriptor_type::sampler_with_resource_view:
			std::memcpy(&dst_table_impl->descriptors[dst_binding * 2], &src_table_impl->descriptors[src_binding * 2], copy.count * sizeof(uint64_t) * 2);
			break;
		case api::descriptor_type::constant_buffer:
		case api::descriptor_type::shader_storage_buffer:
			std::memcpy(&dst_table_impl->descriptors[dst_binding * 3], &src_table_impl->descriptors[src_binding * 3], copy.count * sizeof(uint64_t) * 3);
			break;
		default:
			assert(false);
			break;
		}
	}
}
void reshade::opengl::device_impl::update_descriptor_tables(uint32_t count, const api::descriptor_table_update *updates)
{
	for (uint32_t i = 0; i < count; ++i)
	{
		const api::descriptor_table_update &update = updates[i];

		const auto table_impl = reinterpret_cast<descriptor_table_impl *>(update.table.handle);
		assert(table_impl != nullptr && table_impl->type == update.type);

		const uint32_t update_binding = update.binding - table_impl->base_binding;
		assert(update_binding < table_impl->count && update.count <= (table_impl->count - update_binding));

		// In GLSL targeting OpenGL, if the binding qualifier is used with an array, the first element of the array takes the specified block binding and each subsequent element takes the next consecutive binding point
		// See https://www.khronos.org/registry/OpenGL/specs/gl/GLSLangSpec.4.60.html#layout-qualifiers (chapter 4.4.6)
		// Therefore it is not valid to specify an array offset for a binding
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
		case api::descriptor_type::sampler_with_resource_view:
			std::memcpy(&table_impl->descriptors[update_binding * 2], update.descriptors, update.count * sizeof(uint64_t) * 2);
			break;
		case api::descriptor_type::constant_buffer:
		case api::descriptor_type::shader_storage_buffer:
			std::memcpy(&table_impl->descriptors[update_binding * 3], update.descriptors, update.count * sizeof(uint64_t) * 3);
			break;
		default:
			assert(false);
			break;
		}
	}
}

bool reshade::opengl::device_impl::create_query_heap(api::query_type type, uint32_t count, api::query_heap *out_heap)
{
	*out_heap = { 0 };

	if (type == api::query_type::pipeline_statistics ||
		type >= api::query_type::acceleration_structure_size)
		return false;

	const auto impl = new query_heap_impl();
	impl->queries.resize(count);

	// TODO: Query objects cannot be shared across multiple render contexts
	gl.GenQueries(static_cast<GLsizei>(count), impl->queries.data());

	const GLenum target = convert_query_type(type);

	// Actually create and associate query objects with the names generated by 'glGenQueries' above
	for (uint32_t i = 0; i < count; ++i)
	{
		if (type == api::query_type::timestamp)
		{
			gl.QueryCounter(impl->queries[i], GL_TIMESTAMP);
		}
		else
		{
			gl.BeginQuery(target, impl->queries[i]);
			gl.EndQuery(target);
		}
	}

	*out_heap = { reinterpret_cast<uintptr_t>(impl) };
	return true;
}
void reshade::opengl::device_impl::destroy_query_heap(api::query_heap heap)
{
	if (heap == 0)
		return;

	const auto impl = reinterpret_cast<query_heap_impl *>(heap.handle);

	gl.DeleteQueries(static_cast<GLsizei>(impl->queries.size()), impl->queries.data());

	delete impl;
}

bool reshade::opengl::device_impl::get_query_heap_results(api::query_heap heap, api::query_type, uint32_t first, uint32_t count, void *results, uint32_t stride)
{
	assert(heap != 0);
	assert(stride >= sizeof(uint64_t));

	const auto impl = reinterpret_cast<query_heap_impl *>(heap.handle);

	for (size_t i = 0; i < count; ++i)
	{
		const GLuint query_object = impl->queries[first + i];

		GLuint available = GL_FALSE;
		gl.GetQueryObjectuiv(query_object, GL_QUERY_RESULT_AVAILABLE, &available);
		if (!available)
			return false;

		gl.GetQueryObjectui64v(query_object, GL_QUERY_RESULT, reinterpret_cast<GLuint64 *>(static_cast<uint8_t *>(results) + i * stride));
	}

	return true;
}

void reshade::opengl::device_impl::set_resource_name(api::resource resource, const char *name)
{
	assert(resource != 0);

	gl.ObjectLabel((resource.handle >> 40) == GL_BUFFER ? GL_BUFFER : GL_TEXTURE, resource.handle & 0xFFFFFFFF, -1, name);
}
void reshade::opengl::device_impl::set_resource_view_name(api::resource_view view, const char *name)
{
	assert(view != 0);

	if (((view.handle >> 32) & 0x1) == 0)
		return; // This is not a standalone object, so name may have already been set via 'set_resource_name' before

	gl.ObjectLabel(GL_TEXTURE, view.handle & 0xFFFFFFFF, -1, name);
}

bool reshade::opengl::device_impl::create_fence(uint64_t initial_value, api::fence_flags flags, api::fence *out_fence, void **shared_handle)
{
	*out_fence = { 0 };

	if ((flags & api::fence_flags::shared) != 0)
	{
#if GL_EXT_semaphore && GL_EXT_semaphore_win32
		if (!gl.EXT_semaphore || !gl.EXT_semaphore_win32)
			return false;

		// Only import is supported
		if (shared_handle == nullptr || *shared_handle == nullptr)
			return false;

		GLuint object = 0;
		gl.GenSemaphoresEXT(1, &object);

		GLenum shared_handle_type;
		if ((flags & api::fence_flags::shared_nt_handle) != 0)
			shared_handle_type = GL_HANDLE_TYPE_OPAQUE_WIN32_EXT;
		else
			shared_handle_type = GL_HANDLE_TYPE_OPAQUE_WIN32_KMT_EXT;

		gl.ImportSemaphoreWin32HandleEXT(object, shared_handle_type, *shared_handle);

		*out_fence = { (0xFFFFFFull << 40) | object };
		return true;
#else
		return false;
#endif
	}

	fence_impl *const impl = new fence_impl();
	impl->current_value = initial_value;
	std::fill_n(impl->sync_objects, std::size(impl->sync_objects), static_cast<GLsync>(0));

	*out_fence = { reinterpret_cast<uintptr_t>(impl) };
	return true;
}
void reshade::opengl::device_impl::destroy_fence(api::fence fence)
{
#if GL_EXT_semaphore
	if ((fence.handle >> 40) == 0xFFFFFF)
	{
		if (!gl.EXT_semaphore)
			return;

		const GLuint object = fence.handle & 0xFFFFFFFF;

		gl.DeleteSemaphoresEXT(1, &object);
		return;
	}
#endif

	if (fence == 0)
		return;

	const auto impl = reinterpret_cast<fence_impl *>(fence.handle);

	for (GLsync sync_object : impl->sync_objects)
		gl.DeleteSync(sync_object);

	delete impl;
}

uint64_t reshade::opengl::device_impl::get_completed_fence_value(api::fence fence) const
{
#if GL_EXT_semaphore
	if ((fence.handle >> 40) == 0xFFFFFF)
	{
		if (!gl.EXT_semaphore)
			return 0;

		const GLuint object = fence.handle & 0xFFFFFFFF;

		GLuint64 value = 0;
		gl.GetSemaphoreParameterui64vEXT(object, GL_D3D12_FENCE_VALUE_EXT, &value);
		return value;
	}
#endif

	const auto impl = reinterpret_cast<fence_impl *>(fence.handle);

	for (uint64_t value = impl->current_value, offset = 0; value > 0 && offset < std::size(impl->sync_objects); --value, ++offset)
	{
		const GLsync sync_object = impl->sync_objects[value % std::size(impl->sync_objects)];
		if (sync_object == 0)
			continue;

		if (gl.ClientWaitSync(sync_object, 0, 0) == GL_ALREADY_SIGNALED)
			return value;
	}

	return 0;
}

bool reshade::opengl::device_impl::wait(api::fence fence, uint64_t value, uint64_t timeout)
{
#if GL_EXT_semaphore
	if ((fence.handle >> 40) == 0xFFFFFF)
		return false;
#endif

	const auto impl = reinterpret_cast<fence_impl *>(fence.handle);
	if (value > impl->current_value)
		return false;

	const GLsync sync_object = impl->sync_objects[value % std::size(impl->sync_objects)];
	if (sync_object == 0)
		return false;

	const GLenum sync_result = gl.ClientWaitSync(sync_object, GL_SYNC_FLUSH_COMMANDS_BIT, timeout);
	return sync_result == GL_ALREADY_SIGNALED || sync_result == GL_CONDITION_SATISFIED;
}
bool reshade::opengl::device_impl::signal(api::fence fence, uint64_t value)
{
#if GL_EXT_semaphore
	if ((fence.handle >> 40) == 0xFFFFFF)
		return false;
#endif

	const auto impl = reinterpret_cast<fence_impl *>(fence.handle);
	if (value < impl->current_value)
		return false;
	// Sync objects are looked up via the fence value, so this only works if each signal increments the value by one
	assert(value == impl->current_value + 1);
	impl->current_value = value;

	GLsync &sync_object = impl->sync_objects[value % std::size(impl->sync_objects)];
	gl.DeleteSync(sync_object);

	sync_object = gl.FenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
	gl.Finish();
	return sync_object != 0;
}

void reshade::opengl::device_impl::get_acceleration_structure_size(api::acceleration_structure_type, api::acceleration_structure_build_flags, uint32_t, const api::acceleration_structure_build_input *, uint64_t *out_size, uint64_t *out_build_scratch_size, uint64_t *out_update_scratch_size) const
{
	if (out_size != nullptr)
		*out_size = 0;
	if (out_build_scratch_size != nullptr)
		*out_build_scratch_size = 0;
	if (out_update_scratch_size != nullptr)
		*out_update_scratch_size = 0;
}

bool reshade::opengl::device_impl::get_pipeline_shader_group_handles(api::pipeline, uint32_t, uint32_t, void *)
{
	return false;
}
