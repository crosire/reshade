/*
 * Copyright (C) 2021 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause
 */

using System.Windows.Controls;

namespace ReShade.Setup.Pages
{
	public enum InstallOperation
	{
		Install,
		InstallLayer,
		Update,
		UpdateWithEffects,
		Uninstall,
		UninstallLayer,
		Finished
	}

	public partial class SelectOperationPage : Page
	{
		public SelectOperationPage()
		{
			InitializeComponent();
		}

		public InstallOperation SelectedOperation
		{
			get
			{
				if (UpdateButton.IsChecked == true)
				{
					return InstallOperation.Update;
				}
				if (ModifyButton.IsChecked == true)
				{
					return InstallOperation.UpdateWithEffects;
				}
				if (UninstallButton.IsChecked == true)
				{
					return InstallOperation.Uninstall;
				}

				return InstallOperation.Install;
			}
		}
	}
}
