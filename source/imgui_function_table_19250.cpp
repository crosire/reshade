/*
 * Copyright (C) 2021 Patrick Mours
 * Copyright (C) 2014-2025 Omar Cornut
 * SPDX-License-Identifier: BSD-3-Clause OR MIT
 */

#if defined(RESHADE_API_LIBRARY_EXPORT) && RESHADE_GUI && RESHADE_ADDON >= 2

#include <new>
#include "imgui_function_table_19250.hpp"

namespace
{
	auto convert_draw_flags(ImDrawFlags old_flags) -> ImDrawFlags
	{
		ImDrawFlags new_flags = old_flags & 0xFFFFFFFE;
		if (old_flags & (1 << 0)) // ImDrawFlags_Closed
			new_flags |= 1 << 9;
		return new_flags;
	}
	auto convert_style_col(ImGuiCol old_value) -> ImGuiCol
	{
		if (old_value <= 18) // ImGuiCol_CheckMark
			return old_value;
		else
			return old_value + 1;
	}
	auto convert_color_edit_flags(ImGuiColorEditFlags old_flags) -> ImGuiColorEditFlags
	{
		ImGuiColorEditFlags new_flags = old_flags & 0xE7FEC7FF;
		if (old_flags & (1 << 11)) // ImGuiColorEditFlags_AlphaOpaque
			new_flags |= 1 << 12;
		if (old_flags & (1 << 12)) // ImGuiColorEditFlags_AlphaNoBg
			new_flags |= 1 << 13;
		if (old_flags & (1 << 13)) // ImGuiColorEditFlags_AlphaPreviewHalf
			new_flags |= 1 << 14;
		if (old_flags & (1 << 16)) // ImGuiColorEditFlags_AlphaBar
			new_flags |= 1 << 18;
		if (old_flags & (1 << 27)) // ImGuiColorEditFlags_InputRGB
			new_flags |= 1 << 28;
		if (old_flags & (1 << 28)) // ImGuiColorEditFlags_InputHSV
			new_flags |= 1 << 29;
		return new_flags;
	}
	auto convert_multi_select_flags(ImGuiMultiSelectFlags old_flags) -> ImGuiMultiSelectFlags
	{
		ImGuiMultiSelectFlags new_flags = old_flags & 0xFFFFBFFF;
		if (old_flags & (1 << 14)) // ImGuiMultiSelectFlags_SelectOnClickRelease
			new_flags |= 1 << 15;
		return new_flags;
	}
	auto convert_style_var(ImGuiStyleVar old_value) -> ImGuiStyleVar
	{
		if (old_value <= 22) // ImGuiStyleVar_GrabRounding
			return old_value;
		if (old_value <= 33) // ImGuiStyleVar_TreeLinesRounding
			return old_value + 1;
		if (old_value <= 35) // ImGuiStyleVar_SelectableTextAlign
			return old_value + 4;
		else
			return old_value + 5;
	}

	void convert(const imgui_io_19310 &new_io, imgui_io_19250 &old_io)
	{
		old_io.ConfigFlags = new_io.ConfigFlags;
		old_io.BackendFlags = new_io.BackendFlags;
		old_io.DisplaySize = new_io.DisplaySize;
		old_io.DisplayFramebufferScale = new_io.DisplayFramebufferScale;
		old_io.DeltaTime = new_io.DeltaTime;
		old_io.IniSavingRate = new_io.IniSavingRate;
		old_io.IniFilename = new_io.IniFilename;
		old_io.LogFilename = new_io.LogFilename;
		old_io.UserData = new_io.UserData;

		old_io.Fonts = new_io.Fonts;
		old_io.FontDefault = new_io.FontDefault;
		old_io.FontAllowUserScaling = new_io.FontAllowUserScaling;

		old_io.ConfigNavSwapGamepadButtons = new_io.ConfigNavSwapGamepadButtons;
		old_io.ConfigNavMoveSetMousePos = new_io.ConfigNavMoveSetMousePos;
		old_io.ConfigNavCaptureKeyboard = new_io.ConfigNavCaptureKeyboard;
		old_io.ConfigNavEscapeClearFocusItem = new_io.ConfigNavEscapeClearFocusItem;
		old_io.ConfigNavEscapeClearFocusWindow = new_io.ConfigNavEscapeClearFocusWindow;
		old_io.ConfigNavCursorVisibleAuto = new_io.ConfigNavCursorVisibleAuto;
		old_io.ConfigNavCursorVisibleAlways = new_io.ConfigNavCursorVisibleAlways;

		old_io.ConfigDockingNoSplit = new_io.ConfigDockingNoSplit;
		old_io.ConfigDockingNoDockingOver = new_io.ConfigDockingNoDockingOver;
		old_io.ConfigDockingWithShift = new_io.ConfigDockingWithShift;
		old_io.ConfigDockingAlwaysTabBar = new_io.ConfigDockingAlwaysTabBar;
		old_io.ConfigDockingTransparentPayload = new_io.ConfigDockingTransparentPayload;

		old_io.ConfigViewportsNoAutoMerge = new_io.ConfigViewportsNoAutoMerge;
		old_io.ConfigViewportsNoTaskBarIcon = new_io.ConfigViewportsNoTaskBarIcon;
		old_io.ConfigViewportsNoDecoration = new_io.ConfigViewportsNoDecoration;
		old_io.ConfigViewportsNoDefaultParent = new_io.ConfigViewportsNoDefaultParent;
		old_io.ConfigViewportsPlatformFocusSetsImGuiFocus = new_io.ConfigViewportsPlatformFocusSetsImGuiFocus;

		old_io.ConfigDpiScaleFonts = new_io.ConfigDpiScaleFonts;
		old_io.ConfigDpiScaleViewports = new_io.ConfigDpiScaleViewports;

		old_io.MouseDrawCursor = new_io.MouseDrawCursor;
		old_io.ConfigMacOSXBehaviors = new_io.ConfigMacOSXBehaviors;
		old_io.ConfigInputTrickleEventQueue = new_io.ConfigInputTrickleEventQueue;
		old_io.ConfigInputTextCursorBlink = new_io.ConfigInputTextCursorBlink;
		old_io.ConfigInputTextEnterKeepActive = new_io.ConfigInputTextEnterKeepActive;
		old_io.ConfigDragClickToInputText = new_io.ConfigDragClickToInputText;
		old_io.ConfigWindowsResizeFromEdges = new_io.ConfigWindowsResizeFromEdges;
		old_io.ConfigWindowsMoveFromTitleBarOnly = new_io.ConfigWindowsMoveFromTitleBarOnly;
		old_io.ConfigWindowsCopyContentsWithCtrlC = new_io.ConfigWindowsCopyContentsWithCtrlC;
		old_io.ConfigScrollbarScrollByPage = new_io.ConfigScrollbarScrollByPage;
		old_io.ConfigMemoryCompactTimer = new_io.ConfigMemoryCompactTimer;

		old_io.MouseDoubleClickTime = new_io.MouseDoubleClickTime;
		old_io.MouseDoubleClickMaxDist = new_io.MouseDoubleClickMaxDist;
		old_io.MouseDragThreshold = new_io.MouseDragThreshold;
		old_io.KeyRepeatDelay = new_io.KeyRepeatDelay;
		old_io.KeyRepeatRate = new_io.KeyRepeatRate;

		old_io.ConfigErrorRecovery = new_io.ConfigErrorRecovery;
		old_io.ConfigErrorRecoveryEnableAssert = new_io.ConfigErrorRecoveryEnableAssert;
		old_io.ConfigErrorRecoveryEnableDebugLog = new_io.ConfigErrorRecoveryEnableDebugLog;
		old_io.ConfigErrorRecoveryEnableTooltip = new_io.ConfigErrorRecoveryEnableTooltip;

		old_io.ConfigDebugIsDebuggerPresent = new_io.ConfigDebugIsDebuggerPresent;

		old_io.ConfigDebugHighlightIdConflicts = new_io.ConfigDebugHighlightIdConflicts;
		old_io.ConfigDebugHighlightIdConflictsShowItemPicker = new_io.ConfigDebugHighlightIdConflictsShowItemPicker;

		old_io.ConfigDebugBeginReturnValueOnce = new_io.ConfigDebugBeginReturnValueOnce;
		old_io.ConfigDebugBeginReturnValueLoop = new_io.ConfigDebugBeginReturnValueLoop;

		old_io.ConfigDebugIgnoreFocusLoss = new_io.ConfigDebugIgnoreFocusLoss;

		old_io.ConfigDebugIniSettings = new_io.ConfigDebugIniSettings;

		old_io.BackendPlatformName = new_io.BackendPlatformName;
		old_io.BackendRendererName = new_io.BackendRendererName;
		old_io.BackendPlatformUserData = new_io.BackendPlatformUserData;
		old_io.BackendRendererUserData = new_io.BackendRendererUserData;
		old_io.BackendLanguageUserData = new_io.BackendLanguageUserData;

		old_io.WantCaptureMouse = new_io.WantCaptureMouse;
		old_io.WantCaptureKeyboard = new_io.WantCaptureKeyboard;
		old_io.WantTextInput = new_io.WantTextInput;
		old_io.WantSetMousePos = new_io.WantSetMousePos;
		old_io.WantSaveIniSettings = new_io.WantSaveIniSettings;
		old_io.NavActive = new_io.NavActive;
		old_io.NavVisible = new_io.NavVisible;
		old_io.Framerate = new_io.Framerate;
		old_io.MetricsRenderVertices = new_io.MetricsRenderVertices;
		old_io.MetricsRenderIndices = new_io.MetricsRenderIndices;
		old_io.MetricsRenderWindows = new_io.MetricsRenderWindows;
		old_io.MetricsActiveWindows = new_io.MetricsActiveWindows;
		old_io.MouseDelta = new_io.MouseDelta;

		old_io.Ctx = new_io.Ctx;

		old_io.MousePos = new_io.MousePos;
		for (int i = 0; i < 5; ++i)
			old_io.MouseDown[i] = new_io.MouseDown[i];
		old_io.MouseWheel = new_io.MouseWheel;
		old_io.MouseWheelH = new_io.MouseWheelH;
		old_io.MouseSource = new_io.MouseSource;
		old_io.MouseHoveredViewport = new_io.MouseHoveredViewport;
		old_io.KeyCtrl = new_io.KeyCtrl;
		old_io.KeyShift = new_io.KeyShift;
		old_io.KeyAlt = new_io.KeyAlt;
		old_io.KeySuper = new_io.KeySuper;
	}

	void convert(const imgui_style_19310 &new_style, imgui_style_19250 &old_style)
	{
		old_style.FontSizeBase = new_style.FontSizeBase;
		old_style.FontScaleMain = new_style.FontScaleMain;
		old_style.FontScaleDpi = new_style.FontScaleDpi;

		old_style.Alpha = new_style.Alpha;
		old_style.DisabledAlpha = new_style.DisabledAlpha;
		old_style.WindowPadding = new_style.WindowPadding;
		old_style.WindowRounding = new_style.WindowRounding;
		old_style.WindowBorderSize = new_style.WindowBorderSize;
		old_style.WindowBorderHoverPadding = new_style.WindowBorderHoverPadding;
		old_style.WindowMinSize = new_style.WindowMinSize;
		old_style.WindowTitleAlign = new_style.WindowTitleAlign;
		old_style.WindowMenuButtonPosition = new_style.WindowMenuButtonPosition;
		old_style.ChildRounding = new_style.ChildRounding;
		old_style.ChildBorderSize = new_style.ChildBorderSize;
		old_style.PopupRounding = new_style.PopupRounding;
		old_style.PopupBorderSize = new_style.PopupBorderSize;
		old_style.FramePadding = new_style.FramePadding;
		old_style.FrameRounding = new_style.FrameRounding;
		old_style.FrameBorderSize = new_style.FrameBorderSize;
		old_style.ItemSpacing = new_style.ItemSpacing;
		old_style.ItemInnerSpacing = new_style.ItemInnerSpacing;
		old_style.CellPadding = new_style.CellPadding;
		old_style.TouchExtraPadding = new_style.TouchExtraPadding;
		old_style.IndentSpacing = new_style.IndentSpacing;
		old_style.ColumnsMinSpacing = new_style.ColumnsMinSpacing;
		old_style.ScrollbarSize = new_style.ScrollbarSize;
		old_style.ScrollbarRounding = new_style.ScrollbarRounding;
		old_style.ScrollbarPadding = new_style.ScrollbarPadding;
		old_style.GrabMinSize = new_style.GrabMinSize;
		old_style.GrabRounding = new_style.GrabRounding;
		old_style.LogSliderDeadzone = new_style.LogSliderDeadzone;
		old_style.ImageBorderSize = new_style.ImageBorderSize;
		old_style.TabRounding = new_style.TabRounding;
		old_style.TabBorderSize = new_style.TabBorderSize;
		old_style.TabMinWidthBase = new_style.TabMinWidthBase;
		old_style.TabMinWidthShrink = new_style.TabMinWidthShrink;
		old_style.TabCloseButtonMinWidthSelected = new_style.TabCloseButtonMinWidthSelected;
		old_style.TabCloseButtonMinWidthUnselected = new_style.TabCloseButtonMinWidthUnselected;
		old_style.TabBarBorderSize = new_style.TabBarBorderSize;
		old_style.TabBarOverlineSize = new_style.TabBarOverlineSize;
		old_style.TableAngledHeadersAngle = new_style.TableAngledHeadersAngle;
		old_style.TableAngledHeadersTextAlign = new_style.TableAngledHeadersTextAlign;
		old_style.TreeLinesFlags = new_style.TreeLinesFlags;
		old_style.TreeLinesSize = new_style.TreeLinesSize;
		old_style.TreeLinesRounding = new_style.TreeLinesRounding;
		old_style.DragDropTargetRounding = new_style.DragDropTargetRounding;
		old_style.DragDropTargetBorderSize = new_style.DragDropTargetBorderSize;
		old_style.DragDropTargetPadding = new_style.DragDropTargetPadding;
		old_style.ColorButtonPosition = new_style.ColorButtonPosition;
		old_style.ButtonTextAlign = new_style.ButtonTextAlign;
		old_style.SelectableTextAlign = new_style.SelectableTextAlign;
		old_style.SeparatorTextBorderSize = new_style.SeparatorTextBorderSize;
		old_style.SeparatorTextAlign = new_style.SeparatorTextAlign;
		old_style.SeparatorTextPadding = new_style.SeparatorTextPadding;
		old_style.DisplayWindowPadding = new_style.DisplayWindowPadding;
		old_style.DisplaySafeAreaPadding = new_style.DisplaySafeAreaPadding;
		old_style.DockingNodeHasCloseButton = new_style.DockingNodeHasCloseButton;
		old_style.DockingSeparatorSize = new_style.DockingSeparatorSize;
		old_style.MouseCursorScale = new_style.MouseCursorScale;
		old_style.AntiAliasedLines = new_style.AntiAliasedLines;
		old_style.AntiAliasedLinesUseTex = new_style.AntiAliasedLineEnds;
		old_style.AntiAliasedFill = new_style.AntiAliasedFill;
		old_style.CurveTessellationTol = new_style.CurveTessellationMaxError;
		old_style.CircleTessellationMaxError = new_style.CircleTessellationMaxError;

		for (ImGuiCol i = 0; i < 62; ++i)
			old_style.Colors[i] = new_style.Colors[convert_style_col(i)];

		old_style.HoverStationaryDelay = new_style.HoverStationaryDelay;
		old_style.HoverDelayShort = new_style.HoverDelayShort;
		old_style.HoverDelayNormal = new_style.HoverDelayNormal;
		old_style.HoverFlagsForTooltipMouse = new_style.HoverFlagsForTooltipMouse;
		old_style.HoverFlagsForTooltipNav = new_style.HoverFlagsForTooltipNav;
		old_style.AntiAliasedLinesUseTex = new_style.AntiAliasedLines; // Obsolete since 1.93, anti-aliased lines always use textures now
		old_style.CurveTessellationTol = new_style.CurveTessellationMaxError * new_style.CurveTessellationMaxError; // Obsolete since 1.93, replaced with 'CurveTessellationMaxError' (in pixels instead of pixels squared)
	}

	void convert(const imgui_list_clipper_19310 &new_clipper, imgui_list_clipper_19250 &old_clipper)
	{
		old_clipper.Ctx = new_clipper.Ctx;
		old_clipper.DisplayStart = new_clipper.DisplayStart;
		old_clipper.DisplayEnd = new_clipper.DisplayEnd;
		old_clipper.ItemsCount = new_clipper.ItemsCount;
		old_clipper.ItemsHeight = new_clipper.ItemsHeight;
		old_clipper.StartPosY = new_clipper.StartPosY;
		old_clipper.StartSeekOffsetY = new_clipper.StartSeekOffsetY;
		old_clipper.Flags = new_clipper.Flags;
	}
	void convert(const imgui_list_clipper_19250 &old_clipper, imgui_list_clipper_19310 &new_clipper)
	{
		new_clipper.Ctx = old_clipper.Ctx;
		new_clipper.DisplayStart = old_clipper.DisplayStart;
		new_clipper.DisplayEnd = old_clipper.DisplayEnd;
		new_clipper.ItemsCount = old_clipper.ItemsCount;
		new_clipper.ItemsHeight = old_clipper.ItemsHeight;
		new_clipper.StartPosY = old_clipper.StartPosY;
		new_clipper.StartSeekOffsetY = old_clipper.StartSeekOffsetY;
		new_clipper.Flags = old_clipper.Flags;
		new_clipper.UserIndex = {};
	}

	// ImGui keeps a pointer back to the clipper between 'Begin()' and 'End()' (in 'ImGuiListClipperData::ListClipper'), so the converted clipper has to keep the same address during that time.
	// It is therefore allocated on the heap and stored in the 'TempData' member of the old clipper (which older function tables pass along unchanged), while it keeps the actual 'TempData' itself.
	auto acquire_list_clipper(imgui_list_clipper_19250 &old_clipper) -> imgui_list_clipper_19310 *
	{
		const auto new_clipper = old_clipper.TempData ? static_cast<imgui_list_clipper_19310 *>(old_clipper.TempData) : new imgui_list_clipper_19310();
		convert(old_clipper, *new_clipper);
		return new_clipper;
	}
	void release_list_clipper(imgui_list_clipper_19310 *new_clipper, imgui_list_clipper_19250 &old_clipper)
	{
		convert(*new_clipper, old_clipper);
		if (new_clipper->TempData)
		{
			old_clipper.TempData = new_clipper;
		}
		else
		{
			old_clipper.TempData = nullptr;
			delete new_clipper;
		}
	}

	// 1.93 encodes the mouse button in popup flags as '(button + 1) << 2' (with 0 meaning the right mouse button), whereas before the lower bits were the button index
	auto convert_popup_flags(ImGuiPopupFlags old_flags) -> ImGuiPopupFlags
	{
		return old_flags & ~0x1F;
	}
	auto convert_popup_flags_with_mouse_button(ImGuiPopupFlags old_flags) -> ImGuiPopupFlags
	{
		return (old_flags & ~0x1F) | (((old_flags & 0x1F) + 1) << 2);
	}

	// 1.93 added 'ID', 'EventActivated' and reordered members of the data passed to input text callbacks, so callbacks of old add-ons are called through a thunk that converts it
	struct imgui_input_text_callback_data_19250
	{
		ImGuiContext *Ctx;
		ImGuiInputTextFlags EventFlag;
		ImGuiInputTextFlags Flags;
		void *UserData;

		ImWchar EventChar;
		ImGuiKey EventKey;
		char *Buf;
		int BufTextLen;
		int BufSize;
		bool BufDirty;
		int CursorPos;
		int SelectionStart;
		int SelectionEnd;
	};

	struct input_text_callback_19250
	{
		ImGuiInputTextCallback callback;
		void *user_data;
	};

	int input_text_callback_thunk_19250(ImGuiInputTextCallbackData *new_data)
	{
		const auto &old_callback = *static_cast<const input_text_callback_19250 *>(new_data->UserData);

		imgui_input_text_callback_data_19250 old_data;
		old_data.Ctx = new_data->Ctx;
		old_data.EventFlag = new_data->EventFlag;
		old_data.Flags = new_data->Flags;
		old_data.UserData = old_callback.user_data;
		old_data.EventChar = new_data->EventChar;
		old_data.EventKey = new_data->EventKey;
		old_data.Buf = new_data->Buf;
		old_data.BufTextLen = new_data->BufTextLen;
		old_data.BufSize = new_data->BufSize;
		old_data.BufDirty = new_data->BufDirty;
		old_data.CursorPos = new_data->CursorPos;
		old_data.SelectionStart = new_data->SelectionStart;
		old_data.SelectionEnd = new_data->SelectionEnd;

		const int result = old_callback.callback(reinterpret_cast<ImGuiInputTextCallbackData *>(&old_data));

		// Write back the members callbacks may change
		new_data->EventChar = old_data.EventChar;
		new_data->Buf = old_data.Buf;
		new_data->BufTextLen = old_data.BufTextLen;
		new_data->BufDirty = old_data.BufDirty;
		new_data->CursorPos = old_data.CursorPos;
		new_data->SelectionStart = old_data.SelectionStart;
		new_data->SelectionEnd = old_data.SelectionEnd;

		return result;
	}

	// 1.93 added a 'PlatformIconData' member at the end of 'ImGuiWindowClass', so copy the structure of old add-ons into one that has it
	auto convert_window_class(const ImGuiWindowClass &old_window_class) -> ImGuiWindowClass
	{
		ImGuiWindowClass new_window_class;
		new_window_class.ClassId = old_window_class.ClassId;
		new_window_class.ParentViewportId = old_window_class.ParentViewportId;
		new_window_class.FocusRouteParentWindowId = old_window_class.FocusRouteParentWindowId;
		new_window_class.ViewportFlagsOverrideSet = old_window_class.ViewportFlagsOverrideSet;
		new_window_class.ViewportFlagsOverrideClear = old_window_class.ViewportFlagsOverrideClear;
		new_window_class.TabItemFlagsOverrideSet = old_window_class.TabItemFlagsOverrideSet;
		new_window_class.DockNodeFlagsOverrideSet = old_window_class.DockNodeFlagsOverrideSet;
		new_window_class.DockingAlwaysTabBar = old_window_class.DockingAlwaysTabBar;
		new_window_class.DockingAllowUnclassed = old_window_class.DockingAllowUnclassed;
		return new_window_class;
	}
}

const imgui_function_table_19250 init_imgui_function_table_19250() { return {
	[]() -> imgui_io_19250 & {
		static imgui_io_19250 io = {};
		convert(g_imgui_function_table_19310.GetIO(), io);
		return io;
	},
	[]() -> imgui_style_19250 & {
		static imgui_style_19250 style = {};
		convert(g_imgui_function_table_19310.GetStyle(), style);
		return style;
	},
	g_imgui_function_table_19310.GetVersion,
	g_imgui_function_table_19310.Begin,
	g_imgui_function_table_19310.End,
	g_imgui_function_table_19310.BeginChild,
	g_imgui_function_table_19310.BeginChild2,
	g_imgui_function_table_19310.EndChild,
	g_imgui_function_table_19310.IsWindowAppearing,
	g_imgui_function_table_19310.IsWindowCollapsed,
	g_imgui_function_table_19310.IsWindowFocused,
	g_imgui_function_table_19310.IsWindowHovered,
	g_imgui_function_table_19310.GetWindowDrawList,
	g_imgui_function_table_19310.GetWindowDpiScale,
	g_imgui_function_table_19310.GetWindowPos,
	g_imgui_function_table_19310.GetWindowSize,
	g_imgui_function_table_19310.GetWindowWidth,
	g_imgui_function_table_19310.GetWindowHeight,
	g_imgui_function_table_19310.SetNextWindowPos,
	g_imgui_function_table_19310.SetNextWindowSize,
	g_imgui_function_table_19310.SetNextWindowSizeConstraints,
	g_imgui_function_table_19310.SetNextWindowContentSize,
	g_imgui_function_table_19310.SetNextWindowCollapsed,
	g_imgui_function_table_19310.SetNextWindowFocus,
	g_imgui_function_table_19310.SetNextWindowScroll,
	g_imgui_function_table_19310.SetNextWindowBgAlpha,
	g_imgui_function_table_19310.SetWindowPos,
	g_imgui_function_table_19310.SetWindowSize,
	g_imgui_function_table_19310.SetWindowCollapsed,
	g_imgui_function_table_19310.SetWindowFocus,
	g_imgui_function_table_19310.SetWindowPos2,
	g_imgui_function_table_19310.SetWindowSize2,
	g_imgui_function_table_19310.SetWindowCollapsed2,
	g_imgui_function_table_19310.SetWindowFocus2,
	g_imgui_function_table_19310.GetScrollX,
	g_imgui_function_table_19310.GetScrollY,
	g_imgui_function_table_19310.SetScrollX,
	g_imgui_function_table_19310.SetScrollY,
	g_imgui_function_table_19310.GetScrollMaxX,
	g_imgui_function_table_19310.GetScrollMaxY,
	g_imgui_function_table_19310.SetScrollHereX,
	g_imgui_function_table_19310.SetScrollHereY,
	g_imgui_function_table_19310.SetScrollFromPosX,
	g_imgui_function_table_19310.SetScrollFromPosY,
	g_imgui_function_table_19310.PushFont,
	g_imgui_function_table_19310.PopFont,
	g_imgui_function_table_19310.GetFont,
	g_imgui_function_table_19310.GetFontSize,
	g_imgui_function_table_19310.GetFontBaked,
	[](ImGuiCol idx, ImU32 col) -> void { g_imgui_function_table_19310.PushStyleColor(convert_style_col(idx), col); },
	[](ImGuiCol idx, const ImVec4 &col) -> void { g_imgui_function_table_19310.PushStyleColor2(convert_style_col(idx), col); },
	g_imgui_function_table_19310.PopStyleColor,
	[](ImGuiStyleVar idx, float val) -> void { g_imgui_function_table_19310.PushStyleVar(convert_style_var(idx), val); },
	[](ImGuiStyleVar idx, const ImVec2 &val) -> void { g_imgui_function_table_19310.PushStyleVar2(convert_style_var(idx), val); },
	[](ImGuiStyleVar idx, float val_x) -> void { g_imgui_function_table_19310.PushStyleVarX(convert_style_var(idx), val_x); },
	[](ImGuiStyleVar idx, float val_y) -> void { g_imgui_function_table_19310.PushStyleVarY(convert_style_var(idx), val_y); },
	g_imgui_function_table_19310.PopStyleVar,
	g_imgui_function_table_19310.PushItemFlag,
	g_imgui_function_table_19310.PopItemFlag,
	g_imgui_function_table_19310.PushItemWidth,
	g_imgui_function_table_19310.PopItemWidth,
	g_imgui_function_table_19310.SetNextItemWidth,
	g_imgui_function_table_19310.CalcItemWidth,
	g_imgui_function_table_19310.PushTextWrapPos,
	g_imgui_function_table_19310.PopTextWrapPos,
	g_imgui_function_table_19310.GetFontTexUvWhitePixel,
	[](ImGuiCol idx, float alpha_mul) -> ImU32 { return g_imgui_function_table_19310.GetColorU32(convert_style_col(idx), alpha_mul); },
	g_imgui_function_table_19310.GetColorU322,
	g_imgui_function_table_19310.GetColorU323,
	[](ImGuiCol idx) -> const ImVec4 & { return g_imgui_function_table_19310.GetStyleColorVec4(convert_style_col(idx)); },
	g_imgui_function_table_19310.GetCursorScreenPos,
	g_imgui_function_table_19310.SetCursorScreenPos,
	g_imgui_function_table_19310.GetContentRegionAvail,
	g_imgui_function_table_19310.GetCursorPos,
	g_imgui_function_table_19310.GetCursorPosX,
	g_imgui_function_table_19310.GetCursorPosY,
	g_imgui_function_table_19310.SetCursorPos,
	g_imgui_function_table_19310.SetCursorPosX,
	g_imgui_function_table_19310.SetCursorPosY,
	g_imgui_function_table_19310.GetCursorStartPos,
	g_imgui_function_table_19310.Separator,
	g_imgui_function_table_19310.SameLine,
	g_imgui_function_table_19310.NewLine,
	g_imgui_function_table_19310.Spacing,
	g_imgui_function_table_19310.Dummy,
	g_imgui_function_table_19310.Indent,
	g_imgui_function_table_19310.Unindent,
	g_imgui_function_table_19310.BeginGroup,
	g_imgui_function_table_19310.EndGroup,
	g_imgui_function_table_19310.AlignTextToFramePadding,
	g_imgui_function_table_19310.GetTextLineHeight,
	g_imgui_function_table_19310.GetTextLineHeightWithSpacing,
	g_imgui_function_table_19310.GetFrameHeight,
	g_imgui_function_table_19310.GetFrameHeightWithSpacing,
	g_imgui_function_table_19310.PushID,
	g_imgui_function_table_19310.PushID2,
	g_imgui_function_table_19310.PushID3,
	g_imgui_function_table_19310.PushID4,
	g_imgui_function_table_19310.PopID,
	g_imgui_function_table_19310.GetID,
	g_imgui_function_table_19310.GetID2,
	g_imgui_function_table_19310.GetID3,
	g_imgui_function_table_19310.GetID4,
	g_imgui_function_table_19310.TextUnformatted,
	g_imgui_function_table_19310.TextV,
	g_imgui_function_table_19310.TextColoredV,
	g_imgui_function_table_19310.TextDisabledV,
	g_imgui_function_table_19310.TextWrappedV,
	g_imgui_function_table_19310.LabelTextV,
	g_imgui_function_table_19310.BulletTextV,
	g_imgui_function_table_19310.SeparatorText,
	g_imgui_function_table_19310.Button,
	g_imgui_function_table_19310.SmallButton,
	g_imgui_function_table_19310.InvisibleButton,
	g_imgui_function_table_19310.ArrowButton,
	g_imgui_function_table_19310.Checkbox,
	g_imgui_function_table_19310.CheckboxFlags,
	g_imgui_function_table_19310.CheckboxFlags2,
	g_imgui_function_table_19310.RadioButton,
	g_imgui_function_table_19310.RadioButton2,
	g_imgui_function_table_19310.ProgressBar,
	g_imgui_function_table_19310.Bullet,
	g_imgui_function_table_19310.TextLink,
	g_imgui_function_table_19310.TextLinkOpenURL,
	g_imgui_function_table_19310.Image,
	g_imgui_function_table_19310.ImageWithBg,
	g_imgui_function_table_19310.ImageButton,
	g_imgui_function_table_19310.BeginCombo,
	g_imgui_function_table_19310.EndCombo,
	g_imgui_function_table_19310.Combo,
	g_imgui_function_table_19310.Combo2,
	g_imgui_function_table_19310.Combo3,
	g_imgui_function_table_19310.DragFloat,
	g_imgui_function_table_19310.DragFloat2,
	g_imgui_function_table_19310.DragFloat3,
	g_imgui_function_table_19310.DragFloat4,
	g_imgui_function_table_19310.DragFloatRange2,
	g_imgui_function_table_19310.DragInt,
	g_imgui_function_table_19310.DragInt2,
	g_imgui_function_table_19310.DragInt3,
	g_imgui_function_table_19310.DragInt4,
	g_imgui_function_table_19310.DragIntRange2,
	g_imgui_function_table_19310.DragScalar,
	g_imgui_function_table_19310.DragScalarN,
	g_imgui_function_table_19310.SliderFloat,
	g_imgui_function_table_19310.SliderFloat2,
	g_imgui_function_table_19310.SliderFloat3,
	g_imgui_function_table_19310.SliderFloat4,
	g_imgui_function_table_19310.SliderAngle,
	g_imgui_function_table_19310.SliderInt,
	g_imgui_function_table_19310.SliderInt2,
	g_imgui_function_table_19310.SliderInt3,
	g_imgui_function_table_19310.SliderInt4,
	g_imgui_function_table_19310.SliderScalar,
	g_imgui_function_table_19310.SliderScalarN,
	g_imgui_function_table_19310.VSliderFloat,
	g_imgui_function_table_19310.VSliderInt,
	g_imgui_function_table_19310.VSliderScalar,
	[](const char *label, char *buf, size_t buf_size, ImGuiInputTextFlags flags, ImGuiInputTextCallback callback, void *user_data) -> bool {
		if (callback == nullptr)
			return g_imgui_function_table_19310.InputText(label, buf, buf_size, flags, nullptr, user_data);
		input_text_callback_19250 old_callback = { callback, user_data };
		return g_imgui_function_table_19310.InputText(label, buf, buf_size, flags, input_text_callback_thunk_19250, &old_callback);
	},
	[](const char *label, char *buf, size_t buf_size, const ImVec2 &size, ImGuiInputTextFlags flags, ImGuiInputTextCallback callback, void *user_data) -> bool {
		if (callback == nullptr)
			return g_imgui_function_table_19310.InputTextMultiline(label, buf, buf_size, size, flags, nullptr, user_data);
		input_text_callback_19250 old_callback = { callback, user_data };
		return g_imgui_function_table_19310.InputTextMultiline(label, buf, buf_size, size, flags, input_text_callback_thunk_19250, &old_callback);
	},
	[](const char *label, const char *hint, char *buf, size_t buf_size, ImGuiInputTextFlags flags, ImGuiInputTextCallback callback, void *user_data) -> bool {
		if (callback == nullptr)
			return g_imgui_function_table_19310.InputTextWithHint(label, hint, buf, buf_size, flags, nullptr, user_data);
		input_text_callback_19250 old_callback = { callback, user_data };
		return g_imgui_function_table_19310.InputTextWithHint(label, hint, buf, buf_size, flags, input_text_callback_thunk_19250, &old_callback);
	},
	g_imgui_function_table_19310.InputFloat,
	g_imgui_function_table_19310.InputFloat2,
	g_imgui_function_table_19310.InputFloat3,
	g_imgui_function_table_19310.InputFloat4,
	g_imgui_function_table_19310.InputInt,
	g_imgui_function_table_19310.InputInt2,
	g_imgui_function_table_19310.InputInt3,
	g_imgui_function_table_19310.InputInt4,
	g_imgui_function_table_19310.InputDouble,
	g_imgui_function_table_19310.InputScalar,
	g_imgui_function_table_19310.InputScalarN,
	[](const char *label, float col[3], ImGuiColorEditFlags flags) -> bool { return g_imgui_function_table_19310.ColorEdit3(label, col, convert_color_edit_flags(flags)); },
	[](const char *label, float col[4], ImGuiColorEditFlags flags) -> bool { return g_imgui_function_table_19310.ColorEdit4(label, col, convert_color_edit_flags(flags)); },
	[](const char *label, float col[3], ImGuiColorEditFlags flags) -> bool { return g_imgui_function_table_19310.ColorPicker3(label, col, convert_color_edit_flags(flags)); },
	[](const char *label, float col[4], ImGuiColorEditFlags flags, const float *ref_col) -> bool { return g_imgui_function_table_19310.ColorPicker4(label, col, convert_color_edit_flags(flags), ref_col); },
	[](const char *desc_id, const ImVec4 &col, ImGuiColorEditFlags flags, const ImVec2 &size) -> bool { return g_imgui_function_table_19310.ColorButton(desc_id, col, convert_color_edit_flags(flags), size); },
	// 'SetColorEditOptions' is obsolete since 1.92.9, it filled in missing options with the defaults and then set 'io.ConfigColorEditFlags'
	[](ImGuiColorEditFlags flags) -> void {
		flags = convert_color_edit_flags(flags);
		if ((flags & ImGuiColorEditFlags_DisplayMask_) == 0)
			flags |= ImGuiColorEditFlags_DefaultOptions_ & ImGuiColorEditFlags_DisplayMask_;
		if ((flags & ImGuiColorEditFlags_DataTypeMask_) == 0)
			flags |= ImGuiColorEditFlags_DefaultOptions_ & ImGuiColorEditFlags_DataTypeMask_;
		if ((flags & ImGuiColorEditFlags_PickerMask_) == 0)
			flags |= ImGuiColorEditFlags_DefaultOptions_ & ImGuiColorEditFlags_PickerMask_;
		if ((flags & ImGuiColorEditFlags_InputMask_) == 0)
			flags |= ImGuiColorEditFlags_DefaultOptions_ & ImGuiColorEditFlags_InputMask_;
		g_imgui_function_table_19310.GetIO().ConfigColorEditFlags = flags;
	},
	g_imgui_function_table_19310.TreeNode,
	g_imgui_function_table_19310.TreeNodeV,
	g_imgui_function_table_19310.TreeNodeV2,
	g_imgui_function_table_19310.TreeNodeEx,
	g_imgui_function_table_19310.TreeNodeExV,
	g_imgui_function_table_19310.TreeNodeExV2,
	g_imgui_function_table_19310.TreePush,
	g_imgui_function_table_19310.TreePush2,
	g_imgui_function_table_19310.TreePop,
	g_imgui_function_table_19310.GetTreeNodeToLabelSpacing,
	g_imgui_function_table_19310.CollapsingHeader,
	g_imgui_function_table_19310.CollapsingHeader2,
	g_imgui_function_table_19310.SetNextItemOpen,
	g_imgui_function_table_19310.SetNextItemStorageID,
	g_imgui_function_table_19310.Selectable,
	g_imgui_function_table_19310.Selectable2,
	[](ImGuiMultiSelectFlags flags, int selection_size, int items_count) -> ImGuiMultiSelectIO * { return g_imgui_function_table_19310.BeginMultiSelect(convert_multi_select_flags(flags), selection_size, items_count); },
	g_imgui_function_table_19310.EndMultiSelect,
	g_imgui_function_table_19310.SetNextItemSelectionUserData,
	g_imgui_function_table_19310.IsItemToggledSelection,
	g_imgui_function_table_19310.BeginListBox,
	g_imgui_function_table_19310.EndListBox,
	g_imgui_function_table_19310.ListBox,
	g_imgui_function_table_19310.ListBox2,
	g_imgui_function_table_19310.PlotLines,
	g_imgui_function_table_19310.PlotLines2,
	g_imgui_function_table_19310.PlotHistogram,
	g_imgui_function_table_19310.PlotHistogram2,
	g_imgui_function_table_19310.Value,
	g_imgui_function_table_19310.Value2,
	g_imgui_function_table_19310.Value3,
	g_imgui_function_table_19310.Value4,
	g_imgui_function_table_19310.BeginMenuBar,
	g_imgui_function_table_19310.EndMenuBar,
	g_imgui_function_table_19310.BeginMainMenuBar,
	g_imgui_function_table_19310.EndMainMenuBar,
	g_imgui_function_table_19310.BeginMenu,
	g_imgui_function_table_19310.EndMenu,
	g_imgui_function_table_19310.MenuItem,
	g_imgui_function_table_19310.MenuItem2,
	g_imgui_function_table_19310.BeginTooltip,
	g_imgui_function_table_19310.EndTooltip,
	g_imgui_function_table_19310.SetTooltipV,
	g_imgui_function_table_19310.BeginItemTooltip,
	g_imgui_function_table_19310.SetItemTooltipV,
	g_imgui_function_table_19310.BeginPopup,
	g_imgui_function_table_19310.BeginPopupModal,
	g_imgui_function_table_19310.EndPopup,
	[](const char *str_id, ImGuiPopupFlags popup_flags) -> void { g_imgui_function_table_19310.OpenPopup(str_id, convert_popup_flags(popup_flags)); },
	[](ImGuiID id, ImGuiPopupFlags popup_flags) -> void { g_imgui_function_table_19310.OpenPopup2(id, convert_popup_flags(popup_flags)); },
	[](const char *str_id, ImGuiPopupFlags popup_flags) -> void { g_imgui_function_table_19310.OpenPopupOnItemClick(str_id, convert_popup_flags_with_mouse_button(popup_flags)); },
	g_imgui_function_table_19310.CloseCurrentPopup,
	[](const char *str_id, ImGuiPopupFlags popup_flags) -> bool { return g_imgui_function_table_19310.BeginPopupContextItem(str_id, convert_popup_flags_with_mouse_button(popup_flags)); },
	[](const char *str_id, ImGuiPopupFlags popup_flags) -> bool { return g_imgui_function_table_19310.BeginPopupContextWindow(str_id, convert_popup_flags_with_mouse_button(popup_flags)); },
	[](const char *str_id, ImGuiPopupFlags popup_flags) -> bool { return g_imgui_function_table_19310.BeginPopupContextVoid(str_id, convert_popup_flags_with_mouse_button(popup_flags)); },
	[](const char *str_id, ImGuiPopupFlags flags) -> bool { return g_imgui_function_table_19310.IsPopupOpen(str_id, convert_popup_flags(flags)); },
	g_imgui_function_table_19310.BeginTable,
	g_imgui_function_table_19310.EndTable,
	g_imgui_function_table_19310.TableNextRow,
	g_imgui_function_table_19310.TableNextColumn,
	g_imgui_function_table_19310.TableSetColumnIndex,
	g_imgui_function_table_19310.TableSetupColumn,
	g_imgui_function_table_19310.TableSetupScrollFreeze,
	g_imgui_function_table_19310.TableHeader,
	g_imgui_function_table_19310.TableHeadersRow,
	g_imgui_function_table_19310.TableAngledHeadersRow,
	g_imgui_function_table_19310.TableGetSortSpecs,
	g_imgui_function_table_19310.TableGetColumnCount,
	g_imgui_function_table_19310.TableGetColumnIndex,
	g_imgui_function_table_19310.TableGetRowIndex,
	g_imgui_function_table_19310.TableGetColumnName,
	g_imgui_function_table_19310.TableGetColumnFlags,
	g_imgui_function_table_19310.TableSetColumnEnabled,
	g_imgui_function_table_19310.TableGetHoveredColumn,
	g_imgui_function_table_19310.TableSetBgColor,
	g_imgui_function_table_19310.Columns,
	g_imgui_function_table_19310.NextColumn,
	g_imgui_function_table_19310.GetColumnIndex,
	g_imgui_function_table_19310.GetColumnWidth,
	g_imgui_function_table_19310.SetColumnWidth,
	g_imgui_function_table_19310.GetColumnOffset,
	g_imgui_function_table_19310.SetColumnOffset,
	g_imgui_function_table_19310.GetColumnsCount,
	g_imgui_function_table_19310.BeginTabBar,
	g_imgui_function_table_19310.EndTabBar,
	g_imgui_function_table_19310.BeginTabItem,
	g_imgui_function_table_19310.EndTabItem,
	g_imgui_function_table_19310.TabItemButton,
	g_imgui_function_table_19310.SetTabItemClosed,
	[](ImGuiID dockspace_id, const ImVec2 &size, ImGuiDockNodeFlags flags, const ImGuiWindowClass *window_class) -> ImGuiID {
		if (window_class == nullptr)
			return g_imgui_function_table_19310.DockSpace(dockspace_id, size, flags, nullptr);
		const ImGuiWindowClass new_window_class = convert_window_class(*window_class);
		return g_imgui_function_table_19310.DockSpace(dockspace_id, size, flags, &new_window_class);
	},
	g_imgui_function_table_19310.SetNextWindowDockID,
	[](const ImGuiWindowClass *window_class) -> void {
		const ImGuiWindowClass new_window_class = convert_window_class(*window_class);
		g_imgui_function_table_19310.SetNextWindowClass(&new_window_class);
	},
	g_imgui_function_table_19310.GetWindowDockID,
	g_imgui_function_table_19310.IsWindowDocked,
	g_imgui_function_table_19310.BeginDragDropSource,
	g_imgui_function_table_19310.SetDragDropPayload,
	g_imgui_function_table_19310.EndDragDropSource,
	g_imgui_function_table_19310.BeginDragDropTarget,
	g_imgui_function_table_19310.AcceptDragDropPayload,
	g_imgui_function_table_19310.EndDragDropTarget,
	g_imgui_function_table_19310.GetDragDropPayload,
	g_imgui_function_table_19310.BeginDisabled,
	g_imgui_function_table_19310.EndDisabled,
	g_imgui_function_table_19310.PushClipRect,
	g_imgui_function_table_19310.PopClipRect,
	g_imgui_function_table_19310.SetItemDefaultFocus,
	g_imgui_function_table_19310.SetKeyboardFocusHere,
	g_imgui_function_table_19310.SetNavCursorVisible,
	g_imgui_function_table_19310.SetNextItemAllowOverlap,
	g_imgui_function_table_19310.IsItemHovered,
	g_imgui_function_table_19310.IsItemActive,
	g_imgui_function_table_19310.IsItemFocused,
	g_imgui_function_table_19310.IsItemClicked,
	g_imgui_function_table_19310.IsItemVisible,
	g_imgui_function_table_19310.IsItemEdited,
	g_imgui_function_table_19310.IsItemActivated,
	g_imgui_function_table_19310.IsItemDeactivated,
	g_imgui_function_table_19310.IsItemDeactivatedAfterEdit,
	g_imgui_function_table_19310.IsItemToggledOpen,
	g_imgui_function_table_19310.IsAnyItemHovered,
	g_imgui_function_table_19310.IsAnyItemActive,
	g_imgui_function_table_19310.IsAnyItemFocused,
	g_imgui_function_table_19310.GetItemID,
	g_imgui_function_table_19310.GetItemRectMin,
	g_imgui_function_table_19310.GetItemRectMax,
	g_imgui_function_table_19310.GetItemRectSize,
	g_imgui_function_table_19310.GetBackgroundDrawList,
	g_imgui_function_table_19310.GetForegroundDrawList,
	g_imgui_function_table_19310.IsRectVisible,
	g_imgui_function_table_19310.IsRectVisible2,
	g_imgui_function_table_19310.GetTime,
	g_imgui_function_table_19310.GetFrameCount,
	g_imgui_function_table_19310.GetDrawListSharedData,
	[](ImGuiCol idx) -> const char * { return g_imgui_function_table_19310.GetStyleColorName(convert_style_col(idx)); },
	g_imgui_function_table_19310.SetStateStorage,
	g_imgui_function_table_19310.GetStateStorage,
	g_imgui_function_table_19310.CalcTextSize,
	g_imgui_function_table_19310.ColorConvertU32ToFloat4,
	g_imgui_function_table_19310.ColorConvertFloat4ToU32,
	g_imgui_function_table_19310.ColorConvertRGBtoHSV,
	g_imgui_function_table_19310.ColorConvertHSVtoRGB,
	g_imgui_function_table_19310.IsKeyDown,
	g_imgui_function_table_19310.IsKeyPressed,
	g_imgui_function_table_19310.IsKeyReleased,
	g_imgui_function_table_19310.IsKeyChordPressed,
	g_imgui_function_table_19310.GetKeyPressedAmount,
	g_imgui_function_table_19310.GetKeyName,
	g_imgui_function_table_19310.SetNextFrameWantCaptureKeyboard,
	g_imgui_function_table_19310.Shortcut,
	g_imgui_function_table_19310.SetNextItemShortcut,
	[](ImGuiKey key) -> void { g_imgui_function_table_19310.SetItemKeyOwner(key); }, // now returns "bool"
	g_imgui_function_table_19310.IsMouseDown,
	g_imgui_function_table_19310.IsMouseClicked,
	g_imgui_function_table_19310.IsMouseReleased,
	g_imgui_function_table_19310.IsMouseDoubleClicked,
	g_imgui_function_table_19310.IsMouseReleasedWithDelay,
	g_imgui_function_table_19310.GetMouseClickedCount,
	g_imgui_function_table_19310.IsMouseHoveringRect,
	g_imgui_function_table_19310.IsMousePosValid,
	g_imgui_function_table_19310.IsAnyMouseDown,
	g_imgui_function_table_19310.GetMousePos,
	g_imgui_function_table_19310.GetMousePosOnOpeningCurrentPopup,
	g_imgui_function_table_19310.IsMouseDragging,
	g_imgui_function_table_19310.GetMouseDragDelta,
	g_imgui_function_table_19310.ResetMouseDragDelta,
	g_imgui_function_table_19310.GetMouseCursor,
	g_imgui_function_table_19310.SetMouseCursor,
	g_imgui_function_table_19310.SetNextFrameWantCaptureMouse,
	g_imgui_function_table_19310.GetClipboardText,
	g_imgui_function_table_19310.SetClipboardText,
	g_imgui_function_table_19310.SetAllocatorFunctions,
	g_imgui_function_table_19310.GetAllocatorFunctions,
	g_imgui_function_table_19310.MemAlloc,
	g_imgui_function_table_19310.MemFree,
	g_imgui_function_table_19310.ImGuiStorage_GetInt,
	g_imgui_function_table_19310.ImGuiStorage_SetInt,
	g_imgui_function_table_19310.ImGuiStorage_GetBool,
	g_imgui_function_table_19310.ImGuiStorage_SetBool,
	g_imgui_function_table_19310.ImGuiStorage_GetFloat,
	g_imgui_function_table_19310.ImGuiStorage_SetFloat,
	g_imgui_function_table_19310.ImGuiStorage_GetVoidPtr,
	g_imgui_function_table_19310.ImGuiStorage_SetVoidPtr,
	g_imgui_function_table_19310.ImGuiStorage_GetIntRef,
	g_imgui_function_table_19310.ImGuiStorage_GetBoolRef,
	g_imgui_function_table_19310.ImGuiStorage_GetFloatRef,
	g_imgui_function_table_19310.ImGuiStorage_GetVoidPtrRef,
	g_imgui_function_table_19310.ImGuiStorage_BuildSortByKey,
	g_imgui_function_table_19310.ImGuiStorage_SetAllInt,
	// The list clipper got a 'UserIndex' member and reordered others in 1.93, so its methods operate on a converted copy (see 'acquire_list_clipper' above)
	[](imgui_list_clipper_19250 *_this) -> void {
		new(_this) imgui_list_clipper_19250();
		memset(_this, 0, sizeof(*_this));
	},
	[](imgui_list_clipper_19250 *_this) -> void {
		imgui_list_clipper_19310 *const clipper = acquire_list_clipper(*_this);
		g_imgui_function_table_19310.ImGuiListClipper_End(clipper);
		release_list_clipper(clipper, *_this);
		_this->~imgui_list_clipper_19250();
	},
	[](imgui_list_clipper_19250 *_this, int items_count, float items_height) -> void {
		imgui_list_clipper_19310 *const clipper = acquire_list_clipper(*_this);
		g_imgui_function_table_19310.ImGuiListClipper_Begin(clipper, items_count, items_height);
		release_list_clipper(clipper, *_this);
	},
	[](imgui_list_clipper_19250 *_this) -> void {
		imgui_list_clipper_19310 *const clipper = acquire_list_clipper(*_this);
		g_imgui_function_table_19310.ImGuiListClipper_End(clipper);
		release_list_clipper(clipper, *_this);
	},
	[](imgui_list_clipper_19250 *_this) -> bool {
		imgui_list_clipper_19310 *const clipper = acquire_list_clipper(*_this);
		const bool result = g_imgui_function_table_19310.ImGuiListClipper_Step(clipper);
		release_list_clipper(clipper, *_this);
		return result;
	},
	[](imgui_list_clipper_19250 *_this, int item_begin, int item_end) -> void {
		imgui_list_clipper_19310 *const clipper = acquire_list_clipper(*_this);
		g_imgui_function_table_19310.ImGuiListClipper_IncludeItemsByIndex(clipper, item_begin, item_end);
		release_list_clipper(clipper, *_this);
	},
	[](imgui_list_clipper_19250 *_this, int item_index) -> void {
		imgui_list_clipper_19310 *const clipper = acquire_list_clipper(*_this);
		g_imgui_function_table_19310.ImGuiListClipper_SeekCursorForItem(clipper, item_index);
		release_list_clipper(clipper, *_this);
	},
	g_imgui_function_table_19310.ConstructImDrawList,
	g_imgui_function_table_19310.DestructImDrawList,
	g_imgui_function_table_19310.ImDrawList_PushClipRect,
	g_imgui_function_table_19310.ImDrawList_PushClipRectFullScreen,
	g_imgui_function_table_19310.ImDrawList_PopClipRect,
	g_imgui_function_table_19310.ImDrawList_PushTexture,
	g_imgui_function_table_19310.ImDrawList_PopTexture,
	// 1.93 changed how strokes are positioned, so pass 'ImDrawFlags_StrokeLegacy' to keep the look old add-ons were made with
	[](imgui_draw_list_19250 *_this, const ImVec2 &p1, const ImVec2 &p2, ImU32 col, float thickness) -> void {
		g_imgui_function_table_19310.ImDrawList_AddLine(_this, p1, p2, col, thickness, ImDrawFlags_StrokeLegacy);
	},
	[](imgui_draw_list_19250 *_this, const ImVec2 &p_min, const ImVec2 &p_max, ImU32 col, float rounding, ImDrawFlags flags, float thickness) -> void {
		g_imgui_function_table_19310.ImDrawList_AddRect(_this, p_min, p_max, col, rounding, thickness, convert_draw_flags(flags) | ImDrawFlags_StrokeLegacy);
	},
	[](imgui_draw_list_19250 *_this, const ImVec2 &p_min, const ImVec2 &p_max, ImU32 col, float rounding, ImDrawFlags flags) -> void {
		g_imgui_function_table_19310.ImDrawList_AddRectFilled(_this, p_min, p_max, col, rounding, convert_draw_flags(flags));
	},
	g_imgui_function_table_19310.ImDrawList_AddRectFilledMultiColor,
	[](imgui_draw_list_19250 *_this, const ImVec2 &p1, const ImVec2 &p2, const ImVec2 &p3, const ImVec2 &p4, ImU32 col, float thickness) -> void {
		g_imgui_function_table_19310.ImDrawList_AddQuad(_this, p1, p2, p3, p4, col, thickness, ImDrawFlags_StrokeLegacy);
	},
	g_imgui_function_table_19310.ImDrawList_AddQuadFilled,
	[](imgui_draw_list_19250 *_this, const ImVec2 &p1, const ImVec2 &p2, const ImVec2 &p3, ImU32 col, float thickness) -> void {
		g_imgui_function_table_19310.ImDrawList_AddTriangle(_this, p1, p2, p3, col, thickness, ImDrawFlags_StrokeLegacy);
	},
	g_imgui_function_table_19310.ImDrawList_AddTriangleFilled,
	[](imgui_draw_list_19250 *_this, const ImVec2 &center, float radius, ImU32 col, int num_segments, float thickness) -> void {
		g_imgui_function_table_19310.ImDrawList_AddCircle(_this, center, radius, col, num_segments, thickness, ImDrawFlags_StrokeLegacy);
	},
	g_imgui_function_table_19310.ImDrawList_AddCircleFilled,
	[](imgui_draw_list_19250 *_this, const ImVec2 &center, float radius, ImU32 col, int num_segments, float thickness) -> void {
		g_imgui_function_table_19310.ImDrawList_AddNgon(_this, center, radius, col, num_segments, thickness, ImDrawFlags_StrokeLegacy);
	},
	g_imgui_function_table_19310.ImDrawList_AddNgonFilled,
	[](imgui_draw_list_19250 *_this, const ImVec2 &center, const ImVec2 &radius, ImU32 col, float rot, int num_segments, float thickness) -> void {
		g_imgui_function_table_19310.ImDrawList_AddEllipse(_this, center, radius, col, rot, num_segments, thickness, ImDrawFlags_StrokeLegacy);
	},
	g_imgui_function_table_19310.ImDrawList_AddEllipseFilled,
	g_imgui_function_table_19310.ImDrawList_AddText,
	g_imgui_function_table_19310.ImDrawList_AddText2,
	[](imgui_draw_list_19250 *_this, const ImVec2 &p1, const ImVec2 &p2, const ImVec2 &p3, const ImVec2 &p4, ImU32 col, float thickness, int num_segments) -> void {
		g_imgui_function_table_19310.ImDrawList_AddBezierCubic(_this, p1, p2, p3, p4, col, thickness, num_segments, ImDrawFlags_StrokeLegacy);
	},
	[](imgui_draw_list_19250 *_this, const ImVec2 &p1, const ImVec2 &p2, const ImVec2 &p3, ImU32 col, float thickness, int num_segments) -> void {
		g_imgui_function_table_19310.ImDrawList_AddBezierQuadratic(_this, p1, p2, p3, col, thickness, num_segments, ImDrawFlags_StrokeLegacy);
	},
	// 'AddPolyline' is an inline function in 1.93 (with the 'flags' and 'thickness' arguments swapped), so is not part of the function table
	[](imgui_draw_list_19250 *_this, const ImVec2 *points, int num_points, ImU32 col, ImDrawFlags flags, float thickness) -> void {
		_this->AddPolyline(points, num_points, col, thickness, convert_draw_flags(flags) | ImDrawFlags_StrokeLegacy);
	},
	[](imgui_draw_list_19250 *_this, const ImVec2 *points, int num_points, ImU32 col) -> void {
		g_imgui_function_table_19310.ImDrawList_AddConvexPolyFilled(_this, points, num_points, col, 0);
	},
	g_imgui_function_table_19310.ImDrawList_AddConcavePolyFilled,
	g_imgui_function_table_19310.ImDrawList_AddImage,
	g_imgui_function_table_19310.ImDrawList_AddImageQuad,
	[](imgui_draw_list_19250 *_this, ImTextureRef tex_ref, const ImVec2 &p_min, const ImVec2 &p_max, const ImVec2 &uv_min, const ImVec2 &uv_max, ImU32 col, float rounding, ImDrawFlags flags) -> void {
		g_imgui_function_table_19310.ImDrawList_AddImageRounded(_this, tex_ref, p_min, p_max, uv_min, uv_max, col, rounding, convert_draw_flags(flags));
	},
	g_imgui_function_table_19310.ImDrawList_PathArcTo,
	g_imgui_function_table_19310.ImDrawList_PathArcToFast,
	g_imgui_function_table_19310.ImDrawList_PathEllipticalArcTo,
	g_imgui_function_table_19310.ImDrawList_PathBezierCubicCurveTo,
	g_imgui_function_table_19310.ImDrawList_PathBezierQuadraticCurveTo,
	[](imgui_draw_list_19250 *_this, const ImVec2 &rect_min, const ImVec2 &rect_max, float rounding, ImDrawFlags flags) -> void {
		g_imgui_function_table_19310.ImDrawList_PathRect(_this, rect_min, rect_max, rounding, convert_draw_flags(flags));
	},
	g_imgui_function_table_19310.ImDrawList_AddCallback,
	g_imgui_function_table_19310.ImDrawList_AddDrawCmd,
	g_imgui_function_table_19310.ImDrawList_CloneOutput,
	g_imgui_function_table_19310.ImDrawList_PrimReserve,
	g_imgui_function_table_19310.ImDrawList_PrimUnreserve,
	g_imgui_function_table_19310.ImDrawList_PrimRect,
	g_imgui_function_table_19310.ImDrawList_PrimRectUV,
	g_imgui_function_table_19310.ImDrawList_PrimQuadUV,
	g_imgui_function_table_19310.ConstructImFont,
	g_imgui_function_table_19310.DestructImFont,
	g_imgui_function_table_19310.ImFont_IsGlyphInFont,

}; }

#endif
