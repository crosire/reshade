/*
 * Copyright (C) 2014 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "dll_log.hpp"
#include "hook_manager.hpp"
#include "runtime.hpp"
#include <atomic>
#include <shared_mutex>
#include <unordered_map>
#include <cstring> // std::memset
#include <algorithm> // std::any_of, std::find_if
#include <Windows.h>

extern bool is_uwp_app();

extern HANDLE g_exit_event;
extern std::shared_mutex g_runtimes_mutex;
extern std::vector<reshade::runtime *> g_runtimes;

static std::shared_mutex s_windows_hooks_mutex;
static std::unordered_map<UINT64, std::pair<HHOOK, HOOKPROC>> s_windows_hooks;
static std::shared_mutex s_raw_input_windows_mutex;
static std::unordered_map<HWND, unsigned int> s_raw_input_windows;
static RECT  s_last_clip_cursor = {};
static POINT s_last_cursor_position = {};
// Number of effect runtimes that are currently blocking the respective type of input, so that hooks can check for this without having to lock and iterate the list of effect runtimes
static std::atomic<unsigned int> s_block_mouse = 0;
static std::atomic<unsigned int> s_block_keyboard = 0;
static std::atomic<unsigned int> s_block_cursor_warping = 0;

extern "C" BOOL WINAPI HookClipCursor(const RECT *lpRect);
extern "C" auto WINAPI HookGetKeyState(int vKey) -> SHORT;
extern "C" auto WINAPI HookGetAsyncKeyState(int vKey) -> SHORT;

static bool is_known_window(HWND hwnd)
{
	if (hwnd == nullptr)
		return false;

	return std::any_of(g_runtimes.cbegin(), g_runtimes.cend(),
		[hwnd](const reshade::runtime *runtime) { return runtime->get_hwnd() == hwnd; });
}

static bool is_raw_input_window(HWND hwnd, unsigned int *no_legacy_flags = nullptr)
{
	const std::shared_lock<std::shared_mutex> lock(s_raw_input_windows_mutex);

	if (const auto it = s_raw_input_windows.find(hwnd); it != s_raw_input_windows.end())
	{
		if (no_legacy_flags != nullptr)
			*no_legacy_flags = it->second;
		return true;
	}
	return false;
}

static bool handle_window_message(MSG details)
{
	if (details.hwnd == nullptr)
		return false;

	bool is_mouse_message = details.message >= WM_MOUSEFIRST && details.message <= WM_MOUSELAST;
	bool is_keyboard_message = details.message >= WM_KEYFIRST && details.message <= WM_KEYLAST;

	// Ignore messages that are not related to mouse or keyboard input
	if (details.message != WM_INPUT && !is_mouse_message && !is_keyboard_message)
		return false;

	// Keep the list of effect runtimes locked while processing this message, so that the effect runtime it is routed to cannot be destroyed in the meantime
	const std::shared_lock<std::shared_mutex> lock(g_runtimes_mutex);

	HWND target_hwnd = details.hwnd;
	if (!is_known_window(target_hwnd))
	{
		// Walk through the window chain and until a known window is found
		EnumChildWindows(details.hwnd,
			[](HWND hwnd, LPARAM lparam) -> BOOL {
				*reinterpret_cast<HWND *>(lparam) = hwnd;
				// Return true to continue enumeration
				return !is_known_window(hwnd);
			}, reinterpret_cast<LPARAM>(&target_hwnd));
	}
	if (!is_known_window(target_hwnd))
	{
		// Some applications handle input in a child window to the main render window
		target_hwnd = GetParent(details.hwnd);
	}
	if (!is_known_window(target_hwnd))
	{
		if (!is_raw_input_window(details.hwnd))
			return false;

		// Reroute this input message to the window with the most rendering
		target_hwnd = nullptr;
	}

	// Multiple effect runtimes may render to the same window, route this message to the one with the most rendering
	reshade::runtime *runtime = nullptr;
	for (reshade::runtime *const candidate : g_runtimes)
	{
		const HWND candidate_hwnd = static_cast<HWND>(candidate->get_hwnd());
		if (candidate_hwnd == nullptr || (target_hwnd != nullptr && candidate_hwnd != target_hwnd))
			continue;
		else if (runtime == nullptr || candidate->get_frame_count() > runtime->get_frame_count())
			runtime = candidate;
	}

	if (runtime == nullptr)
		return false;

	// Calculate window client mouse position
	ScreenToClient(static_cast<HWND>(runtime->get_hwnd()), &details.pt);

	// Prevent input threads from modifying input while it is accessed elsewhere
	const std::unique_lock<std::recursive_mutex> input_lock = runtime->lock_input();

	runtime->set_mouse_cursor_position(details.pt.x, details.pt.y);

	switch (details.message)
	{
	case WM_INPUT:
		RAWINPUT raw_data;
		if (UINT raw_data_size = sizeof(raw_data);
			(GET_RAWINPUT_CODE_WPARAM(details.wParam) == RIM_INPUTSINK && target_hwnd != nullptr) || // Only accept input sink messages that were rerouted (e.g. RTX Remix bridge)
			GetRawInputData(reinterpret_cast<HRAWINPUT>(details.lParam), RID_INPUT, &raw_data, &raw_data_size, sizeof(raw_data.header)) == UINT(-1))
			break;
		switch (raw_data.header.dwType)
		{
		case RIM_TYPEMOUSE:
			is_mouse_message = true;

			if (unsigned int no_legacy_flags = 0;
				!is_raw_input_window(details.hwnd, &no_legacy_flags) || ((no_legacy_flags & 0x2) == 0 && GET_RAWINPUT_CODE_WPARAM(details.wParam) != RIM_INPUTSINK))
				break; // Input is already handled (since legacy mouse messages are enabled), so nothing to do here

			if (raw_data.data.mouse.usButtonFlags & RI_MOUSE_LEFT_BUTTON_DOWN)
				runtime->set_mouse_button_down(0);
			if (raw_data.data.mouse.usButtonFlags & RI_MOUSE_LEFT_BUTTON_UP)
				runtime->set_mouse_button_up(0);
			if (raw_data.data.mouse.usButtonFlags & RI_MOUSE_RIGHT_BUTTON_DOWN)
				runtime->set_mouse_button_down(1);
			if (raw_data.data.mouse.usButtonFlags & RI_MOUSE_RIGHT_BUTTON_UP)
				runtime->set_mouse_button_up(1);
			if (raw_data.data.mouse.usButtonFlags & RI_MOUSE_MIDDLE_BUTTON_DOWN)
				runtime->set_mouse_button_down(2);
			if (raw_data.data.mouse.usButtonFlags & RI_MOUSE_MIDDLE_BUTTON_UP)
				runtime->set_mouse_button_up(2);

			if (raw_data.data.mouse.usButtonFlags & RI_MOUSE_BUTTON_4_DOWN)
				runtime->set_mouse_button_down(3);
			if (raw_data.data.mouse.usButtonFlags & RI_MOUSE_BUTTON_4_UP)
				runtime->set_mouse_button_up(3);

			if (raw_data.data.mouse.usButtonFlags & RI_MOUSE_BUTTON_5_DOWN)
				runtime->set_mouse_button_down(4);
			if (raw_data.data.mouse.usButtonFlags & RI_MOUSE_BUTTON_5_UP)
				runtime->set_mouse_button_up(4);

			if (raw_data.data.mouse.usButtonFlags & RI_MOUSE_WHEEL)
				runtime->add_mouse_wheel_delta(static_cast<short>(raw_data.data.mouse.usButtonData) / WHEEL_DELTA);
			break;
		case RIM_TYPEKEYBOARD:
			if (raw_data.data.keyboard.VKey == 0)
				break; // Ignore messages without a valid key code

			is_keyboard_message = true;
			// Do not block key up messages if the key down one was not blocked previously
			if (runtime->is_blocking_keyboard_input() && (raw_data.data.keyboard.Flags & RI_KEY_BREAK) != 0 && raw_data.data.keyboard.VKey < 0xFF && (runtime->get_key_states()[raw_data.data.keyboard.VKey] & 0x04) == 0)
				is_keyboard_message = false;

			if (unsigned int no_legacy_flags = 0;
				!is_raw_input_window(details.hwnd, &no_legacy_flags) || ((no_legacy_flags & 0x1) == 0 && GET_RAWINPUT_CODE_WPARAM(details.wParam) != RIM_INPUTSINK))
				break; // Input is already handled by 'WM_KEYDOWN' and friends (since legacy keyboard messages are enabled), so nothing to do here

			// Filter out prefix messages without a key code
			if (raw_data.data.keyboard.VKey < 0xFF)
			{
				if ((raw_data.data.keyboard.Flags & RI_KEY_BREAK) == 0)
					runtime->set_key_down(raw_data.data.keyboard.VKey, details.time);
				else
					runtime->set_key_up(raw_data.data.keyboard.VKey, details.time);
			}

			// No 'WM_CHAR' messages are sent if legacy keyboard messages are disabled, so need to generate text input manually here
			// Cannot use the ToUnicode function always as it seems to reset dead key state and thus calling it can break subsequent application input, should be fine here though since the application is already explicitly using raw input
			// Since Windows 10 version 1607 this supports setting bit 2 (0x4) in the flags, which prevents the keyboard state from being changed, so it is not a problem there anymore either way
			if (WCHAR ch[4] = {}; (raw_data.data.keyboard.Flags & RI_KEY_BREAK) == 0)
				for (int i = 0, count = ToUnicode(raw_data.data.keyboard.VKey, raw_data.data.keyboard.MakeCode, runtime->get_key_states(), ch, ARRAYSIZE(ch) - 1, 0x4); i < count; ++i)
					runtime->add_text_input(ch[i]);
			break;
		}
		break;
	case WM_CHAR:
		runtime->add_text_input(static_cast<wchar_t>(details.wParam));
		break;
	case WM_KEYDOWN:
	case WM_SYSKEYDOWN:
		assert(details.wParam > 0 && details.wParam < 256);
		runtime->set_key_down(static_cast<unsigned int>(details.wParam), details.time);
		break;
	case WM_KEYUP:
	case WM_SYSKEYUP:
		assert(details.wParam > 0 && details.wParam < 256);
		// Do not block key up messages if the key down one was not blocked previously (so key does not get stuck for the application)
		if (runtime->is_blocking_keyboard_input() && (runtime->get_key_states()[details.wParam] & 0x04) == 0)
			is_keyboard_message = false;
		runtime->set_key_up(static_cast<unsigned int>(details.wParam), details.time);
		break;
	case WM_LBUTTONDOWN:
	case WM_LBUTTONDBLCLK: // Double clicking generates this sequence: WM_LBUTTONDOWN -> WM_LBUTTONUP -> WM_LBUTTONDBLCLK -> WM_LBUTTONUP, so handle it like a normal down
		runtime->set_mouse_button_down(0);
		break;
	case WM_LBUTTONUP:
		runtime->set_mouse_button_up(0);
		break;
	case WM_RBUTTONDOWN:
	case WM_RBUTTONDBLCLK:
		runtime->set_mouse_button_down(1);
		break;
	case WM_RBUTTONUP:
		runtime->set_mouse_button_up(1);
		break;
	case WM_MBUTTONDOWN:
	case WM_MBUTTONDBLCLK:
		runtime->set_mouse_button_down(2);
		break;
	case WM_MBUTTONUP:
		runtime->set_mouse_button_up(2);
		break;
	case WM_MOUSEWHEEL:
		runtime->add_mouse_wheel_delta(GET_WHEEL_DELTA_WPARAM(details.wParam) / WHEEL_DELTA);
		break;
	case WM_XBUTTONDOWN:
	case WM_XBUTTONDBLCLK:
		assert(HIWORD(details.wParam) == XBUTTON1 || HIWORD(details.wParam) == XBUTTON2);
		runtime->set_mouse_button_down(3 + (HIWORD(details.wParam) - XBUTTON1));
		break;
	case WM_XBUTTONUP:
		assert(HIWORD(details.wParam) == XBUTTON1 || HIWORD(details.wParam) == XBUTTON2);
		runtime->set_mouse_button_up(3 + (HIWORD(details.wParam) - XBUTTON1));
		break;
	}

	return (is_mouse_message && runtime->is_blocking_mouse_input()) || (is_keyboard_message && runtime->is_blocking_keyboard_input());
}

void reshade::runtime::next_input_frame()
{
	static const auto GetKeyState_trampoline = reshade::hooks::is_hooked(GetKeyState) ? reshade::hooks::call(HookGetKeyState, GetKeyState) : GetKeyState;
	static const auto GetAsyncKeyState_trampoline = reshade::hooks::is_hooked(GetAsyncKeyState) ? reshade::hooks::call(HookGetAsyncKeyState, GetAsyncKeyState) : GetAsyncKeyState;

	// Reset any pressed down key states (apart from mouse buttons) that have not been updated for more than 5 seconds
	// Do not check mouse buttons here, since 'GetAsyncKeyState' always returns the state of the physical mouse buttons, not the logical ones in case they were remapped
	// See https://docs.microsoft.com/windows/win32/api/winuser/nf-winuser-getasynckeystate
	// And time is not tracked for mouse buttons anyway
	const DWORD time = GetTickCount();
	for (unsigned int i = 8; i < 256; ++i)
		if ((_keys[i] & 0x80) != 0 &&
			(time - _keys_time[i]) > 5000 &&
			(GetAsyncKeyState_trampoline(i) & 0x8000) == 0)
			(_keys[i] = 0x08);

	// Update caps lock state
	_keys[VK_CAPITAL] = (_keys[VK_CAPITAL] & ~0x1) | (GetKeyState_trampoline(VK_CAPITAL) & 0x1);

	// Update modifier key state
	if ((_keys[VK_MENU] & 0x88) != 0 &&
		(GetKeyState_trampoline(VK_MENU) & 0x8000) == 0)
		(_keys[VK_MENU] = 0x08);

	// Update print screen state (there is no key down message, but the key up one is received via the message queue)
	if ((_keys[VK_SNAPSHOT] & 0x80) == 0 &&
		(GetAsyncKeyState_trampoline(VK_SNAPSHOT) & 0x8000) != 0)
		(_keys[VK_SNAPSHOT] = 0x88),
		(_keys_time[VK_SNAPSHOT] = time);

	// Update window size, so that the mouse position can be scaled to the render resolution
	RECT rect = {};
	if (const HWND hwnd = static_cast<HWND>(get_hwnd()))
		GetClientRect(hwnd, &rect);
	_max_mouse_position[0] = rect.right;
	_max_mouse_position[1] = rect.bottom;
}

static void update_blocking_state(std::atomic<unsigned int> &count, bool &state, bool enable)
{
	if (state == enable)
		return;
	state = enable;

	if (enable)
		count++;
	else
		count--;
}

void reshade::runtime::block_mouse_input(bool enable)
{
	update_blocking_state(s_block_mouse, _block_mouse, enable);
}
void reshade::runtime::block_keyboard_input(bool enable)
{
	update_blocking_state(s_block_keyboard, _block_keyboard, enable);
}
void reshade::runtime::block_mouse_cursor_warping(bool enable)
{
	static const auto ClipCursor_trampoline = reshade::hooks::is_hooked(ClipCursor) ? reshade::hooks::call(HookClipCursor, ClipCursor) : ClipCursor;

	// Some games setup ClipCursor with a tiny area which could make the cursor stay in that area instead of the whole window
	if (enable)
	{
		ClipCursor_trampoline(nullptr);
	}
	else if (_block_cursor_warping && (s_last_clip_cursor.right - s_last_clip_cursor.left) != 0 && (s_last_clip_cursor.bottom - s_last_clip_cursor.top) != 0)
	{
		// Restore previous clipping rectangle when not blocking mouse input
		ClipCursor_trampoline(&s_last_clip_cursor);
	}

	update_blocking_state(s_block_cursor_warping, _block_cursor_warping, enable);
}

bool is_blocking_any_mouse_input(HWND target = nullptr)
{
	if (s_block_mouse.load() == 0)
		return false;
	else if (target == nullptr)
		return true;

	const std::shared_lock<std::shared_mutex> lock(g_runtimes_mutex);

	return std::any_of(g_runtimes.cbegin(), g_runtimes.cend(),
		[target](const reshade::runtime *runtime) {
			return runtime->get_hwnd() == target && runtime->is_blocking_mouse_input();
		});
}
bool is_blocking_any_keyboard_input(HWND target = nullptr)
{
	if (s_block_keyboard.load() == 0)
		return false;
	else if (target == nullptr)
		return true;

	const std::shared_lock<std::shared_mutex> lock(g_runtimes_mutex);

	return std::any_of(g_runtimes.cbegin(), g_runtimes.cend(),
		[target](const reshade::runtime *runtime) {
			return runtime->get_hwnd() == target && runtime->is_blocking_keyboard_input();
		});
}
static bool is_blocking_any_mouse_cursor_warping()
{
	return s_block_cursor_warping.load() != 0;
}

extern "C" BOOL WINAPI HookGetMessageA(LPMSG lpMsg, HWND hWnd, UINT wMsgFilterMin, UINT wMsgFilterMax)
{
#ifndef RESHADE_TEST_APPLICATION
	DWORD mask = QS_ALLINPUT;
	if (wMsgFilterMin != 0 || wMsgFilterMax != 0)
	{
		mask = QS_POSTMESSAGE | QS_SENDMESSAGE;
		if (wMsgFilterMin <= WM_KEYLAST && wMsgFilterMax >= WM_KEYFIRST)
			mask |= QS_KEY;
		if ((wMsgFilterMin <= WM_MOUSELAST &&
			 wMsgFilterMax >= WM_MOUSEFIRST) ||
			(wMsgFilterMin <= WM_MOUSELAST + WM_NCMOUSEMOVE - WM_MOUSEMOVE &&
			 wMsgFilterMax >= WM_MOUSEFIRST + WM_NCMOUSEMOVE - WM_MOUSEMOVE))
			mask |= QS_MOUSE;
		if (wMsgFilterMin <= WM_TIMER && wMsgFilterMax >= WM_TIMER)
			mask |= QS_TIMER;
		if (wMsgFilterMin <= WM_PAINT && wMsgFilterMax >= WM_PAINT)
			mask |= QS_PAINT;
		if (wMsgFilterMin <= WM_HOTKEY && wMsgFilterMax >= WM_HOTKEY)
			mask |= QS_HOTKEY;
		if (wMsgFilterMin <= WM_INPUT && wMsgFilterMax >= WM_INPUT)
			mask |= QS_RAWINPUT;
	}

	// Implement 'GetMessage' with an additional trigger event (see also DLL_PROCESS_DETACH in dllmain.cpp for more explanation)
	while (!PeekMessageA(lpMsg, hWnd, wMsgFilterMin, wMsgFilterMax, PM_REMOVE))
	{
		assert(g_exit_event != nullptr);

		if (hWnd != nullptr && hWnd != reinterpret_cast<HWND>(-1) && !IsWindow(hWnd))
			return -1;

		if (MsgWaitForMultipleObjects(1, &g_exit_event, FALSE, INFINITE, mask) != (WAIT_OBJECT_0 + 1))
		{
			// Clear message structure, so application does not process it
			std::memset(lpMsg, 0, sizeof(MSG));
			// Do not return an error (-1), since this causes WPF to throw an exception
			return 1;
		}
	}
#else
	static const auto trampoline = reshade::hooks::call(HookGetMessageA);
	const BOOL result = trampoline(lpMsg, hWnd, wMsgFilterMin, wMsgFilterMax);
	if (result < 0) // If there is an error, the return value is negative (https://docs.microsoft.com/windows/win32/api/winuser/nf-winuser-getmessage)
		return result;

	assert(lpMsg != nullptr);

	if (handle_window_message(*lpMsg))
	{
		// We still want 'WM_CHAR' messages, so translate message
		TranslateMessage(lpMsg);

		// Change message so it is ignored by the recipient window
		lpMsg->message = WM_NULL;
	}
#endif

	return lpMsg->message != WM_QUIT;
}
extern "C" BOOL WINAPI HookGetMessageW(LPMSG lpMsg, HWND hWnd, UINT wMsgFilterMin, UINT wMsgFilterMax)
{
#ifndef RESHADE_TEST_APPLICATION
	DWORD mask = QS_ALLINPUT;
	if (wMsgFilterMin != 0 || wMsgFilterMax != 0)
	{
		mask = QS_POSTMESSAGE | QS_SENDMESSAGE;
		if (wMsgFilterMin <= WM_KEYLAST && wMsgFilterMax >= WM_KEYFIRST)
			mask |= QS_KEY;
		if ((wMsgFilterMin <= WM_MOUSELAST &&
			 wMsgFilterMax >= WM_MOUSEFIRST) ||
			(wMsgFilterMin <= WM_MOUSELAST + WM_NCMOUSEMOVE - WM_MOUSEMOVE &&
			 wMsgFilterMax >= WM_MOUSEFIRST + WM_NCMOUSEMOVE - WM_MOUSEMOVE))
			mask |= QS_MOUSE;
		if (wMsgFilterMin <= WM_TIMER && wMsgFilterMax >= WM_TIMER)
			mask |= QS_TIMER;
		if (wMsgFilterMin <= WM_PAINT && wMsgFilterMax >= WM_PAINT)
			mask |= QS_PAINT;
		if (wMsgFilterMin <= WM_HOTKEY && wMsgFilterMax >= WM_HOTKEY)
			mask |= QS_HOTKEY;
		if (wMsgFilterMin <= WM_INPUT && wMsgFilterMax >= WM_INPUT)
			mask |= QS_RAWINPUT;
	}

	while (!PeekMessageW(lpMsg, hWnd, wMsgFilterMin, wMsgFilterMax, PM_REMOVE))
	{
		assert(g_exit_event != nullptr);

		if (hWnd != nullptr && hWnd != reinterpret_cast<HWND>(-1) && !IsWindow(hWnd))
			return -1;

		if (MsgWaitForMultipleObjects(1, &g_exit_event, FALSE, INFINITE, mask) != (WAIT_OBJECT_0 + 1))
		{
			std::memset(lpMsg, 0, sizeof(MSG));
			return 1;
		}
	}
#else
	static const auto trampoline = reshade::hooks::call(HookGetMessageW);
	const BOOL result = trampoline(lpMsg, hWnd, wMsgFilterMin, wMsgFilterMax);
	if (result < 0)
		return result;

	assert(lpMsg != nullptr);

	if (handle_window_message(*lpMsg))
	{
		// We still want 'WM_CHAR' messages, so translate message
		TranslateMessage(lpMsg);

		// Change message so it is ignored by the recipient window
		lpMsg->message = WM_NULL;
	}
#endif

	return lpMsg->message != WM_QUIT;
}

extern "C" BOOL WINAPI HookPeekMessageA(LPMSG lpMsg, HWND hWnd, UINT wMsgFilterMin, UINT wMsgFilterMax, UINT wRemoveMsg)
{
	static const auto trampoline = reshade::hooks::call(HookPeekMessageA);
	if (!trampoline(lpMsg, hWnd, wMsgFilterMin, wMsgFilterMax, wRemoveMsg) || lpMsg == nullptr)
		return FALSE;

	if ((wRemoveMsg & PM_REMOVE) != 0 && handle_window_message(*lpMsg))
	{
		// We still want 'WM_CHAR' messages, so translate message
		TranslateMessage(lpMsg);

		// Change message so it is ignored by the recipient window
		lpMsg->message = WM_NULL;
	}

	return TRUE;
}
extern "C" BOOL WINAPI HookPeekMessageW(LPMSG lpMsg, HWND hWnd, UINT wMsgFilterMin, UINT wMsgFilterMax, UINT wRemoveMsg)
{
	static const auto trampoline = reshade::hooks::call(HookPeekMessageW);
	if (!trampoline(lpMsg, hWnd, wMsgFilterMin, wMsgFilterMax, wRemoveMsg) || lpMsg == nullptr)
		return FALSE;

	if ((wRemoveMsg & PM_REMOVE) != 0 && handle_window_message(*lpMsg))
	{
		// We still want 'WM_CHAR' messages, so translate message
		TranslateMessage(lpMsg);

		// Change message so it is ignored by the recipient window
		lpMsg->message = WM_NULL;
	}

	return TRUE;
}

extern "C" BOOL WINAPI HookPostMessageA(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam)
{
	// Do not allow mouse movement simulation while we block input
	if (Msg == WM_MOUSEMOVE && is_blocking_any_mouse_input(hWnd))
		return TRUE;

	static const auto trampoline = reshade::hooks::call(HookPostMessageA);
	return trampoline(hWnd, Msg, wParam, lParam);
}
extern "C" BOOL WINAPI HookPostMessageW(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam)
{
	if (Msg == WM_MOUSEMOVE && is_blocking_any_mouse_input(hWnd))
		return TRUE;

	static const auto trampoline = reshade::hooks::call(HookPostMessageW);
	return trampoline(hWnd, Msg, wParam, lParam);
}

extern "C" BOOL WINAPI HookRegisterRawInputDevices(PCRAWINPUTDEVICE pRawInputDevices, UINT uiNumDevices, UINT cbSize)
{
#if RESHADE_VERBOSE_LOG
	reshade::log::message(
		reshade::log::level::debug,
		"Redirecting RegisterRawInputDevices(pRawInputDevices = %p, uiNumDevices = %u, cbSize = %u) ...",
		pRawInputDevices, uiNumDevices, cbSize);
#endif

	for (UINT i = 0; i < uiNumDevices; ++i)
	{
		const RAWINPUTDEVICE &device = pRawInputDevices[i];

#if RESHADE_VERBOSE_LOG
		reshade::log::message(reshade::log::level::debug, "> Dumping device registration at index %u:", i);
		reshade::log::message(reshade::log::level::debug, "  +-----------------------------------------+-----------------------------------------+");
		reshade::log::message(reshade::log::level::debug, "  | Parameter                               | Value                                   |");
		reshade::log::message(reshade::log::level::debug, "  +-----------------------------------------+-----------------------------------------+");
		reshade::log::message(reshade::log::level::debug, "  | UsagePage                               | %-39hu |", device.usUsagePage);
		reshade::log::message(reshade::log::level::debug, "  | Usage                                   | %-39hu |", device.usUsage);
		reshade::log::message(reshade::log::level::debug, "  | Flags                                   | %-39lu |", device.dwFlags);
		reshade::log::message(reshade::log::level::debug, "  | TargetWindow                            | %-39p |", device.hwndTarget);
		reshade::log::message(reshade::log::level::debug, "  +-----------------------------------------+-----------------------------------------+");
#endif

		if (device.usUsagePage != 1 || device.hwndTarget == nullptr)
			continue;

		bool no_legacy = (device.dwFlags & RIDEV_NOLEGACY) != 0;
		unsigned int mask = (device.usUsage == 0x06 ? 0x1u : 0u) | (device.usUsage == 0x02 ? 0x2u : 0u);
		if (is_uwp_app()) // UWP apps never use legacy input messages
			mask = 0x3u, no_legacy = true;

		const std::unique_lock<std::shared_mutex> lock(s_raw_input_windows_mutex);

		// A new registration for a device replaces the previous one (e.g. when the application toggles the 'RIDEV_NOLEGACY' flag)
		unsigned int &no_legacy_flags = s_raw_input_windows[device.hwndTarget];
		no_legacy_flags = no_legacy ? (no_legacy_flags | mask) : (no_legacy_flags & ~mask);
	}

	static const auto trampoline = reshade::hooks::call(HookRegisterRawInputDevices);
	if (!trampoline(pRawInputDevices, uiNumDevices, cbSize))
	{
		reshade::log::message(reshade::log::level::warning, "RegisterRawInputDevices failed with error code %lu.", GetLastError());
		return FALSE;
	}

	return TRUE;
}

extern "C" BOOL WINAPI HookClipCursor(const RECT *lpRect)
{
	s_last_clip_cursor = (lpRect != nullptr) ? *lpRect : RECT {};

	if (is_blocking_any_mouse_input() || is_blocking_any_mouse_cursor_warping())
		// Some applications clip the mouse cursor, so disable that while we want full control over mouse input
		lpRect = nullptr;

	static const auto trampoline = reshade::hooks::call(HookClipCursor);
	return trampoline(lpRect);
}

extern "C" BOOL WINAPI HookSetCursorPosition(int X, int Y)
{
	s_last_cursor_position.x = X;
	s_last_cursor_position.y = Y;

	if (is_blocking_any_mouse_cursor_warping())
		return TRUE;

	static const auto trampoline = reshade::hooks::call(HookSetCursorPosition);
	return trampoline(X, Y);
}
extern "C" BOOL WINAPI HookGetCursorPosition(LPPOINT lpPoint)
{
	if (is_blocking_any_mouse_input() && lpPoint != nullptr)
	{
		*lpPoint = s_last_cursor_position;

		return TRUE;
	}

	static const auto trampoline = reshade::hooks::call(HookGetCursorPosition);
	const BOOL result = trampoline(lpPoint);
	if (result)
	{
		assert(lpPoint != nullptr);

		// Update position in case it is not overridden via 'SetCursorPos'
		s_last_cursor_position = *lpPoint;
	}

	return result;
}

extern "C" auto WINAPI HookGetKeyState(int vKey) -> SHORT
{
	// Valid keyboard keys are between 8 and 255
	if ((vKey & 0xF8) != 0)
	{
		if (is_blocking_any_keyboard_input())
			return 0;
	}
	else if (vKey >= VK_LBUTTON && vKey <= VK_XBUTTON2)
	{
		// Some games use this API for mouse buttons
		if (is_blocking_any_mouse_input())
			return 0;
	}

	static const auto trampoline = reshade::hooks::call(HookGetKeyState);
	return trampoline(vKey);
}
extern "C" auto WINAPI HookGetAsyncKeyState(int vKey) -> SHORT
{
	// Valid keyboard keys are between 8 and 255
	if ((vKey & 0xF8) != 0)
	{
		if (is_blocking_any_keyboard_input())
			return 0;
	}
	else if (vKey >= VK_LBUTTON && vKey <= VK_XBUTTON2)
	{
		// Some games use this API for mouse buttons
		if (is_blocking_any_mouse_input())
			return 0;
	}

	static const auto trampoline = reshade::hooks::call(HookGetAsyncKeyState);
	return trampoline(vKey);
}
extern "C" BOOL WINAPI HookGetKeyboardState(PBYTE lpKeyState)
{
	static const auto trampoline = reshade::hooks::call(HookGetKeyboardState);
	const BOOL result = trampoline(lpKeyState);
	if (result)
	{
		if (is_blocking_any_mouse_input())
			std::memset(lpKeyState, 0, 7);
		if (is_blocking_any_keyboard_input())
			std::memset(lpKeyState + 7, 0, 256 - 7);
	}

	return result;
}

// This variant of raw input does not use 'WM_INPUT' messages, so a hook is necessary to block these inputs
extern "C" UINT WINAPI HookGetRawInputBuffer(PRAWINPUT pData, PUINT pcbSize, UINT cbSizeHeader)
{
	static const auto trampoline = reshade::hooks::call(HookGetRawInputBuffer);
	const UINT result = trampoline(pData, pcbSize, cbSizeHeader);

#ifdef _WIN64
	// This is a high throughput API (i.e. 8 kHz mouse polling), so need a fast path to exit
	if (result == static_cast<UINT>(-1) || pData == nullptr || *pcbSize == 0 || !(is_blocking_any_mouse_input() || is_blocking_any_keyboard_input()))
		return result;

	using QWORD = UINT64;

	for (UINT i = 0; i < result; ++i, pData = NEXTRAWINPUTBLOCK(pData))
	{
		switch (pData->header.dwType)
		{
		case RIM_TYPEMOUSE:
			if (is_blocking_any_mouse_input())
			{
				pData->header.hDevice = nullptr;
				pData->header.wParam = RIM_INPUTSINK;

				// Zero mouse data, to ensure input is ignored even if 'RIM_INPUTSINK' is not respected
				std::memset(&pData->data.mouse, 0, pData->header.dwSize - sizeof(RAWINPUTHEADER));
			}
			break;
		case RIM_TYPEKEYBOARD:
			if (is_blocking_any_keyboard_input())
			{
				// Supplying an invalid device will early-out SDL before it calls HID APIs to try and get an input report that we don't want it to see
				pData->header.hDevice = nullptr;
				// Most engines will honor the input sink state
				pData->header.wParam = RIM_INPUTSINK;

				if (0 == (pData->data.keyboard.Flags & RI_KEY_BREAK))
				{
					// Fake a key up message
					pData->data.keyboard.Flags |= RI_KEY_BREAK;
					pData->data.keyboard.VKey = 0;
				}
			}
			break;
		}
	}
#else
	// The layout of the raw input structures does not match the 32-bit definitions when running under WOW64 (see https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-getrawinputbuffer#remarks), so do not attempt to modify them in 32-bit builds
#endif

	return result;
}

template <DWORD hook_id, bool(*is_blocking_input)(HWND)>
static LRESULT CALLBACK handle_windows_hook(int nCode, WPARAM wParam, LPARAM lParam)
{
	if ((nCode == HC_ACTION || nCode == HC_NOREMOVE) && !is_blocking_input(nullptr))
	{
		constexpr bool is_low_level_hook = hook_id == WH_KEYBOARD_LL || hook_id == WH_MOUSE_LL;

		// Low-level hooks are always global, while other hooks are only replaced when registered for a specific thread (see 'HookSetWindowsHookExA'), in which case they are called on that thread
		const UINT64 lookup_key = (is_low_level_hook ? 0 : GetCurrentThreadId()) | (static_cast<UINT64>(hook_id) << 32);

		// Look up original hook function for the current thread and hook type
		HOOKPROC orig_hook_proc = nullptr;
		{
			const std::shared_lock<std::shared_mutex> lock(s_windows_hooks_mutex);

			if (const auto it = s_windows_hooks.find(lookup_key);
				it != s_windows_hooks.end())
				orig_hook_proc = it->second.second;
		}

		if (orig_hook_proc != nullptr)
		{
			// A non-zero result value prevents the system from passing the message to the target window procedure
			const LRESULT result = orig_hook_proc(nCode, wParam, lParam);
			if (result == 0)
				return 0;

			// Some applications handle all input in their own hook functions and prevent messages from reaching the window procedure (e.g. Wizardry 8)
			// In that case our 'GetMessage' and 'PeekMessage' hooks will not receive them, so handle them here directly, but only for hook functions of the application itself, to not also see input that third-party tools intentionally hide
			if constexpr (!is_low_level_hook)
			{
				if (HMODULE hook_module = nullptr;
					GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(orig_hook_proc), &hook_module) &&
					hook_module == GetModuleHandleW(nullptr))
				{
					MSG details = {};
					details.time = GetTickCount();

					switch (hook_id)
					{
					case WH_KEYBOARD:
						details.hwnd = GetFocus(); // Hook function is called in the context of the thread retrieving the message, so this is the window receiving the keyboard message
						details.message = (lParam & 0x80000000) != 0 ? WM_KEYUP : WM_KEYDOWN;
						details.wParam = wParam;
						details.lParam = lParam;
						GetCursorPos(&details.pt);
						break;
					case WH_MOUSE:
						if (const auto mouse_info = reinterpret_cast<const MOUSEHOOKSTRUCTEX *>(lParam))
						{
							details.hwnd = mouse_info->hwnd;
							details.message = static_cast<UINT>(wParam);
							details.wParam = MAKEWPARAM(0, HIWORD(mouse_info->mouseData));
							details.pt = mouse_info->pt;
						}
						break;
					}

					handle_window_message(details);
				}
			}

			return result;
		}
	}

	// Bypass the original hook function and continue with the hook chain
	return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

extern "C" HHOOK WINAPI HookSetWindowsHookExA(int idHook, HOOKPROC lpfn, HINSTANCE hmod, DWORD dwThreadId)
{
#if RESHADE_VERBOSE_LOG
	reshade::log::message(reshade::log::level::info, "Redirecting SetWindowsHookExA(idHook = %d, lpfn = %p, hmod = %p, dwThreadId = %lu) ...", idHook, lpfn, hmod, dwThreadId);
#endif

	HOOKPROC orig_hook_proc = lpfn;
	const UINT64 lookup_key = dwThreadId | (static_cast<UINT64>(idHook) << 32);

	const std::unique_lock<std::shared_mutex> lock(s_windows_hooks_mutex);

	if (s_windows_hooks.find(lookup_key) == s_windows_hooks.end())
	{
		switch (idHook)
		{
		case WH_MOUSE:
			if (dwThreadId == 0)
				break; // Global hooks of these types are called in other processes too, with the hook function address relative to the specified module, so cannot replace those
			lpfn = &handle_windows_hook<WH_MOUSE, is_blocking_any_mouse_input>;
			break;
		case WH_MOUSE_LL:
			lpfn = &handle_windows_hook<WH_MOUSE_LL, is_blocking_any_mouse_input>;
			break;
		case WH_KEYBOARD:
			if (dwThreadId == 0)
				break;
			lpfn = &handle_windows_hook<WH_KEYBOARD, is_blocking_any_keyboard_input>;
			break;
		case WH_KEYBOARD_LL:
			lpfn = &handle_windows_hook<WH_KEYBOARD_LL, is_blocking_any_keyboard_input>;
			break;
		}
	}
	else
	{
#if RESHADE_VERBOSE_LOG
		reshade::log::message(reshade::log::level::warning, "Windows hook function of type %d was already registered for thread %lu.", idHook, dwThreadId);
#endif
	}

	static const auto trampoline = reshade::hooks::call(HookSetWindowsHookExA);
	const HHOOK result = trampoline(idHook, lpfn, hmod, dwThreadId);

	if (result != nullptr && lpfn != orig_hook_proc)
	{
#if RESHADE_VERBOSE_LOG
		reshade::log::message(reshade::log::level::info, "Windows hook function of type %d registered for thread %lu.", idHook, dwThreadId);
#endif

		s_windows_hooks[lookup_key] = std::make_pair(result, orig_hook_proc);
	}

	return result;
}
extern "C" HHOOK WINAPI HookSetWindowsHookExW(int idHook, HOOKPROC lpfn, HINSTANCE hmod, DWORD dwThreadId)
{
#if RESHADE_VERBOSE_LOG
	reshade::log::message(reshade::log::level::info, "Redirecting SetWindowsHookExW(idHook = %d, lpfn = %p, hmod = %p, dwThreadId = %lu) ...", idHook, lpfn, hmod, dwThreadId);
#endif

	HOOKPROC orig_hook_proc = lpfn;
	const UINT64 lookup_key = dwThreadId | (static_cast<UINT64>(idHook) << 32);

	const std::unique_lock<std::shared_mutex> lock(s_windows_hooks_mutex);

	if (s_windows_hooks.find(lookup_key) == s_windows_hooks.end())
	{
		switch (idHook)
		{
		case WH_MOUSE:
			if (dwThreadId == 0)
				break;
			lpfn = &handle_windows_hook<WH_MOUSE, is_blocking_any_mouse_input>;
			break;
		case WH_MOUSE_LL:
			lpfn = &handle_windows_hook<WH_MOUSE_LL, is_blocking_any_mouse_input>;
			break;
		case WH_KEYBOARD:
			if (dwThreadId == 0)
				break;
			lpfn = &handle_windows_hook<WH_KEYBOARD, is_blocking_any_keyboard_input>;
			break;
		case WH_KEYBOARD_LL:
			lpfn = &handle_windows_hook<WH_KEYBOARD_LL, is_blocking_any_keyboard_input>;
			break;
		}
	}
	else
	{
#if RESHADE_VERBOSE_LOG
		reshade::log::message(reshade::log::level::warning, "Windows hook function of type %d was already registered for thread %lu.", idHook, dwThreadId);
#endif
	}

	static const auto trampoline = reshade::hooks::call(HookSetWindowsHookExW);
	const HHOOK result = trampoline(idHook, lpfn, hmod, dwThreadId);

	if (result != nullptr && lpfn != orig_hook_proc)
	{
#if RESHADE_VERBOSE_LOG
		reshade::log::message(reshade::log::level::info, "Windows hook function of type %d registered for thread %lu.", idHook, dwThreadId);
#endif

		s_windows_hooks[lookup_key] = std::make_pair(result, orig_hook_proc);
	}

	return result;
}
extern "C" BOOL  WINAPI HookUnhookWindowsHookEx(HHOOK hhk)
{
#if RESHADE_VERBOSE_LOG
	reshade::log::message(reshade::log::level::info, "Redirecting UnhookWindowsHookEx(hhk = %p) ...", hhk);
#endif

	if (hhk != nullptr)
	{
		const std::unique_lock<std::shared_mutex> lock(s_windows_hooks_mutex);

		if (const auto it = std::find_if(s_windows_hooks.begin(), s_windows_hooks.end(),
				[hhk](const std::pair<const UINT64, std::pair<HHOOK, HOOKPROC>> &hook) { return hook.second.first == hhk; });
			it != s_windows_hooks.end())
		{
#if RESHADE_VERBOSE_LOG
			reshade::log::message(reshade::log::level::info, "Windows hook function of type %d unregistered for thread %lu.", static_cast<int>(it->first >> 32), static_cast<DWORD>(it->first & 0xFFFFFFFF));
#endif

			s_windows_hooks.erase(it);
		}
	}

	static const auto trampoline = reshade::hooks::call(HookUnhookWindowsHookEx);
	return trampoline(hhk);
}
