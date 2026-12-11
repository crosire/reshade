/*
 * Copyright (C) 2014 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if RESHADE_GUI

#include "runtime.hpp"
#include <imgui.h>
#include <imgui_internal.h>
#include <Xinput.h>

bool reshade::runtime::update_gamepad_input()
{
	ImGuiIO &imgui_io = _imgui_context->IO;

	XINPUT_STATE xstate;
	if (XInputGetState(0, &xstate))
	{
		imgui_io.BackendFlags &= ~ImGuiBackendFlags_HasGamepad;
		_last_gamepad_buttons = 0;
		return false;
	}

	imgui_io.BackendFlags |= ImGuiBackendFlags_HasGamepad;

	const WORD buttons = xstate.Gamepad.wButtons;

	constexpr std::pair<ImGuiKey, unsigned int> button_mappings[] = {
		{ ImGuiKey_GamepadStart, XINPUT_GAMEPAD_START },
		{ ImGuiKey_GamepadBack, XINPUT_GAMEPAD_BACK },
		{ ImGuiKey_GamepadFaceLeft, XINPUT_GAMEPAD_X },
		{ ImGuiKey_GamepadFaceRight, XINPUT_GAMEPAD_B },
		{ ImGuiKey_GamepadFaceUp, XINPUT_GAMEPAD_Y },
		{ ImGuiKey_GamepadFaceDown, XINPUT_GAMEPAD_A },
		{ ImGuiKey_GamepadDpadLeft, XINPUT_GAMEPAD_DPAD_LEFT },
		{ ImGuiKey_GamepadDpadRight, XINPUT_GAMEPAD_DPAD_RIGHT },
		{ ImGuiKey_GamepadDpadUp, XINPUT_GAMEPAD_DPAD_UP },
		{ ImGuiKey_GamepadDpadDown, XINPUT_GAMEPAD_DPAD_DOWN },
		{ ImGuiKey_GamepadL1, XINPUT_GAMEPAD_LEFT_SHOULDER },
		{ ImGuiKey_GamepadR1, XINPUT_GAMEPAD_RIGHT_SHOULDER },
		{ ImGuiKey_GamepadL3, XINPUT_GAMEPAD_LEFT_THUMB },
		{ ImGuiKey_GamepadR3, XINPUT_GAMEPAD_RIGHT_THUMB },
	};

	for (const std::pair<ImGuiKey, unsigned int> &mapping : button_mappings)
		imgui_io.AddKeyEvent(mapping.first, (buttons & mapping.second) != 0);

	const bool left_trigger = xstate.Gamepad.bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
	imgui_io.AddKeyAnalogEvent(ImGuiKey_GamepadL2, left_trigger, left_trigger ? xstate.Gamepad.bLeftTrigger / 255.0f : 0.0f);
	const bool right_trigger = xstate.Gamepad.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
	imgui_io.AddKeyAnalogEvent(ImGuiKey_GamepadR2, right_trigger, right_trigger ? xstate.Gamepad.bRightTrigger / 255.0f : 0.0f);

	const auto left_thumb_x_axis =
		(xstate.Gamepad.sThumbLX < -XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) ? xstate.Gamepad.sThumbLX / 32768.0f :
		(xstate.Gamepad.sThumbLX > +XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) ? xstate.Gamepad.sThumbLX / 32767.0f : 0.0f;
	const auto left_thumb_y_axis =
		(xstate.Gamepad.sThumbLY < -XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) ? xstate.Gamepad.sThumbLY / 32768.0f :
		(xstate.Gamepad.sThumbLY > +XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) ? xstate.Gamepad.sThumbLY / 32767.0f : 0.0f;
	imgui_io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickLeft, left_thumb_x_axis < 0.0f, left_thumb_x_axis < 0.0f ? -left_thumb_x_axis : 0.0f);
	imgui_io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickRight, left_thumb_x_axis > 0.0f, left_thumb_x_axis > 0.0f ? +left_thumb_x_axis : 0.0f);
	imgui_io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickUp, left_thumb_y_axis > 0.0f, left_thumb_y_axis > 0.0f ? +left_thumb_y_axis : 0.0f);
	imgui_io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickDown, left_thumb_y_axis < 0.0f, left_thumb_y_axis < 0.0f ? -left_thumb_y_axis : 0.0f);

	// The overlay is toggled by pressing the start button while holding both shoulder buttons
	const bool toggle_overlay =
		(buttons & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER)) == (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER) &&
		(buttons & (XINPUT_GAMEPAD_START)) != 0 && (_last_gamepad_buttons & XINPUT_GAMEPAD_START) == 0;

	_last_gamepad_buttons = buttons;

	return toggle_overlay;
}

#endif
