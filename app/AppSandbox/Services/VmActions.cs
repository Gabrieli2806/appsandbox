using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace AppSandbox.Services;

/// <summary>
/// What can be done to a VM, with the questions that go first. Cards, the VM
/// page and menus all come here, so each action asks the same thing wherever
/// it is started from.
/// </summary>
public static class VmActions
{
    private static AppState S => AppState.Current;

    /// <summary>Connect when it runs, Start when it does not: the button a VM leads with.</summary>
    public static (string Label, string Glyph, bool Enabled, string Hint) Primary(VmInfo vm)
    {
        if (vm.Running) return (Loc.Get("Action_Connect"), "", !vm.Busy && !vm.IsTemplate, Loc.Get("Action_ConnectHint"));
        bool enabled = !vm.Busy && !S.Exiting && S.CanUseVms;
        return (Loc.Get("Action_Start"), "", enabled, S.Exiting ? Loc.Get("Action_StartExitingHint") : "");
    }

    public static void RunPrimary(VmInfo vm)
    {
        if (vm.Running) Connect(vm);
        else _ = Start(vm);
    }

    public static void Connect(VmInfo vm) => HostBridge.Send("connectIddVm", ("vmId", vm.Id));

    /// <summary>
    /// Starts the VM from the disk picked in its snapshot list. A frozen disk
    /// (the base or a snapshot) is never written to: the VM starts on a new
    /// branch of it, which gets a name first.
    /// </summary>
    public static async Task Start(VmInfo vm)
    {
        if (vm.Running || vm.BuildingVhdx) return;

        var choice = S.DiskChoices.TryGetValue(vm.Id, out var picked) ? picked : DiskChoice.Current;
        if (!choice.StartsNewBranch)
        {
            HostBridge.Send("startVm", ("vmId", vm.Id), ("snapIndex", choice.SnapIndex), ("branchIndex", choice.BranchIndex));
            return;
        }

        string tree = vm.SnapshotSignature;
        string parent = choice.SnapIndex == -2 ? Loc.Get("Disk_Base") : choice.SnapshotOf(vm)?.Name ?? Loc.Get("Branch_TheSnapshot");
        string? name = await Dialogs.Prompt(Loc.Get("Branch_NewTitle"),
            Loc.GetFormat("Branch_NewMessage", parent),
            Loc.Get("Branch_NameLabel"), DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss"), Loc.Get("Branch_Boot"));
        if (name is null) return;

        // The question was open for a while: the VM may have changed under it.
        var now = S.Find(vm.Id);
        if (now is null || now.Running || now.BuildingVhdx) return;
        if (now.SnapshotSignature != tree)
        {
            await Dialogs.Alert(Loc.Get("SnapshotsChanged_Title"), Loc.Get("SnapshotsChanged_Message"));
            return;
        }

        S.DiskChoices.Remove(vm.Id);
        HostBridge.Send("startVm", ("vmId", vm.Id), ("snapIndex", choice.SnapIndex), ("branchIndex", choice.BranchIndex), ("branchName", name));
    }

    public static void ShutDown(VmInfo vm) => HostBridge.Send("shutdownVm", ("vmId", vm.Id));

    /// <summary>Export into a folder the user picks (a &lt;name&gt;.asbvm folder is made there).</summary>
    public static async Task Export(VmInfo vm)
    {
        if (await Pickers.Folder() is { } folder) HostBridge.Send("exportVm", ("vmId", vm.Id), ("path", folder));
    }

    public static async Task ChangeIcon(VmInfo vm)
    {
        if (await Pickers.File(".png", ".ico") is { } image) HostBridge.Send("setVmIcon", ("vmId", vm.Id), ("path", image));
    }

    /// <summary>An App Sandbox export (its vm.json, or a VM folder's disk.vhdx) or any .vhdx.</summary>
    public static async Task Import()
    {
        if (await Pickers.File(".json", ".vhdx") is { } source) HostBridge.Send("importVm", ("path", source));
    }

    public static async Task ForceStop(VmInfo vm)
    {
        if (vm.IsTemplate)
        {
            if (await Dialogs.Confirm(Loc.Get("TemplateCancel_Title"),
                    Loc.GetFormat("TemplateCancel_Message", vm.Name), Loc.Get("TemplateCancel_Confirm"), destructive: true))
            {
                // The host turns a running VM off as part of deleting it.
                HostBridge.Send("deleteVm", ("vmId", vm.Id));
            }
            return;
        }

        if (!UiSettings.Current.SkipForceStopWarning)
        {
            var (confirmed, dontAsk) = await Dialogs.ConfirmWithOptOut(Loc.Get("ForceStop_Title"),
                Loc.GetFormat("ForceStop_Message", vm.Name),
                Loc.Get("ForceStop_Confirm"));
            if (!confirmed) return;
            if (dontAsk)
            {
                UiSettings.Current.SkipForceStopWarning = true;
                UiSettings.Current.Save();
            }
        }

        HostBridge.Send("stopVm", ("vmId", vm.Id));
    }

    public static async Task Delete(VmInfo vm)
    {
        if (await Dialogs.Confirm(Loc.Get("DeleteVm_Title"),
                Loc.GetFormat("DeleteVm_Message", vm.Name) +
                (vm.Running ? "\n\n" + Loc.Get("DeleteVm_RunningNote") : ""), Loc.Get("Common_Delete"), destructive: true))
        {
            HostBridge.Send("deleteVm", ("vmId", vm.Id));
        }
    }

    public static async Task UpdateGuestTools(VmInfo vm)
    {
        if (await Dialogs.Confirm(Loc.Get("UpdateTools_Title"),
                Loc.GetFormat("UpdateTools_Message", vm.Name),
                Loc.Get("UpdateTools_Confirm")))
        {
            HostBridge.Send("updateGuestTools", ("vmId", vm.Id));
        }
    }

    public static void OpenSsh(VmInfo vm) => HostBridge.Send("sshConnect", ("vmId", vm.Id));

    /// <summary>The "more" menu of a VM: the same entries on its card and on its page.</summary>
    public static MenuFlyout Menu(VmInfo vm, bool onVmPage)
    {
        var menu = new MenuFlyout();

        void Add(string text, string glyph, bool enabled, Action run)
        {
            var item = new MenuFlyoutItem { Text = text, Icon = new FontIcon { Glyph = glyph }, IsEnabled = enabled };
            item.Click += (_, _) => run();
            menu.Items.Add(item);
        }

        bool busy = vm.Busy, running = vm.Running;

        if (!onVmPage) Add(Loc.Get("Menu_OpenSettings"), "", true, () => MainWindow.Current?.OpenVm(vm.Id));
        Add(Loc.Get("Action_ShutDown"), "", running && !busy, () => ShutDown(vm));
        Add(Loc.Get("Action_ForceStop"), "", running && !busy, () => _ = ForceStop(vm));
        if (!vm.IsTemplate) Add(Loc.Get("Menu_Snapshots"), "", !busy, () => MainWindow.Current?.OpenVm(vm.Id, "snapshots"));
        menu.Items.Add(new MenuFlyoutSeparator());

        Add(Loc.Get("Menu_Export"), "", !running && !busy && !vm.IsTemplate, () => _ = Export(vm));
        if (vm.IsOther && vm.HasIso)
            Add(Loc.Get("Menu_RemoveIso"), "", !running && !busy, () => HostBridge.Send("ejectIso", ("vmId", vm.Id)));

        if (!vm.IsTemplate)
        {
            Add(Loc.Get("Menu_ChangeIcon"), "", true, () => _ = ChangeIcon(vm));
            if (vm.IconVersion != 0) Add(Loc.Get("Menu_DefaultIcon"), "", true, () => HostBridge.Send("clearVmIcon", ("vmId", vm.Id)));
            Add(Loc.Get("Menu_DesktopShortcut"), "", true, () => HostBridge.Send("createShortcut", ("vmId", vm.Id), ("where", "desktop")));
            Add(Loc.Get("Menu_StartMenu"), "", true, () => HostBridge.Send("createShortcut", ("vmId", vm.Id), ("where", "start")));
        }

        if (vm.VmFolder.Length > 0)
        {
            Add(Loc.Get("Menu_OpenFolder"), "", vm.PendingOp != "deleting", () => HostBridge.Send("openVmFolder", ("vmId", vm.Id)));
            Add(Loc.Get("Menu_CopyFolderPath"), "", true, () => HostBridge.Send("copyVmPath", ("vmId", vm.Id)));
        }

        if (vm.SshEnabled) Add(Loc.Get("Menu_OpenSsh"), "", vm.SshReady, () => OpenSsh(vm));

        menu.Items.Add(new MenuFlyoutSeparator());
        Add(Loc.Get("Menu_DeleteVm"), "", !busy, () => _ = Delete(vm));
        return menu;
    }

    /// <summary>The glyph a VM is known by when it has no picture of its own.</summary>
    public static string OsGlyph(VmInfo vm) => vm.IsWindows ? "" : "";
}
