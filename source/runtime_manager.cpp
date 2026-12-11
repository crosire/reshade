/*
 * Copyright (C) 2024 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "runtime.hpp"
#include "runtime_manager.hpp"
#include "ini_file.hpp"
#include <cassert>
#include <unordered_set>
#include <algorithm> // std::remove
#ifdef _WIN32
#include <Windows.h>
#endif

constexpr uint8_t GUID_EffectRuntime[] = { 0x77, 0xFF, 0x82, 0x02, 0x5B, 0xEC, 0x42, 0xAD, 0x8C, 0xE0, 0x39, 0x7F, 0x3E, 0x84, 0xEA, 0xA6 }; // {77FF8202-5BEC-42AD-8CE0-397F3E84EAA6}

static std::shared_mutex s_runtime_config_names_mutex;
static std::unordered_set<std::string> s_runtime_config_names;

std::shared_mutex g_runtimes_mutex;
std::vector<reshade::runtime *> g_runtimes;

void reshade::create_effect_runtime(api::swapchain *swapchain, api::command_queue *graphics_queue, bool vr)
{
	if (graphics_queue == nullptr || swapchain->get_private_data<reshade::runtime>(GUID_EffectRuntime) != nullptr)
		return;

	assert((graphics_queue->get_type() & api::command_queue_type::graphics) != 0);

#ifdef _WIN32
	if (GetEnvironmentVariableW(L"RESHADE_DISABLE_EFFECT_RUNTIME", nullptr, 0))
		return;
#endif

	// Try to find a unique configuration name for this effect runtime instance
	std::string config_name = "ReShade";
	if (vr)
		config_name += "VR";
	{
		const std::string config_name_base = config_name;

		const std::unique_lock<std::shared_mutex> lock(s_runtime_config_names_mutex);

		if (size_t max_runtimes = std::numeric_limits<size_t>::max();
			global_config().get("INSTALL", "MaxEffectRuntimes", max_runtimes) &&
			s_runtime_config_names.size() >= max_runtimes)
			return;

		for (int attempt = 1; attempt < 100 && s_runtime_config_names.find(config_name) != s_runtime_config_names.end(); ++attempt)
			config_name = config_name_base + std::to_string(attempt + 1);

		assert(s_runtime_config_names.find(config_name) == s_runtime_config_names.end());
		s_runtime_config_names.insert(config_name);
	}

	const ini_file &config = ini_file::load_cache(g_reshade_base_path / std::filesystem::u8path(config_name + ".ini"));
	if (config.get("GENERAL", "Disable"))
		return;

	const auto runtime = new reshade::runtime(swapchain, graphics_queue, config.path(), vr);
	swapchain->set_private_data(GUID_EffectRuntime, reinterpret_cast<uintptr_t>(runtime));

	{
		const std::unique_lock<std::shared_mutex> lock(g_runtimes_mutex);

		g_runtimes.push_back(runtime);
	}
}
void reshade::destroy_effect_runtime(api::swapchain *swapchain)
{
	const auto runtime = swapchain->get_private_data<reshade::runtime>(GUID_EffectRuntime);
	if (runtime == nullptr)
		return;
	swapchain->set_private_data(GUID_EffectRuntime, 0);

	{
		const std::unique_lock<std::shared_mutex> lock(g_runtimes_mutex);

		g_runtimes.erase(std::remove(g_runtimes.begin(), g_runtimes.end(), runtime), g_runtimes.end());
	}

	const std::string config_name = runtime->get_config_path().stem().u8string();

	delete runtime;

	// Free up the configuration name of this effect runtime instance for reuse
	const std::unique_lock<std::shared_mutex> lock(s_runtime_config_names_mutex);

	s_runtime_config_names.erase(config_name);
}

void reshade::init_effect_runtime(api::swapchain *swapchain)
{
	if (const auto runtime = swapchain->get_private_data<reshade::runtime>(GUID_EffectRuntime))
		runtime->on_init();
}
void reshade::reset_effect_runtime(api::swapchain *swapchain)
{
	if (const auto runtime = swapchain->get_private_data<reshade::runtime>(GUID_EffectRuntime))
		runtime->on_reset();
}
void reshade::present_effect_runtime(api::swapchain *swapchain)
{
	if (const auto runtime = swapchain->get_private_data<reshade::runtime>(GUID_EffectRuntime))
		runtime->on_present();
}
