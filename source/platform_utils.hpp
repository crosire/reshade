/*
 * Copyright (C) 2022 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause
 */

#pragma once

#include <filesystem>

namespace reshade::utils
{
	/// <summary>
	/// Opens a file explorer window with the specified file selected.
	/// </summary>
	bool open_explorer(const std::filesystem::path &path);

	/// <summary>
	/// Executes the specified command as a new process, with basic (not elevated) user privileges.
	/// </summary>
	bool execute_command(const std::string &command_line, const std::filesystem::path &working_directory = std::filesystem::path(), bool hide_window = false);

	/// <summary>
	/// Plays the specified audio file asynchronously.
	/// </summary>
	void play_sound_async(const std::filesystem::path &audio_file);

	/// <summary>
	/// Checks whether the current keyboard layout is German.
	/// </summary>
	bool is_keyboard_layout_german();
}
