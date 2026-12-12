/*
 * Copyright (C) 2021 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "vulkan_impl_device.hpp"
#include "vulkan_impl_command_queue.hpp"
#include "dll_log.hpp"
#include <algorithm> // std::find

#define vk _device->_dispatch_table

reshade::vulkan::command_queue_impl::command_queue_impl(device_impl *device, uint32_t queue_family_index, const VkQueueFamilyProperties &queue_family, VkQueue queue) :
	api_object_impl(queue),
	_device(device),
	_queue_family_props(queue_family)
{
	// Register queue to device (no need to lock, since all command queues are created single threaded in 'vkCreateDevice')
	_device->_queues.push_back(this);

	// Only create an immediate command list for graphics queues (since the implemented commands do not work on other queue types)
	if ((queue_family.queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0)
	{
		_immediate_cmd_list = new command_list_immediate_impl(device, queue_family_index, queue);
		// Ensure the immediate command list was initialized successfully, otherwise disable it
		if (_immediate_cmd_list->_orig == VK_NULL_HANDLE)
		{
			log::message(log::level::error, "Failed to create immediate command list for queue %p!", _orig);

			delete _immediate_cmd_list;
			_immediate_cmd_list = nullptr;
		}
	}

	// Always create queue synchronization semaphores, even for compute queues, e.g. for present from compute
	for (unsigned int i = 0; i < std::size(_signal_semaphores); ++i)
	{
		VkSemaphoreCreateInfo sem_create_info { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };

		if (vk.CreateSemaphore(_device->_orig, &sem_create_info, nullptr, &_signal_semaphores[i]) != VK_SUCCESS)
			return;
	}
}
reshade::vulkan::command_queue_impl::~command_queue_impl()
{
	delete _immediate_cmd_list;

	for (VkSemaphore semaphore : _signal_semaphores)
		vk.DestroySemaphore(_device->_orig, semaphore, nullptr);

	// Unregister queue from device
	_device->_queues.erase(std::find(_device->_queues.begin(), _device->_queues.end(), this));
}

reshade::api::device *reshade::vulkan::command_queue_impl::get_device()
{
	return _device;
}

reshade::api::command_queue_type reshade::vulkan::command_queue_impl::get_type() const
{
	switch (_queue_family_props.queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT))
	{
	case VK_QUEUE_GRAPHICS_BIT:
		return api::command_queue_type::graphics | api::command_queue_type::copy;
	case VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT:
	case VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT:
		// All commands that are allowed on a queue that supports transfer operations are also allowed on a queue that supports either graphics or compute operations
		return api::command_queue_type::graphics | api::command_queue_type::compute | api::command_queue_type::copy;
	case VK_QUEUE_COMPUTE_BIT:
	case VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT:
		return api::command_queue_type::compute | api::command_queue_type::copy;
	case VK_QUEUE_TRANSFER_BIT:
		return api::command_queue_type::copy;
	default:
		return static_cast<api::command_queue_type>(0);
	}
}

void reshade::vulkan::command_queue_impl::wait_idle() const
{
	flush_immediate_command_list();

	vk.QueueWaitIdle(_orig);
}

void reshade::vulkan::command_queue_impl::flush_immediate_command_list() const
{
	// Flush, but do not wait
	VkSubmitInfo empty_semaphore_info { VK_STRUCTURE_TYPE_SUBMIT_INFO };
	flush_immediate_command_list(&empty_semaphore_info);
}
void reshade::vulkan::command_queue_impl::flush_immediate_command_list(VkSubmitInfo *wait_semaphore_info) const
{
	if (_immediate_cmd_list != nullptr)
		_immediate_cmd_list->flush(wait_semaphore_info);
}

void reshade::vulkan::command_queue_impl::begin_debug_event(const char *label, const float color[4])
{
	assert(label != nullptr);

#if VK_EXT_debug_utils
	if (vk.QueueBeginDebugUtilsLabelEXT == nullptr)
		return;

	VkDebugUtilsLabelEXT label_info { VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT };
	label_info.pLabelName = label;

	// The optional color value is ignored if all elements are set to zero
	if (color != nullptr)
	{
		label_info.color[0] = color[0];
		label_info.color[1] = color[1];
		label_info.color[2] = color[2];
		label_info.color[3] = color[3];
	}

	vk.QueueBeginDebugUtilsLabelEXT(_orig, &label_info);
#endif
}
void reshade::vulkan::command_queue_impl::end_debug_event()
{
#if VK_EXT_debug_utils
	if (vk.QueueEndDebugUtilsLabelEXT == nullptr)
		return;

	vk.QueueEndDebugUtilsLabelEXT(_orig);
#endif
}
void reshade::vulkan::command_queue_impl::insert_debug_marker(const char *label, const float color[4])
{
	assert(label != nullptr);

#if VK_EXT_debug_utils
	if (vk.QueueInsertDebugUtilsLabelEXT == nullptr)
		return;

	VkDebugUtilsLabelEXT label_info { VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT };
	label_info.pLabelName = label;

	if (color != nullptr)
	{
		label_info.color[0] = color[0];
		label_info.color[1] = color[1];
		label_info.color[2] = color[2];
		label_info.color[3] = color[3];
	}

	vk.QueueInsertDebugUtilsLabelEXT(_orig, &label_info);
#endif
}

bool reshade::vulkan::command_queue_impl::wait(api::fence fence, uint64_t value)
{
	const VkSemaphore wait_semaphore = (VkSemaphore)fence.handle;

	const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;

	VkTimelineSemaphoreSubmitInfo wait_semaphore_info { VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO };
	wait_semaphore_info.waitSemaphoreValueCount = 1;
	wait_semaphore_info.pWaitSemaphoreValues = &value;

	VkSubmitInfo submit_info { VK_STRUCTURE_TYPE_SUBMIT_INFO, &wait_semaphore_info };
	submit_info.waitSemaphoreCount = 1;
	submit_info.pWaitSemaphores = &wait_semaphore;
	submit_info.pWaitDstStageMask = &wait_stage;

	return vk.QueueSubmit(_orig, 1, &submit_info, VK_NULL_HANDLE) == VK_SUCCESS;
}
bool reshade::vulkan::command_queue_impl::signal(api::fence fence, uint64_t value)
{
	flush_immediate_command_list();

	const VkSemaphore signal_semaphore = (VkSemaphore)fence.handle;

	VkTimelineSemaphoreSubmitInfo signal_semaphore_info { VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO };
	signal_semaphore_info.signalSemaphoreValueCount = 1;
	signal_semaphore_info.pSignalSemaphoreValues = &value;

	VkSubmitInfo submit_info { VK_STRUCTURE_TYPE_SUBMIT_INFO, &signal_semaphore_info };
	submit_info.signalSemaphoreCount = 1;
	submit_info.pSignalSemaphores = &signal_semaphore;

	return vk.QueueSubmit(_orig, 1, &submit_info, VK_NULL_HANDLE) == VK_SUCCESS;
}

void reshade::vulkan::command_queue_impl::wait_and_signal(VkSubmitInfo *wait_semaphore_info)
{
	assert(wait_semaphore_info != nullptr);

	// The wait semaphore list may be empty, in which case this submit only signals (the first synchronization scope of a semaphore signal operation includes all commands that occur earlier in submission order on this queue)
	VkSubmitInfo submit_info { VK_STRUCTURE_TYPE_SUBMIT_INFO };
	submit_info.waitSemaphoreCount = wait_semaphore_info->waitSemaphoreCount;
	submit_info.pWaitSemaphores = wait_semaphore_info->pWaitSemaphores;
	submit_info.pWaitDstStageMask = wait_semaphore_info->pWaitDstStageMask;
	submit_info.signalSemaphoreCount = 1;
	submit_info.pSignalSemaphores = &_signal_semaphores[_signal_index];

	if (vk.QueueSubmit(_orig, 1, &submit_info, VK_NULL_HANDLE) != VK_SUCCESS)
		return;

	wait_semaphore_info->waitSemaphoreCount = submit_info.signalSemaphoreCount;
	wait_semaphore_info->pWaitSemaphores = submit_info.pSignalSemaphores;
	assert(wait_semaphore_info->pWaitDstStageMask != nullptr);

	_signal_index = (_signal_index + 1) % std::size(_signal_semaphores);
}

uint64_t reshade::vulkan::command_queue_impl::get_timestamp_frequency() const
{
	if (_queue_family_props.timestampValidBits == 0)
		return 0;

	VkPhysicalDeviceProperties2 device_props { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2 };
	vk.GetPhysicalDeviceProperties2(_device->_physical_device, &device_props);

	return static_cast<uint64_t>(1000000000ull / device_props.properties.limits.timestampPeriod);
}
