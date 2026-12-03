using Microsoft.Win32;
using System;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Interop;

namespace ReShade.Setup.Utilities
{
	public static class DWM
	{
		#region Win32 Imports
		[DllImport("user32.dll")]
		static extern IntPtr SendMessage(IntPtr hwnd, uint msg, ulong wParam, ulong lParam);

		[DllImport("user32.dll")]
		static extern int SetWindowPos(IntPtr hwnd, IntPtr hwndInsertAfter, int x, int y, int width, int height, uint flags);

		[DllImport("user32.dll")]
		static extern int GetWindowLong(IntPtr hwnd, int index);
		[DllImport("user32.dll")]
		static extern int SetWindowLong(IntPtr hwnd, int index, int newStyle);
		#endregion

		public static bool IsDarkMode => Registry.GetValue(@"HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize", "AppsUseLightTheme", 1) as int? == 0;

		public static void HideIcon(Window window)
		{
			IntPtr hwnd = new WindowInteropHelper(window).Handle;

			const int WM_SETICON = 0x0080;

			SendMessage(hwnd, WM_SETICON, 1, 0);
			SendMessage(hwnd, WM_SETICON, 0, 0);

			const int GWL_EXSTYLE = -20;
			const int WS_EX_DLGMODALFRAME = 0x0001;

			SetWindowLong(hwnd, GWL_EXSTYLE, GetWindowLong(hwnd, GWL_EXSTYLE) | WS_EX_DLGMODALFRAME);

			const int SWP_NOSIZE = 0x0001;
			const int SWP_NOMOVE = 0x0002;
			const int SWP_NOZORDER = 0x0004;
			const int SWP_FRAMECHANGED = 0x0020;

			SetWindowPos(hwnd, IntPtr.Zero, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_FRAMECHANGED);
		}
		public static void HideSystemMenu(Window window, bool hidden = true)
		{
			IntPtr hwnd = new WindowInteropHelper(window).Handle;

			const int GWL_STYLE = -16;
			const int WS_SYSMENU = 0x80000;

			if (hidden)
			{
				SetWindowLong(hwnd, GWL_STYLE, GetWindowLong(hwnd, GWL_STYLE) & ~WS_SYSMENU);
			}
			else
			{
				SetWindowLong(hwnd, GWL_STYLE, GetWindowLong(hwnd, GWL_STYLE) | WS_SYSMENU);
			}
		}
	}
}
