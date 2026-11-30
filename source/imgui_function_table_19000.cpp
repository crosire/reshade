/*
 * Copyright (C) 2021 Patrick Mours
 * Copyright (C) 2014-2024 Omar Cornut
 * SPDX-License-Identifier: BSD-3-Clause OR MIT
 */

#if defined(RESHADE_API_LIBRARY_EXPORT) && RESHADE_GUI && RESHADE_ADDON >= 2

#include <new>
#include "imgui_function_table_19000.hpp"

namespace
{
	// 'ImGuiPopupFlags_NoReopen' was added in 1.90.2, which moved the following flags
	auto convert_popup_flags(ImGuiPopupFlags old_flags) -> ImGuiPopupFlags
	{
		ImGuiPopupFlags new_flags = old_flags & 0xFFFFFE1F;
		if (old_flags & (1 << 5)) // ImGuiPopupFlags_NoOpenOverExistingPopup
			new_flags |= 1 << 7;
		if (old_flags & (1 << 6)) // ImGuiPopupFlags_NoOpenOverItems
			new_flags |= 1 << 8;
		if (old_flags & (1 << 7)) // ImGuiPopupFlags_AnyPopupId
			new_flags |= 1 << 10;
		if (old_flags & (1 << 8)) // ImGuiPopupFlags_AnyPopupLevel
			new_flags |= 1 << 11;
		return new_flags;
	}

	void convert(const imgui_io_19040 &new_io, imgui_io_19000 &old_io)
	{
		old_io.ConfigFlags = new_io.ConfigFlags;
		old_io.BackendFlags = new_io.BackendFlags;
		old_io.DisplaySize = new_io.DisplaySize;
		old_io.DeltaTime = new_io.DeltaTime;
		old_io.IniSavingRate = new_io.IniSavingRate;
		old_io.IniFilename = new_io.IniFilename;
		old_io.LogFilename = new_io.LogFilename;
		old_io.UserData = new_io.UserData;
		old_io.Fonts = new_io.Fonts;
		old_io.FontGlobalScale = new_io.FontGlobalScale;
		old_io.FontAllowUserScaling = new_io.FontAllowUserScaling;
		old_io.FontDefault = new_io.FontDefault;
		old_io.DisplayFramebufferScale = new_io.DisplayFramebufferScale;
		old_io.ConfigDockingNoSplit = new_io.ConfigDockingNoSplit;
		old_io.ConfigDockingWithShift = new_io.ConfigDockingWithShift;
		old_io.ConfigDockingAlwaysTabBar = new_io.ConfigDockingAlwaysTabBar;
		old_io.ConfigDockingTransparentPayload = new_io.ConfigDockingTransparentPayload;
		old_io.ConfigViewportsNoAutoMerge = new_io.ConfigViewportsNoAutoMerge;
		old_io.ConfigViewportsNoTaskBarIcon = new_io.ConfigViewportsNoTaskBarIcon;
		old_io.ConfigViewportsNoDecoration = new_io.ConfigViewportsNoDecoration;
		old_io.ConfigViewportsNoDefaultParent = new_io.ConfigViewportsNoDefaultParent;
		old_io.MouseDrawCursor = new_io.MouseDrawCursor;
		old_io.ConfigMacOSXBehaviors = new_io.ConfigMacOSXBehaviors;
		old_io.ConfigInputTrickleEventQueue = new_io.ConfigInputTrickleEventQueue;
		old_io.ConfigInputTextCursorBlink = new_io.ConfigInputTextCursorBlink;
		old_io.ConfigInputTextEnterKeepActive = new_io.ConfigInputTextEnterKeepActive;
		old_io.ConfigDragClickToInputText = new_io.ConfigDragClickToInputText;
		old_io.ConfigWindowsResizeFromEdges = new_io.ConfigWindowsResizeFromEdges;
		old_io.ConfigWindowsMoveFromTitleBarOnly = new_io.ConfigWindowsMoveFromTitleBarOnly;
		old_io.ConfigMemoryCompactTimer = new_io.ConfigMemoryCompactTimer;
		old_io.MouseDoubleClickTime = new_io.MouseDoubleClickTime;
		old_io.MouseDoubleClickMaxDist = new_io.MouseDoubleClickMaxDist;
		old_io.MouseDragThreshold = new_io.MouseDragThreshold;
		old_io.KeyRepeatDelay = new_io.KeyRepeatDelay;
		old_io.KeyRepeatRate = new_io.KeyRepeatRate;
		old_io.ConfigDebugBeginReturnValueOnce = new_io.ConfigDebugBeginReturnValueOnce;
		old_io.ConfigDebugBeginReturnValueLoop = new_io.ConfigDebugBeginReturnValueLoop;
		old_io.ConfigDebugIgnoreFocusLoss = new_io.ConfigDebugIgnoreFocusLoss;
		old_io.ConfigDebugIniSettings = new_io.ConfigDebugIniSettings;
		old_io.BackendPlatformName = new_io.BackendPlatformName;
		old_io.BackendRendererName = new_io.BackendRendererName;
		old_io.BackendPlatformUserData = new_io.BackendPlatformUserData;
		old_io.BackendRendererUserData = new_io.BackendRendererUserData;
		old_io.BackendLanguageUserData = new_io.BackendLanguageUserData;
		old_io.ClipboardUserData = new_io.ClipboardUserData;
		old_io.PlatformLocaleDecimalPoint = new_io.PlatformLocaleDecimalPoint;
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
		old_io.KeyMods = new_io.KeyMods;
		for (int i = 0; i < 154; ++i)
			old_io.KeysData[i] = new_io.KeysData[i];
		old_io.WantCaptureMouseUnlessPopupClose = new_io.WantCaptureMouseUnlessPopupClose;
		old_io.MousePosPrev = new_io.MousePosPrev;
		for (int i = 0; i < 5; ++i)
			old_io.MouseClickedPos[i] = new_io.MouseClickedPos[i];
		for (int i = 0; i < 5; ++i)
			old_io.MouseClickedTime[i] = new_io.MouseClickedTime[i];
		for (int i = 0; i < 5; ++i)
			old_io.MouseClicked[i] = new_io.MouseClicked[i];
		for (int i = 0; i < 5; ++i)
			old_io.MouseDoubleClicked[i] = new_io.MouseDoubleClicked[i];
		for (int i = 0; i < 5; ++i)
			old_io.MouseClickedCount[i] = new_io.MouseClickedCount[i];
		for (int i = 0; i < 5; ++i)
			old_io.MouseClickedLastCount[i] = new_io.MouseClickedLastCount[i];
		for (int i = 0; i < 5; ++i)
			old_io.MouseReleased[i] = new_io.MouseReleased[i];
		for (int i = 0; i < 5; ++i)
			old_io.MouseDownOwned[i] = new_io.MouseDownOwned[i];
		for (int i = 0; i < 5; ++i)
			old_io.MouseDownOwnedUnlessPopupClose[i] = new_io.MouseDownOwnedUnlessPopupClose[i];
		old_io.MouseWheelRequestAxisSwap = new_io.MouseWheelRequestAxisSwap;
		for (int i = 0; i < 5; ++i)
			old_io.MouseDownDuration[i] = new_io.MouseDownDuration[i];
		for (int i = 0; i < 5; ++i)
			old_io.MouseDownDurationPrev[i] = new_io.MouseDownDurationPrev[i];
		for (int i = 0; i < 5; ++i)
			old_io.MouseDragMaxDistanceAbs[i] = new_io.MouseDragMaxDistanceAbs[i];
		for (int i = 0; i < 5; ++i)
			old_io.MouseDragMaxDistanceSqr[i] = new_io.MouseDragMaxDistanceSqr[i];
		old_io.PenPressure = new_io.PenPressure;
		old_io.AppFocusLost = new_io.AppFocusLost;
		old_io.AppAcceptingEvents = new_io.AppAcceptingEvents;
		old_io.BackendUsingLegacyKeyArrays = new_io.BackendUsingLegacyKeyArrays;
		old_io.BackendUsingLegacyNavInputArray = new_io.BackendUsingLegacyNavInputArray;
		old_io.InputQueueSurrogate = new_io.InputQueueSurrogate;
	}
}

const imgui_function_table_19000 init_imgui_function_table_19000() { return {
	[]() -> imgui_io_19000 & {
		static imgui_io_19000 io = {};
		convert(g_imgui_function_table_19040.GetIO(), io);
		return io;
	},
	g_imgui_function_table_19040.GetStyle,
	g_imgui_function_table_19040.GetVersion,
	g_imgui_function_table_19040.Begin,
	g_imgui_function_table_19040.End,
	g_imgui_function_table_19040.BeginChild,
	g_imgui_function_table_19040.BeginChild2,
	g_imgui_function_table_19040.EndChild,
	g_imgui_function_table_19040.IsWindowAppearing,
	g_imgui_function_table_19040.IsWindowCollapsed,
	g_imgui_function_table_19040.IsWindowFocused,
	g_imgui_function_table_19040.IsWindowHovered,
	g_imgui_function_table_19040.GetWindowDrawList,
	g_imgui_function_table_19040.GetWindowDpiScale,
	g_imgui_function_table_19040.GetWindowPos,
	g_imgui_function_table_19040.GetWindowSize,
	g_imgui_function_table_19040.GetWindowWidth,
	g_imgui_function_table_19040.GetWindowHeight,
	g_imgui_function_table_19040.SetNextWindowPos,
	g_imgui_function_table_19040.SetNextWindowSize,
	g_imgui_function_table_19040.SetNextWindowSizeConstraints,
	g_imgui_function_table_19040.SetNextWindowContentSize,
	g_imgui_function_table_19040.SetNextWindowCollapsed,
	g_imgui_function_table_19040.SetNextWindowFocus,
	g_imgui_function_table_19040.SetNextWindowScroll,
	g_imgui_function_table_19040.SetNextWindowBgAlpha,
	g_imgui_function_table_19040.SetWindowPos,
	g_imgui_function_table_19040.SetWindowSize,
	g_imgui_function_table_19040.SetWindowCollapsed,
	g_imgui_function_table_19040.SetWindowFocus,
	g_imgui_function_table_19040.SetWindowFontScale,
	g_imgui_function_table_19040.SetWindowPos2,
	g_imgui_function_table_19040.SetWindowSize2,
	g_imgui_function_table_19040.SetWindowCollapsed2,
	g_imgui_function_table_19040.SetWindowFocus2,
	g_imgui_function_table_19040.GetContentRegionAvail,
	g_imgui_function_table_19040.GetContentRegionMax,
	g_imgui_function_table_19040.GetWindowContentRegionMin,
	g_imgui_function_table_19040.GetWindowContentRegionMax,
	g_imgui_function_table_19040.GetScrollX,
	g_imgui_function_table_19040.GetScrollY,
	g_imgui_function_table_19040.SetScrollX,
	g_imgui_function_table_19040.SetScrollY,
	g_imgui_function_table_19040.GetScrollMaxX,
	g_imgui_function_table_19040.GetScrollMaxY,
	g_imgui_function_table_19040.SetScrollHereX,
	g_imgui_function_table_19040.SetScrollHereY,
	g_imgui_function_table_19040.SetScrollFromPosX,
	g_imgui_function_table_19040.SetScrollFromPosY,
	g_imgui_function_table_19040.PushFont,
	g_imgui_function_table_19040.PopFont,
	g_imgui_function_table_19040.PushStyleColor,
	g_imgui_function_table_19040.PushStyleColor2,
	g_imgui_function_table_19040.PopStyleColor,
	g_imgui_function_table_19040.PushStyleVar,
	g_imgui_function_table_19040.PushStyleVar2,
	g_imgui_function_table_19040.PopStyleVar,
	g_imgui_function_table_19040.PushTabStop,
	g_imgui_function_table_19040.PopTabStop,
	g_imgui_function_table_19040.PushButtonRepeat,
	g_imgui_function_table_19040.PopButtonRepeat,
	g_imgui_function_table_19040.PushItemWidth,
	g_imgui_function_table_19040.PopItemWidth,
	g_imgui_function_table_19040.SetNextItemWidth,
	g_imgui_function_table_19040.CalcItemWidth,
	g_imgui_function_table_19040.PushTextWrapPos,
	g_imgui_function_table_19040.PopTextWrapPos,
	g_imgui_function_table_19040.GetFont,
	g_imgui_function_table_19040.GetFontSize,
	g_imgui_function_table_19040.GetFontTexUvWhitePixel,
	g_imgui_function_table_19040.GetColorU32,
	g_imgui_function_table_19040.GetColorU322,
	[](ImU32 col) -> ImU32 { return g_imgui_function_table_19040.GetColorU323(col, 1.0f); },
	g_imgui_function_table_19040.GetStyleColorVec4,
	g_imgui_function_table_19040.GetCursorScreenPos,
	g_imgui_function_table_19040.SetCursorScreenPos,
	g_imgui_function_table_19040.GetCursorPos,
	g_imgui_function_table_19040.GetCursorPosX,
	g_imgui_function_table_19040.GetCursorPosY,
	g_imgui_function_table_19040.SetCursorPos,
	g_imgui_function_table_19040.SetCursorPosX,
	g_imgui_function_table_19040.SetCursorPosY,
	g_imgui_function_table_19040.GetCursorStartPos,
	g_imgui_function_table_19040.Separator,
	g_imgui_function_table_19040.SameLine,
	g_imgui_function_table_19040.NewLine,
	g_imgui_function_table_19040.Spacing,
	g_imgui_function_table_19040.Dummy,
	g_imgui_function_table_19040.Indent,
	g_imgui_function_table_19040.Unindent,
	g_imgui_function_table_19040.BeginGroup,
	g_imgui_function_table_19040.EndGroup,
	g_imgui_function_table_19040.AlignTextToFramePadding,
	g_imgui_function_table_19040.GetTextLineHeight,
	g_imgui_function_table_19040.GetTextLineHeightWithSpacing,
	g_imgui_function_table_19040.GetFrameHeight,
	g_imgui_function_table_19040.GetFrameHeightWithSpacing,
	g_imgui_function_table_19040.PushID,
	g_imgui_function_table_19040.PushID2,
	g_imgui_function_table_19040.PushID3,
	g_imgui_function_table_19040.PushID4,
	g_imgui_function_table_19040.PopID,
	g_imgui_function_table_19040.GetID,
	g_imgui_function_table_19040.GetID2,
	g_imgui_function_table_19040.GetID3,
	g_imgui_function_table_19040.TextUnformatted,
	g_imgui_function_table_19040.TextV,
	g_imgui_function_table_19040.TextColoredV,
	g_imgui_function_table_19040.TextDisabledV,
	g_imgui_function_table_19040.TextWrappedV,
	g_imgui_function_table_19040.LabelTextV,
	g_imgui_function_table_19040.BulletTextV,
	g_imgui_function_table_19040.SeparatorText,
	g_imgui_function_table_19040.Button,
	g_imgui_function_table_19040.SmallButton,
	g_imgui_function_table_19040.InvisibleButton,
	g_imgui_function_table_19040.ArrowButton,
	g_imgui_function_table_19040.Checkbox,
	g_imgui_function_table_19040.CheckboxFlags,
	g_imgui_function_table_19040.CheckboxFlags2,
	g_imgui_function_table_19040.RadioButton,
	g_imgui_function_table_19040.RadioButton2,
	g_imgui_function_table_19040.ProgressBar,
	g_imgui_function_table_19040.Bullet,
	g_imgui_function_table_19040.Image,
	g_imgui_function_table_19040.ImageButton,
	g_imgui_function_table_19040.BeginCombo,
	g_imgui_function_table_19040.EndCombo,
	g_imgui_function_table_19040.Combo,
	g_imgui_function_table_19040.Combo2,
	g_imgui_function_table_19040.Combo3,
	g_imgui_function_table_19040.DragFloat,
	g_imgui_function_table_19040.DragFloat2,
	g_imgui_function_table_19040.DragFloat3,
	g_imgui_function_table_19040.DragFloat4,
	g_imgui_function_table_19040.DragFloatRange2,
	g_imgui_function_table_19040.DragInt,
	g_imgui_function_table_19040.DragInt2,
	g_imgui_function_table_19040.DragInt3,
	g_imgui_function_table_19040.DragInt4,
	g_imgui_function_table_19040.DragIntRange2,
	g_imgui_function_table_19040.DragScalar,
	g_imgui_function_table_19040.DragScalarN,
	g_imgui_function_table_19040.SliderFloat,
	g_imgui_function_table_19040.SliderFloat2,
	g_imgui_function_table_19040.SliderFloat3,
	g_imgui_function_table_19040.SliderFloat4,
	g_imgui_function_table_19040.SliderAngle,
	g_imgui_function_table_19040.SliderInt,
	g_imgui_function_table_19040.SliderInt2,
	g_imgui_function_table_19040.SliderInt3,
	g_imgui_function_table_19040.SliderInt4,
	g_imgui_function_table_19040.SliderScalar,
	g_imgui_function_table_19040.SliderScalarN,
	g_imgui_function_table_19040.VSliderFloat,
	g_imgui_function_table_19040.VSliderInt,
	g_imgui_function_table_19040.VSliderScalar,
	g_imgui_function_table_19040.InputText,
	g_imgui_function_table_19040.InputTextMultiline,
	g_imgui_function_table_19040.InputTextWithHint,
	g_imgui_function_table_19040.InputFloat,
	g_imgui_function_table_19040.InputFloat2,
	g_imgui_function_table_19040.InputFloat3,
	g_imgui_function_table_19040.InputFloat4,
	g_imgui_function_table_19040.InputInt,
	g_imgui_function_table_19040.InputInt2,
	g_imgui_function_table_19040.InputInt3,
	g_imgui_function_table_19040.InputInt4,
	g_imgui_function_table_19040.InputDouble,
	g_imgui_function_table_19040.InputScalar,
	g_imgui_function_table_19040.InputScalarN,
	g_imgui_function_table_19040.ColorEdit3,
	g_imgui_function_table_19040.ColorEdit4,
	g_imgui_function_table_19040.ColorPicker3,
	g_imgui_function_table_19040.ColorPicker4,
	g_imgui_function_table_19040.ColorButton,
	g_imgui_function_table_19040.SetColorEditOptions,
	g_imgui_function_table_19040.TreeNode,
	g_imgui_function_table_19040.TreeNodeV,
	g_imgui_function_table_19040.TreeNodeV2,
	g_imgui_function_table_19040.TreeNodeEx,
	g_imgui_function_table_19040.TreeNodeExV,
	g_imgui_function_table_19040.TreeNodeExV2,
	g_imgui_function_table_19040.TreePush,
	g_imgui_function_table_19040.TreePush2,
	g_imgui_function_table_19040.TreePop,
	g_imgui_function_table_19040.GetTreeNodeToLabelSpacing,
	g_imgui_function_table_19040.CollapsingHeader,
	g_imgui_function_table_19040.CollapsingHeader2,
	g_imgui_function_table_19040.SetNextItemOpen,
	g_imgui_function_table_19040.Selectable,
	g_imgui_function_table_19040.Selectable2,
	g_imgui_function_table_19040.BeginListBox,
	g_imgui_function_table_19040.EndListBox,
	g_imgui_function_table_19040.ListBox,
	g_imgui_function_table_19040.ListBox2,
	g_imgui_function_table_19040.PlotLines,
	g_imgui_function_table_19040.PlotLines2,
	g_imgui_function_table_19040.PlotHistogram,
	g_imgui_function_table_19040.PlotHistogram2,
	g_imgui_function_table_19040.Value,
	g_imgui_function_table_19040.Value2,
	g_imgui_function_table_19040.Value3,
	g_imgui_function_table_19040.Value4,
	g_imgui_function_table_19040.BeginMenuBar,
	g_imgui_function_table_19040.EndMenuBar,
	g_imgui_function_table_19040.BeginMainMenuBar,
	g_imgui_function_table_19040.EndMainMenuBar,
	g_imgui_function_table_19040.BeginMenu,
	g_imgui_function_table_19040.EndMenu,
	g_imgui_function_table_19040.MenuItem,
	g_imgui_function_table_19040.MenuItem2,
	g_imgui_function_table_19040.BeginTooltip,
	g_imgui_function_table_19040.EndTooltip,
	g_imgui_function_table_19040.SetTooltipV,
	g_imgui_function_table_19040.BeginItemTooltip,
	g_imgui_function_table_19040.SetItemTooltipV,
	g_imgui_function_table_19040.BeginPopup,
	g_imgui_function_table_19040.BeginPopupModal,
	g_imgui_function_table_19040.EndPopup,
	[](const char *str_id, ImGuiPopupFlags popup_flags) -> void { g_imgui_function_table_19040.OpenPopup(str_id, convert_popup_flags(popup_flags)); },
	[](ImGuiID id, ImGuiPopupFlags popup_flags) -> void { g_imgui_function_table_19040.OpenPopup2(id, convert_popup_flags(popup_flags)); },
	[](const char *str_id, ImGuiPopupFlags popup_flags) -> void { g_imgui_function_table_19040.OpenPopupOnItemClick(str_id, convert_popup_flags(popup_flags)); },
	g_imgui_function_table_19040.CloseCurrentPopup,
	[](const char *str_id, ImGuiPopupFlags popup_flags) -> bool { return g_imgui_function_table_19040.BeginPopupContextItem(str_id, convert_popup_flags(popup_flags)); },
	[](const char *str_id, ImGuiPopupFlags popup_flags) -> bool { return g_imgui_function_table_19040.BeginPopupContextWindow(str_id, convert_popup_flags(popup_flags)); },
	[](const char *str_id, ImGuiPopupFlags popup_flags) -> bool { return g_imgui_function_table_19040.BeginPopupContextVoid(str_id, convert_popup_flags(popup_flags)); },
	[](const char *str_id, ImGuiPopupFlags flags) -> bool { return g_imgui_function_table_19040.IsPopupOpen(str_id, convert_popup_flags(flags)); },
	g_imgui_function_table_19040.BeginTable,
	g_imgui_function_table_19040.EndTable,
	g_imgui_function_table_19040.TableNextRow,
	g_imgui_function_table_19040.TableNextColumn,
	g_imgui_function_table_19040.TableSetColumnIndex,
	g_imgui_function_table_19040.TableSetupColumn,
	g_imgui_function_table_19040.TableSetupScrollFreeze,
	g_imgui_function_table_19040.TableHeader,
	g_imgui_function_table_19040.TableHeadersRow,
	g_imgui_function_table_19040.TableAngledHeadersRow,
	g_imgui_function_table_19040.TableGetSortSpecs,
	g_imgui_function_table_19040.TableGetColumnCount,
	g_imgui_function_table_19040.TableGetColumnIndex,
	g_imgui_function_table_19040.TableGetRowIndex,
	g_imgui_function_table_19040.TableGetColumnName,
	g_imgui_function_table_19040.TableGetColumnFlags,
	g_imgui_function_table_19040.TableSetColumnEnabled,
	g_imgui_function_table_19040.TableSetBgColor,
	g_imgui_function_table_19040.Columns,
	g_imgui_function_table_19040.NextColumn,
	g_imgui_function_table_19040.GetColumnIndex,
	g_imgui_function_table_19040.GetColumnWidth,
	g_imgui_function_table_19040.SetColumnWidth,
	g_imgui_function_table_19040.GetColumnOffset,
	g_imgui_function_table_19040.SetColumnOffset,
	g_imgui_function_table_19040.GetColumnsCount,
	g_imgui_function_table_19040.BeginTabBar,
	g_imgui_function_table_19040.EndTabBar,
	g_imgui_function_table_19040.BeginTabItem,
	g_imgui_function_table_19040.EndTabItem,
	g_imgui_function_table_19040.TabItemButton,
	g_imgui_function_table_19040.SetTabItemClosed,
	g_imgui_function_table_19040.DockSpace,
	g_imgui_function_table_19040.SetNextWindowDockID,
	g_imgui_function_table_19040.SetNextWindowClass,
	g_imgui_function_table_19040.GetWindowDockID,
	g_imgui_function_table_19040.IsWindowDocked,
	g_imgui_function_table_19040.BeginDragDropSource,
	g_imgui_function_table_19040.SetDragDropPayload,
	g_imgui_function_table_19040.EndDragDropSource,
	g_imgui_function_table_19040.BeginDragDropTarget,
	g_imgui_function_table_19040.AcceptDragDropPayload,
	g_imgui_function_table_19040.EndDragDropTarget,
	g_imgui_function_table_19040.GetDragDropPayload,
	g_imgui_function_table_19040.BeginDisabled,
	g_imgui_function_table_19040.EndDisabled,
	g_imgui_function_table_19040.PushClipRect,
	g_imgui_function_table_19040.PopClipRect,
	g_imgui_function_table_19040.SetItemDefaultFocus,
	g_imgui_function_table_19040.SetKeyboardFocusHere,
	g_imgui_function_table_19040.SetNextItemAllowOverlap,
	g_imgui_function_table_19040.IsItemHovered,
	g_imgui_function_table_19040.IsItemActive,
	g_imgui_function_table_19040.IsItemFocused,
	g_imgui_function_table_19040.IsItemClicked,
	g_imgui_function_table_19040.IsItemVisible,
	g_imgui_function_table_19040.IsItemEdited,
	g_imgui_function_table_19040.IsItemActivated,
	g_imgui_function_table_19040.IsItemDeactivated,
	g_imgui_function_table_19040.IsItemDeactivatedAfterEdit,
	g_imgui_function_table_19040.IsItemToggledOpen,
	g_imgui_function_table_19040.IsAnyItemHovered,
	g_imgui_function_table_19040.IsAnyItemActive,
	g_imgui_function_table_19040.IsAnyItemFocused,
	g_imgui_function_table_19040.GetItemID,
	g_imgui_function_table_19040.GetItemRectMin,
	g_imgui_function_table_19040.GetItemRectMax,
	g_imgui_function_table_19040.GetItemRectSize,
	g_imgui_function_table_19040.GetBackgroundDrawList,
	g_imgui_function_table_19040.GetForegroundDrawList,
	g_imgui_function_table_19040.GetBackgroundDrawList2,
	g_imgui_function_table_19040.GetForegroundDrawList2,
	g_imgui_function_table_19040.IsRectVisible,
	g_imgui_function_table_19040.IsRectVisible2,
	g_imgui_function_table_19040.GetTime,
	g_imgui_function_table_19040.GetFrameCount,
	g_imgui_function_table_19040.GetDrawListSharedData,
	g_imgui_function_table_19040.GetStyleColorName,
	g_imgui_function_table_19040.SetStateStorage,
	g_imgui_function_table_19040.GetStateStorage,
	g_imgui_function_table_19040.CalcTextSize,
	g_imgui_function_table_19040.ColorConvertU32ToFloat4,
	g_imgui_function_table_19040.ColorConvertFloat4ToU32,
	g_imgui_function_table_19040.ColorConvertRGBtoHSV,
	g_imgui_function_table_19040.ColorConvertHSVtoRGB,
	g_imgui_function_table_19040.IsKeyDown,
	g_imgui_function_table_19040.IsKeyPressed,
	g_imgui_function_table_19040.IsKeyReleased,
	g_imgui_function_table_19040.IsKeyChordPressed,
	g_imgui_function_table_19040.GetKeyPressedAmount,
	g_imgui_function_table_19040.GetKeyName,
	g_imgui_function_table_19040.SetNextFrameWantCaptureKeyboard,
	g_imgui_function_table_19040.IsMouseDown,
	g_imgui_function_table_19040.IsMouseClicked,
	g_imgui_function_table_19040.IsMouseReleased,
	g_imgui_function_table_19040.IsMouseDoubleClicked,
	g_imgui_function_table_19040.GetMouseClickedCount,
	g_imgui_function_table_19040.IsMouseHoveringRect,
	g_imgui_function_table_19040.IsMousePosValid,
	g_imgui_function_table_19040.IsAnyMouseDown,
	g_imgui_function_table_19040.GetMousePos,
	g_imgui_function_table_19040.GetMousePosOnOpeningCurrentPopup,
	g_imgui_function_table_19040.IsMouseDragging,
	g_imgui_function_table_19040.GetMouseDragDelta,
	g_imgui_function_table_19040.ResetMouseDragDelta,
	g_imgui_function_table_19040.GetMouseCursor,
	g_imgui_function_table_19040.SetMouseCursor,
	g_imgui_function_table_19040.SetNextFrameWantCaptureMouse,
	g_imgui_function_table_19040.GetClipboardText,
	g_imgui_function_table_19040.SetClipboardText,
	g_imgui_function_table_19040.SetAllocatorFunctions,
	g_imgui_function_table_19040.GetAllocatorFunctions,
	g_imgui_function_table_19040.MemAlloc,
	g_imgui_function_table_19040.MemFree,
	g_imgui_function_table_19040.ImGuiStorage_GetInt,
	g_imgui_function_table_19040.ImGuiStorage_SetInt,
	g_imgui_function_table_19040.ImGuiStorage_GetBool,
	g_imgui_function_table_19040.ImGuiStorage_SetBool,
	g_imgui_function_table_19040.ImGuiStorage_GetFloat,
	g_imgui_function_table_19040.ImGuiStorage_SetFloat,
	g_imgui_function_table_19040.ImGuiStorage_GetVoidPtr,
	g_imgui_function_table_19040.ImGuiStorage_SetVoidPtr,
	g_imgui_function_table_19040.ImGuiStorage_GetIntRef,
	g_imgui_function_table_19040.ImGuiStorage_GetBoolRef,
	g_imgui_function_table_19040.ImGuiStorage_GetFloatRef,
	g_imgui_function_table_19040.ImGuiStorage_GetVoidPtrRef,
	g_imgui_function_table_19040.ImGuiStorage_BuildSortByKey,
	g_imgui_function_table_19040.ImGuiStorage_SetAllInt,
	g_imgui_function_table_19040.ConstructImGuiListClipper,
	g_imgui_function_table_19040.DestructImGuiListClipper,
	g_imgui_function_table_19040.ImGuiListClipper_Begin,
	g_imgui_function_table_19040.ImGuiListClipper_End,
	g_imgui_function_table_19040.ImGuiListClipper_Step,
	g_imgui_function_table_19040.ImGuiListClipper_IncludeItemsByIndex,
	g_imgui_function_table_19040.ImDrawList_PushClipRect,
	g_imgui_function_table_19040.ImDrawList_PushClipRectFullScreen,
	g_imgui_function_table_19040.ImDrawList_PopClipRect,
	g_imgui_function_table_19040.ImDrawList_PushTextureID,
	g_imgui_function_table_19040.ImDrawList_PopTextureID,
	g_imgui_function_table_19040.ImDrawList_AddLine,
	g_imgui_function_table_19040.ImDrawList_AddRect,
	g_imgui_function_table_19040.ImDrawList_AddRectFilled,
	g_imgui_function_table_19040.ImDrawList_AddRectFilledMultiColor,
	g_imgui_function_table_19040.ImDrawList_AddQuad,
	g_imgui_function_table_19040.ImDrawList_AddQuadFilled,
	g_imgui_function_table_19040.ImDrawList_AddTriangle,
	g_imgui_function_table_19040.ImDrawList_AddTriangleFilled,
	g_imgui_function_table_19040.ImDrawList_AddCircle,
	g_imgui_function_table_19040.ImDrawList_AddCircleFilled,
	g_imgui_function_table_19040.ImDrawList_AddNgon,
	g_imgui_function_table_19040.ImDrawList_AddNgonFilled,
	g_imgui_function_table_19040.ImDrawList_AddEllipse,
	g_imgui_function_table_19040.ImDrawList_AddEllipseFilled,
	g_imgui_function_table_19040.ImDrawList_AddText,
	g_imgui_function_table_19040.ImDrawList_AddText2,
	g_imgui_function_table_19040.ImDrawList_AddPolyline,
	g_imgui_function_table_19040.ImDrawList_AddConvexPolyFilled,
	g_imgui_function_table_19040.ImDrawList_AddBezierCubic,
	g_imgui_function_table_19040.ImDrawList_AddBezierQuadratic,
	g_imgui_function_table_19040.ImDrawList_AddImage,
	g_imgui_function_table_19040.ImDrawList_AddImageQuad,
	g_imgui_function_table_19040.ImDrawList_AddImageRounded,
	g_imgui_function_table_19040.ImDrawList_PathArcTo,
	g_imgui_function_table_19040.ImDrawList_PathArcToFast,
	g_imgui_function_table_19040.ImDrawList_PathEllipticalArcTo,
	g_imgui_function_table_19040.ImDrawList_PathBezierCubicCurveTo,
	g_imgui_function_table_19040.ImDrawList_PathBezierQuadraticCurveTo,
	g_imgui_function_table_19040.ImDrawList_PathRect,
	g_imgui_function_table_19040.ImDrawList_AddCallback,
	g_imgui_function_table_19040.ImDrawList_AddDrawCmd,
	g_imgui_function_table_19040.ImDrawList_CloneOutput,
	g_imgui_function_table_19040.ImDrawList_PrimReserve,
	g_imgui_function_table_19040.ImDrawList_PrimUnreserve,
	g_imgui_function_table_19040.ImDrawList_PrimRect,
	g_imgui_function_table_19040.ImDrawList_PrimRectUV,
	g_imgui_function_table_19040.ImDrawList_PrimQuadUV,
	g_imgui_function_table_19040.ConstructImFont,
	g_imgui_function_table_19040.DestructImFont,
	g_imgui_function_table_19040.ImFont_FindGlyph,
	g_imgui_function_table_19040.ImFont_FindGlyphNoFallback,
	g_imgui_function_table_19040.ImFont_CalcTextSizeA,
	g_imgui_function_table_19040.ImFont_CalcWordWrapPositionA,
	g_imgui_function_table_19040.ImFont_RenderChar,
	g_imgui_function_table_19040.ImFont_RenderText,

}; }

#endif
