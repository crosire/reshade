/*
 * Copyright (C) 2021 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause
 */

// Set version to DirectInput 8
#define DIRECTINPUT_VERSION 0x0800

#include <dinput.h>
#include "dll_log.hpp" // Include late to get 'hr_to_string' helper function
#include "hook_manager.hpp"
#include "lockfree_linear_map.hpp"

extern bool is_blocking_any_mouse_input(HWND target = nullptr);
extern bool is_blocking_any_keyboard_input(HWND target = nullptr);

lockfree_linear_map<IUnknown *, BYTE, 64> g_dinput_device_type;

#define IDirectInputDevice8_GetDeviceState_Impl(vtable_index, encoding) \
	HRESULT STDMETHODCALLTYPE IDirectInputDevice8##encoding##_GetDeviceState(IDirectInputDevice8##encoding *pDevice, DWORD cbData, LPVOID lpvData) \
	{ \
		const HRESULT hr = reshade::hooks::call(IDirectInputDevice8##encoding##_GetDeviceState, reshade::hooks::vtable_from_instance(pDevice) + vtable_index)(pDevice, cbData, lpvData); \
		if (SUCCEEDED(hr)) \
		{ \
			switch (g_dinput_device_type.at(pDevice)) \
			{ \
			case DI8DEVTYPE_MOUSE: \
				if (is_blocking_any_mouse_input() && (cbData == sizeof(DIMOUSESTATE) || cbData == sizeof(DIMOUSESTATE2))) \
					/* Only clear button state, to prevent camera resetting when overlay is opened in RoadCraft */ \
					std::memset(static_cast<LPBYTE>(lpvData) + offsetof(DIMOUSESTATE, rgbButtons), 0, cbData - offsetof(DIMOUSESTATE, rgbButtons)); \
				break; \
			case DI8DEVTYPE_KEYBOARD: \
				if (is_blocking_any_keyboard_input()) \
					std::memset(lpvData, 0, cbData); \
				break; \
			} \
		} \
		return hr; \
	}

IDirectInputDevice8_GetDeviceState_Impl(9, A)
IDirectInputDevice8_GetDeviceState_Impl(9, W)

// This may be called a lot (e.g. in Dungeons & Dragons Online), so should have as low overhead as possible
#define IDirectInputDevice8_GetDeviceData_Impl(vtable_index, encoding) \
	HRESULT STDMETHODCALLTYPE IDirectInputDevice8##encoding##_GetDeviceData(IDirectInputDevice8##encoding *pDevice, DWORD cbObjectData, LPDIDEVICEOBJECTDATA rgdod, LPDWORD pdwInOut, DWORD dwFlags) \
	{ \
		/* Cannot cache the function pointer, as doing so crashes the Steam Overlay */ \
		HRESULT hr = reshade::hooks::call(IDirectInputDevice8##encoding##_GetDeviceData, reshade::hooks::vtable_from_instance(pDevice) + vtable_index)(pDevice, cbObjectData, rgdod, pdwInOut, dwFlags); \
		if (SUCCEEDED(hr) && \
			(dwFlags & DIGDD_PEEK) == 0 && \
			(rgdod != nullptr && *pdwInOut != 0)) \
		{ \
			switch (g_dinput_device_type.at(pDevice)) \
			{ \
			case DI8DEVTYPE_MOUSE: \
				if (is_blocking_any_mouse_input()) \
				{ \
					*pdwInOut = 0; \
					hr = DI_OK; /* Overwrite potential 'DI_BUFFEROVERFLOW' */ \
				} \
				break; \
			case DI8DEVTYPE_KEYBOARD: \
				if (is_blocking_any_keyboard_input()) \
				{ \
					*pdwInOut = 0; \
					hr = DI_OK; \
				} \
				break; \
			} \
		} \
		return hr; \
	}

IDirectInputDevice8_GetDeviceData_Impl(10, A)
IDirectInputDevice8_GetDeviceData_Impl(10, W)

#define IDirectInput8_CreateDevice_Impl(vtable_index, encoding) \
	HRESULT STDMETHODCALLTYPE IDirectInput8##encoding##_CreateDevice(IDirectInput8##encoding *pDI, REFGUID rguid, LPDIRECTINPUTDEVICE8##encoding *lplpDirectInputDevice, LPUNKNOWN pUnkOuter) \
	{ \
		reshade::log::message( \
			reshade::log::level::info, \
			"Redirecting IDirectInput8" #encoding "::CreateDevice(this = %p, rguid = %s, lplpDirectInputDevice = %p, pUnkOuter = %p) ...", \
			pDI, reshade::log::iid_to_string(rguid).c_str(), lplpDirectInputDevice, pUnkOuter); \
		\
		const HRESULT hr = reshade::hooks::call(IDirectInput8##encoding##_CreateDevice, reshade::hooks::vtable_from_instance(pDI) + vtable_index)(pDI, rguid, lplpDirectInputDevice, pUnkOuter); \
		if (SUCCEEDED(hr)) \
		{ \
			const LPDIRECTINPUTDEVICE8##encoding device = *lplpDirectInputDevice; \
			\
			/* DIDEVICEINSTANCE##encoding instance = { sizeof(instance) }; \
			   device->GetDeviceInfo(&instance); \
			   const BYTE device_type = GET_DIDEVICE_TYPE(instance.dwDevType); */ \
			const BYTE device_type = \
				(rguid == GUID_SysMouse) ? DI8DEVTYPE_MOUSE : \
				(rguid == GUID_SysKeyboard) ? DI8DEVTYPE_KEYBOARD : 0; \
			g_dinput_device_type.emplace(device, device_type); \
			\
			/* Only install vtable hooks for mouse and keyboard devices, since others are not all proxied by the Steam overlay and thus would hook both Steam overlay and the original DirectInput entries. */ \
			if (device_type == DI8DEVTYPE_MOUSE || device_type == DI8DEVTYPE_KEYBOARD) \
			{ \
				reshade::hooks::install("IDirectInputDevice8" #encoding "::GetDeviceState", reshade::hooks::vtable_from_instance(device), 9, &IDirectInputDevice8##encoding##_GetDeviceState); \
				reshade::hooks::install("IDirectInputDevice8" #encoding "::GetDeviceData", reshade::hooks::vtable_from_instance(device), 10, &IDirectInputDevice8##encoding##_GetDeviceData); \
			} \
		} \
		else \
		{ \
			reshade::log::message(reshade::log::level::warning, "IDirectInput8" #encoding "::CreateDevice failed with error code %s.", reshade::log::hr_to_string(hr).c_str()); \
		} \
		return hr; \
	}

IDirectInput8_CreateDevice_Impl(3, A)
IDirectInput8_CreateDevice_Impl(3, W)

extern "C" HRESULT WINAPI DirectInput8Create(HINSTANCE hinst, DWORD dwVersion, REFIID riidltf, LPVOID *ppvOut, LPUNKNOWN pUnkOuter)
{
	reshade::log::message(
		reshade::log::level::info,
		"Redirecting DirectInput8Create(hinst = %p, dwVersion = %x, riidltf = %s, ppvOut = %p, pUnkOuter = %p) ...",
		hinst, dwVersion, reshade::log::iid_to_string(riidltf).c_str(), ppvOut, pUnkOuter);

	const HRESULT hr = reshade::hooks::call(DirectInput8Create)(hinst, dwVersion, riidltf, ppvOut, pUnkOuter);
	if (FAILED(hr))
	{
		reshade::log::message(reshade::log::level::warning, "DirectInput8Create failed with error code %s.", reshade::log::hr_to_string(hr).c_str());
		return hr;
	}

	IUnknown *const factory = static_cast<IUnknown *>(*ppvOut);

	if (riidltf == IID_IDirectInput8W)
		reshade::hooks::install("IDirectInput8W::CreateDevice", reshade::hooks::vtable_from_instance(static_cast<IDirectInput8W *>(factory)), 3, &IDirectInput8W_CreateDevice);
	if (riidltf == IID_IDirectInput8A)
		reshade::hooks::install("IDirectInput8A::CreateDevice", reshade::hooks::vtable_from_instance(static_cast<IDirectInput8A *>(factory)), 3, &IDirectInput8A_CreateDevice);

	return hr;
}

extern "C" LPCDIDATAFORMAT WINAPI GetdfDIJoystick()
{
	return reshade::hooks::call(GetdfDIJoystick)();
}
