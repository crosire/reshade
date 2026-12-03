/*
 * Copyright (C) 2021 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause
 */

using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using System.Threading;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using System.Xml;
using Microsoft.Win32;
using ReShade.Setup.Utilities;

static class StringExtensionMethods
{
	public static bool ContainsIgnoreCase(this string s, string value)
	{
		return s.IndexOf(value, StringComparison.OrdinalIgnoreCase) >= 0;
	}
}

namespace ReShade.Setup.Pages
{
	class App
	{
		public App(string path, FileVersionInfo info)
		{
			Path = path;
			Name = info.FileDescription;
			if (Name is null || Name.Trim().Length == 0)
			{
				Name = System.IO.Path.GetFileName(path);

				int length = Name.LastIndexOf('.');
				if (length > 1)
				{
					Name = Name.Substring(0, length);
				}

				if (char.IsLower(Name.First()))
				{
					Name = CultureInfo.CurrentCulture.TextInfo.ToTitleCase(Name);
				}
			}

			Name += " (" + System.IO.Path.GetFileName(path) + ")";

			try
			{
				using (var ico = System.Drawing.Icon.ExtractAssociatedIcon(path))
				{
					Icon = Imaging.CreateBitmapSourceFromHIcon(ico.Handle, Int32Rect.Empty, BitmapSizeOptions.FromEmptyOptions());
					// Freeze so that the icon can be used on a thread other than the one that created it
					Icon.Freeze();
				}

				LastAccess = File.GetLastAccessTime(path).ToString("s");
			}
			catch
			{
				LastAccess = string.Empty;
			}
		}

		public string Name { get; }
		public string Path { get; }
		public ImageSource Icon { get; }
		public string LastAccess { get; }
	}

	public partial class SelectAppPage : Page
	{
		public SelectAppPage()
		{
			InitializeComponent();

			ItemsListBox.ItemsSource = CollectionViewSource.GetDefaultView(Items);

			UpdateThread = new Thread(() =>
			{
				var paths = new[] { GetSteamExecutables(), GetOriginExecutables(), GetEpicGamesExecutables(), GetGogGalaxyExecutables() };
				var seenPaths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

				foreach (string path in paths.SelectMany(path => path))
				{
					if (SuspendUpdateThread)
					{
						SuspendUpdateThreadEvent.WaitOne();
					}

					App item;

					try
					{
						string fullPath = Path.GetFullPath(path);

						// Launcher records may refer to games that were moved or deleted since
						if (!seenPaths.Add(fullPath) || !File.Exists(fullPath))
						{
							continue;
						}

						// Reading the version info and icon is the expensive part, so do it here rather than on the UI thread
						item = new App(fullPath, FileVersionInfo.GetVersionInfo(fullPath));
					}
					catch
					{
						// Skip invalid paths and files that cannot be accessed
						continue;
					}

					Dispatcher.Invoke(() => Items.Add(item), DispatcherPriority.Background);

					// Give back control to the OS
					Thread.Sleep(5);
				}
			});

			UpdateThread.IsBackground = true;
			UpdateThread.Start();
		}

		readonly Thread UpdateThread = null;
		readonly AutoResetEvent SuspendUpdateThreadEvent = new AutoResetEvent(false);
		bool SuspendUpdateThread = false;
		bool IgnorePathBoxChanged = false;
		readonly ObservableCollection<App> Items = new ObservableCollection<App>();

		public string FileName
		{
			get => PathBox.Text;
			set => PathBox.Text = value;
		}

		/// <summary>
		/// Steam keeps a manifest per installed game in the "steamapps" directory of each library, which names the directory the game is installed to.
		/// </summary>
		static IEnumerable<string> GetSteamExecutables()
		{
			var libraryPaths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

			try
			{
				RegistryKey steamKey = Registry.LocalMachine.OpenSubKey(Environment.Is64BitOperatingSystem ? @"Software\Wow6432Node\Valve\Steam" : @"Software\Valve\Steam");
				string steamInstallPath = steamKey?.GetValue("InstallPath") as string;
				if (string.IsNullOrEmpty(steamInstallPath) || !Directory.Exists(steamInstallPath))
				{
					yield break;
				}

				libraryPaths.Add(steamInstallPath);

				string libraryConfig = File.ReadAllText(Path.Combine(steamInstallPath, "config", "libraryfolders.vdf"));
				foreach (Match match in new Regex("\"path\"\\s+\"(.+?)\"").Matches(libraryConfig))
				{
					libraryPaths.Add(match.Groups[1].Value.Replace("\\\\", "\\"));
				}
			}
			catch
			{
				// Continue with the libraries found so far
			}

			var installDirRegex = new Regex("\"installdir\"\\s+\"(.+?)\"", RegexOptions.IgnoreCase);

			foreach (string libraryPath in libraryPaths)
			{
				string steamAppsPath;
				string[] manifestPaths;

				try
				{
					steamAppsPath = Path.Combine(libraryPath, "steamapps");
					manifestPaths = Directory.GetFiles(steamAppsPath, "appmanifest_*.acf");
				}
				catch
				{
					// Skip libraries that no longer exist or cannot be accessed
					continue;
				}

				foreach (string manifestPath in manifestPaths)
				{
					string installPath;

					try
					{
						Match match = installDirRegex.Match(File.ReadAllText(manifestPath));
						if (!match.Success)
						{
							continue;
						}

						installPath = Path.Combine(steamAppsPath, "common", match.Groups[1].Value.Replace("\\\\", "\\"));
					}
					catch
					{
						// Skip manifests that cannot be read or contain invalid paths
						continue;
					}

					foreach (string path in EnumerateExecutablesInDirectory(installPath))
					{
						yield return path;
					}
				}
			}
		}

		/// <summary>
		/// The EA app (and Origin before it) installs games into subdirectories of a configurable library directory.
		/// </summary>
		static IEnumerable<string> GetOriginExecutables()
		{
			var libraryPaths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

			// Origin
			try
			{
				string originConfigPath = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "Origin", "local.xml");
				if (File.Exists(originConfigPath))
				{
					var originConfig = new XmlDocument();
					originConfig.Load(originConfigPath);

					XmlElement settings = originConfig["Settings"];
					if (settings != null)
					{
						foreach (XmlNode node in settings.ChildNodes)
						{
							if (node.Attributes?["key"]?.Value == "DownloadInPlaceDir" && node.Attributes["value"] != null)
							{
								libraryPaths.Add(node.Attributes["value"].Value.TrimEnd(Path.DirectorySeparatorChar));
							}
						}
					}
				}
			}
			catch
			{
				// Ignore a missing or invalid Origin configuration
			}

			// EA app
			try
			{
				string eaDesktopConfigPath = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Electronic Arts", "EA Desktop");
				if (Directory.Exists(eaDesktopConfigPath))
				{
					foreach (string userConfigPath in Directory.GetFiles(eaDesktopConfigPath, "user_*.ini"))
					{
						string libraryPath = new IniFile(userConfigPath).GetString(string.Empty, "user.downloadinplacedir");
						if (!string.IsNullOrEmpty(libraryPath))
						{
							libraryPaths.Add(libraryPath.TrimEnd(Path.DirectorySeparatorChar));
						}
					}
				}
			}
			catch
			{
				// Ignore a missing or invalid EA app configuration
			}

			foreach (string libraryPath in libraryPaths)
			{
				if (!Directory.Exists(libraryPath) || Path.GetPathRoot(libraryPath).TrimEnd(Path.DirectorySeparatorChar) == libraryPath)
				{
					// Avoid scanning an entire drive
					continue;
				}

				foreach (string path in EnumerateExecutablesInDirectory(libraryPath))
				{
					yield return path;
				}
			}
		}

		/// <summary>
		/// The Epic Games Launcher keeps a JSON manifest per installed game in "%ProgramData%\Epic\EpicGamesLauncher\Data\Manifests".
		/// </summary>
		static IEnumerable<string> GetEpicGamesExecutables()
		{
			string GetJsonString(string json, string key)
			{
				Match match = new Regex("\"" + Regex.Escape(key) + "\"\\s*:\\s*\"((?:[^\"\\\\]|\\\\.)*)\"").Match(json);
				if (!match.Success)
				{
					return null;
				}

				// Unescape the JSON string (only the escapes that can appear in paths are handled)
				return Regex.Replace(match.Groups[1].Value, @"\\(u[0-9a-fA-F]{4}|.)", escape =>
				{
					string value = escape.Groups[1].Value;
					return value.Length == 5 ? ((char)Convert.ToInt32(value.Substring(1), 16)).ToString() : value;
				});
			}

			string[] manifestPaths;

			try
			{
				string manifestsPath = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData), "Epic", "EpicGamesLauncher", "Data", "Manifests");
				manifestPaths = Directory.GetFiles(manifestsPath, "*.item");
			}
			catch
			{
				// The Epic Games Launcher is not installed
				yield break;
			}

			foreach (string manifestPath in manifestPaths)
			{
				string path;

				try
				{
					string manifest = File.ReadAllText(manifestPath);

					string installLocation = GetJsonString(manifest, "InstallLocation");
					string launchExecutable = GetJsonString(manifest, "LaunchExecutable");
					if (string.IsNullOrEmpty(installLocation) || string.IsNullOrEmpty(launchExecutable))
					{
						continue;
					}

					path = Path.Combine(installLocation, launchExecutable);
				}
				catch
				{
					// Skip manifests that cannot be read or contain invalid paths
					continue;
				}

				yield return path;
			}
		}

		/// <summary>
		/// GOG Galaxy registers each installed game in "HKLM\Software\GOG.com\Games\[id]", including the path to its executable.
		/// </summary>
		static IEnumerable<string> GetGogGalaxyExecutables()
		{
			RegistryKey gogGamesKey = null;
			string[] gogGameNames = null;

			try
			{
				gogGamesKey = Registry.LocalMachine.OpenSubKey(Environment.Is64BitOperatingSystem ? @"Software\Wow6432Node\GOG.com\Games" : @"Software\GOG.com\Games");
				gogGameNames = gogGamesKey?.GetSubKeyNames();
			}
			catch
			{
				// Ignore registry access errors
			}

			if (gogGamesKey == null || gogGameNames == null)
			{
				yield break;
			}

			using (gogGamesKey)
			{
				foreach (string gogGameName in gogGameNames)
				{
					string path = null;

					try
					{
						using (RegistryKey gogGameKey = gogGamesKey.OpenSubKey(gogGameName))
						{
							path = gogGameKey?.GetValue("exe") as string;
						}
					}
					catch
					{
						// Skip games whose registry key cannot be read
					}

					if (!string.IsNullOrEmpty(path))
					{
						yield return path;
					}
				}
			}
		}

		static IEnumerable<string> EnumerateExecutablesInDirectory(string rootDirectory)
		{
			var directories = new Queue<string>();
			directories.Enqueue(rootDirectory);

			while (directories.Count != 0)
			{
				string directory = directories.Dequeue();
				string[] files;

				try
				{
					// Ignore hidden directories and symlinks
					FileAttributes attributes = File.GetAttributes(directory);
					if (attributes.HasFlag(FileAttributes.Hidden) || attributes.HasFlag(FileAttributes.ReparsePoint))
					{
						continue;
					}

					files = Directory.GetFiles(directory, "*.exe");

					foreach (string subdirectory in Directory.EnumerateDirectories(directory))
					{
						if (IsUnlikelyGameDirectory(subdirectory))
						{
							continue;
						}

						directories.Enqueue(subdirectory);
					}
				}
				catch
				{
					// Skip directories that cannot be accessed
					continue;
				}

				foreach (string path in files)
				{
					if (IsUnlikelyGame(path))
					{
						continue;
					}

					yield return path;
				}
			}
		}

		static bool IsUnlikelyGame(string path)
		{
			// Exclude common installer, support and launcher executables
			return !Path.GetExtension(path).Equals(".exe", StringComparison.OrdinalIgnoreCase) ||
				path.ContainsIgnoreCase("activation") ||
				path.ContainsIgnoreCase("apputil") ||
				path.ContainsIgnoreCase("autorun") ||
				path.ContainsIgnoreCase("benchmark") ||
				path.ContainsIgnoreCase("cefprocess") ||
				path.ContainsIgnoreCase("compile") ||
				path.ContainsIgnoreCase("compress") ||
				path.ContainsIgnoreCase("config") ||
				path.ContainsIgnoreCase("console") ||
				path.ContainsIgnoreCase("convert") ||
				path.ContainsIgnoreCase("crash") ||
				path.ContainsIgnoreCase("dotnetfx") ||
				path.ContainsIgnoreCase("diagnostics") ||
				path.ContainsIgnoreCase("download") ||
				path.ContainsIgnoreCase("error") ||
				path.ContainsIgnoreCase("handler") ||
				path.ContainsIgnoreCase("helper") ||
				path.ContainsIgnoreCase("inject") ||
				path.ContainsIgnoreCase("install") ||
				path.ContainsIgnoreCase("launch") ||
				path.ContainsIgnoreCase("openvr") ||
				path.ContainsIgnoreCase("overlay") ||
				path.ContainsIgnoreCase("patch") ||
				path.ContainsIgnoreCase("plugin") ||
				path.ContainsIgnoreCase("redis") ||
				path.ContainsIgnoreCase("register") ||
				path.ContainsIgnoreCase("report") ||
				path.ContainsIgnoreCase("server") ||
				path.ContainsIgnoreCase("service") ||
				path.ContainsIgnoreCase("setup") ||
				path.ContainsIgnoreCase("steamvr") ||
				path.ContainsIgnoreCase("subprocess") ||
				path.ContainsIgnoreCase("support") ||
				path.ContainsIgnoreCase("tool") ||
				path.ContainsIgnoreCase("unins") ||
				path.ContainsIgnoreCase("update") ||
				path.ContainsIgnoreCase("util") ||
				path.ContainsIgnoreCase("validate") ||
				path.ContainsIgnoreCase("wallpaper") ||
				path.ContainsIgnoreCase("webengine") ||
				path.ContainsIgnoreCase("webview") ||
				path.Contains("7za") ||
				path.Contains("createdump") ||
				path.Contains("crs-") ||
				path.Contains("fossilize") ||
				path.Contains("fxc") ||
				path.Contains("Rpt") || // CrashRpt, SndRpt
				path.Contains("svc") ||
				path.Contains("SystemSoftware") ||
				path.Contains("TagesClient");
		}

		static bool IsUnlikelyGameDirectory(string searchPath)
		{
			// Expects a full path, with a trailing separator so that patterns like "\lib\" also match the last directory
			if (!searchPath.EndsWith(Path.DirectorySeparatorChar.ToString()))
			{
				searchPath += Path.DirectorySeparatorChar;
			}

			return
				searchPath.ContainsIgnoreCase("docs") ||
				searchPath.ContainsIgnoreCase("cache") ||
				searchPath.ContainsIgnoreCase("support") ||
				searchPath.Contains("Data") || // AppData, ProgramData, _Data
				searchPath.Contains("_CommonRedist") ||
				searchPath.Contains("__Installer") ||
				searchPath.Contains("\\$") ||
				searchPath.Contains("\\.") ||
				searchPath.Contains("\\Windows") ||
				searchPath.Contains("\\System Volume Information") ||
				searchPath.ContainsIgnoreCase("java") ||
				searchPath.ContainsIgnoreCase("steamvr") ||
				searchPath.Contains("\\Portal\\bin") ||
				searchPath.Contains("DotNet") ||
				searchPath.Contains("\\lib\\");
		}

		public void Cancel()
		{
			UpdateThread.Abort();
		}

		void OnBrowseClick(object sender, RoutedEventArgs e)
		{
			SuspendUpdateThread = true;

			var dlg = new OpenFileDialog
			{
				Filter = "Applications|*.exe",
				DefaultExt = ".exe",
				Multiselect = false,
				ValidateNames = true,
				CheckFileExists = true
			};

			if (dlg.ShowDialog() == true)
			{
				UpdateThread.Abort();

				PathBox.Focus();
				FileName = dlg.FileName;
			}
			else
			{
				SuspendUpdateThread = false;
				SuspendUpdateThreadEvent.Set();
			}
		}

		void OnPathGotFocus(object sender, RoutedEventArgs e)
		{
			Dispatcher.BeginInvoke(new Action(PathBox.SelectAll));
		}

		void OnPathTextChanged(object sender, TextChangedEventArgs e)
		{
			if (IgnorePathBoxChanged)
			{
				return;
			}

			var invalidChars = Path.GetInvalidPathChars();
			for (int i = 0; i < PathBox.Text.Length;)
			{
				if (invalidChars.Contains(PathBox.Text[i]))
				{
					PathBox.Text = PathBox.Text.Remove(i, 1);
				}
				else
				{
					i++;
				}
			}

			OnSortByChanged(sender, null);

			if (PathBox.IsFocused)
			{
				ItemsListBox.UnselectAll();
			}
		}

		void OnSortByChanged(object sender, SelectionChangedEventArgs e)
		{
			var view = CollectionViewSource.GetDefaultView(Items);

			if (PathBox != null && PathBox.Text != "Search" && !Path.IsPathRooted(PathBox.Text))
			{
				view.Filter = item => ((App)item).Path.ContainsIgnoreCase(PathBox.Text) || ((App)item).Name.ContainsIgnoreCase(PathBox.Text);
			}
			else
			{
				view.Filter = null;
			}

			view.SortDescriptions.Clear();
			switch (SortBy.SelectedIndex)
			{
				case 0:
					view.SortDescriptions.Add(new SortDescription(nameof(App.LastAccess), ListSortDirection.Descending));
					break;
				case 1:
					view.SortDescriptions.Add(new SortDescription(nameof(App.Name), ListSortDirection.Ascending));
					break;
				case 2:
					view.SortDescriptions.Add(new SortDescription(nameof(App.Name), ListSortDirection.Descending));
					break;
			}
		}

		void OnSelectionChanged(object sender, SelectionChangedEventArgs e)
		{
			if (ItemsListBox.SelectedItem is App item)
			{
				IgnorePathBoxChanged = true;
				FileName = item.Path;
				IgnorePathBoxChanged = false;

				ItemsListBox.ScrollIntoView(item);
			}
		}
	}
}
