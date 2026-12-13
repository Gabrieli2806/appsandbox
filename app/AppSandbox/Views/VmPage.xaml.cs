using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Navigation;

namespace AppSandbox.Views;

/// <summary>One VM: what it is, its hardware, its display settings and its snapshots.</summary>
public sealed partial class VmPage : Page
{
    private static AppState S => AppState.Current;

    private static readonly (string Value, string Note)[] Presets =
    [
        ("1280x720", "HD"), ("1600x900", "HD+"), ("1920x1080", "Full HD"), ("1920x1200", "16:10"),
        ("2560x1440", "QHD"), ("3440x1440", Loc.Get("Display_Ultrawide")), ("3840x2160", "4K"),
    ];
    private static readonly int[] Rates = [60, 120, 144];
    private static readonly int[] Bitrates = [0, 20, 40, 60, 80, 100, 120, 150, 200, 300];

    private string _id = "";
    private string _section = "overview";
    private bool _updating;
    private string _treeSignature = "";

    // What the lists on the page were last built from. The host reports its
    // state several times a second while any VM is being built or copied; a
    // list that is open, or a row being clicked, must not be rebuilt under
    // the pointer when nothing in it changed.
    private string _displayLists = "", _treeBuilt = "";

    public VmPage()
    {
        InitializeComponent();

        Loaded += (_, _) =>
        {
            S.Changed += Refresh;
            VmIcons.Changed += OnIconChanged;
            Refresh();
        };
        Unloaded += (_, _) =>
        {
            S.Changed -= Refresh;
            VmIcons.Changed -= OnIconChanged;
        };
    }

    protected override void OnNavigatedTo(NavigationEventArgs e)
    {
        string[] parts = (e.Parameter as string ?? "").Split('|');
        _id = parts[0];
        _section = parts.Length > 1 ? parts[1] : "overview";
    }

    private void OnIconChanged(string id)
    {
        if (id == _id) Refresh();
    }

    private VmInfo? Vm => S.Find(_id);

    private void Refresh()
    {
        if (Vm is not { } vm)
        {
            // Deleted while its page was open.
            MainWindow.Current?.ShowLibrary();
            return;
        }

        _updating = true;

        NameText.Text = vm.Name;
        SubText.Text = vm.OsLabel + " · " + vm.GpuLabel + (vm.Running && vm.AgentOnline ? " · " + Loc.Get("Vm_AgentConnected") : "");
        StatusBadge.Apply(vm, StatusText, StatusDot, StatusRing);

        var image = VmIcons.Get(vm);
        IconImage.Source = image;
        IconImage.Visibility = image is null ? Visibility.Collapsed : Visibility.Visible;
        OsGlyph.Glyph = VmActions.OsGlyph(vm);
        OpenWindowSwitch.IsOn = !vm.StartWithoutWindow;
        StartWindowCard.Visibility = vm.IsTemplate ? Visibility.Collapsed : Visibility.Visible;
        OsGlyph.Visibility = image is null ? Visibility.Visible : Visibility.Collapsed;

        var primary = VmActions.Primary(vm);
        PrimaryText.Text = primary.Label;
        PrimaryGlyph.Glyph = primary.Glyph;
        PrimaryButton.IsEnabled = primary.Enabled;
        PrimaryButton.Style = Forms.Res(vm.Running ? "DefaultButtonStyle" : "AccentButtonStyle");
        ToolTipService.SetToolTip(PrimaryButton, primary.Hint.Length > 0 ? primary.Hint : null);
        ShutDownButton.Visibility = vm.Running ? Visibility.Visible : Visibility.Collapsed;
        ShutDownButton.IsEnabled = vm.Running && !vm.Busy;

        if (vm.Progress is int percent)
        {
            Progress.Value = percent;
            Progress.Visibility = Visibility.Visible;
        }
        else
        {
            Progress.Visibility = Visibility.Collapsed;
        }

        ErrorBar.Message = vm.LastError;
        ErrorBar.IsOpen = vm.LastError.Length > 0;
        ErrorBar.Visibility = ErrorBar.IsOpen ? Visibility.Visible : Visibility.Collapsed;

        // Sections that do not apply to this VM are not offered.
        bool display = vm.DisplaySupported, snapshots = !vm.IsTemplate;
        DisplayTab.Visibility = display ? Visibility.Visible : Visibility.Collapsed;
        SnapshotsTab.Visibility = snapshots ? Visibility.Visible : Visibility.Collapsed;
        if ((_section == "display" && !display) || (_section == "snapshots" && !snapshots)) _section = "overview";
        foreach (var item in Sections.Items)
            if (item.Tag as string == _section && !item.IsSelected) Sections.SelectedItem = item;

        OverviewPanel.Visibility = _section == "overview" ? Visibility.Visible : Visibility.Collapsed;
        HardwarePanel.Visibility = _section == "hardware" ? Visibility.Visible : Visibility.Collapsed;
        DisplayPanel.Visibility = _section == "display" ? Visibility.Visible : Visibility.Collapsed;
        SnapshotsPanel.Visibility = _section == "snapshots" ? Visibility.Visible : Visibility.Collapsed;

        switch (_section)
        {
            case "hardware": RefreshHardware(vm); break;
            case "display": RefreshDisplay(vm); break;
            case "snapshots": RefreshSnapshots(vm); break;
            default: RefreshOverview(vm); break;
        }

        _updating = false;
    }

    private static void Fill(StackPanel rows, IEnumerable<(string Label, string Value)> facts)
    {
        rows.Children.Clear();
        foreach (var (label, value) in facts)
        {
            var grid = new Grid { ColumnSpacing = 16 };
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(160) });
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            grid.Children.Add(new TextBlock { Text = label, Foreground = Forms.Brush("TextFillColorSecondaryBrush") });
            var text = new TextBlock { Text = value, TextWrapping = TextWrapping.Wrap, IsTextSelectionEnabled = true };
            Grid.SetColumn(text, 1);
            grid.Children.Add(text);
            rows.Children.Add(grid);
        }
    }

    // ---------------------------------------------------------------- Overview

    private void RefreshOverview(VmInfo vm)
    {
        var facts = new List<(string, string)>
        {
            (Loc.Get("Fact_Status"), vm.Status.Label),
            (Loc.Get("Fact_Os"), vm.OsLabel + (vm.IsTemplate ? " " + Loc.Get("Fact_TemplateSuffix") : "")),
            (Loc.Get("Fact_Agent"), Loc.Get(vm.IsOther ? "Agent_NotUsed" : !vm.Running ? "Agent_VmOff" : vm.AgentOnline ? "Agent_Connected" : "Agent_NotConnected")),
            (Loc.Get("Label_Network"), vm.NetworkLabel),
        };

        // NAT: the address the VM gets. A manual-install VM needs it set by
        // hand; the gateway is the .1 of its /24.
        if (vm.NatIp.Length > 0)
        {
            int dot = vm.NatIp.LastIndexOf('.');
            facts.Add((Loc.Get("Fact_Ip"), vm.NatIp + "/24" + (dot > 0 ? " · " + Loc.GetFormat("Fact_Gateway", vm.NatIp[..dot] + ".1") : "")));
        }
        if (vm.SshEnabled && vm.SshPort > 0) facts.Add(("SSH", "localhost:" + vm.SshPort + (vm.SshState == 4 ? " " + Loc.Get("Fact_KeyDeployedSuffix") : "")));
        if (vm.HasSnapshots) facts.Add((Loc.Get("Fact_BootsFrom"), DiskChoiceOf(vm).Path(vm)));
        if (vm.DiskDirectory.Length > 0) facts.Add((Loc.Get("Fact_DiskFolder"), vm.DiskDirectory));
        Fill(OverviewRows, facts);

        FilesCard.Visibility = vm.VmFolder.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
        FolderText.Text = vm.VmFolder;

        bool tools = vm.IsWindows && !vm.IsTemplate;
        ToolsCard.Visibility = tools ? Visibility.Visible : Visibility.Collapsed;
        if (!tools) return;

        bool auto = S.Host.AutoUpdateGuestTools;
        ToolsText.Text =
            Loc.Get(vm.UpdatingTools ? "Tools_Copying"
            : !vm.InstallComplete ? "Tools_NotYet"
            : vm.GuestToolsOutdated ? (auto ? "Tools_OutdatedAuto" : "Tools_OutdatedManual")
            : "Tools_UpToDate");
        ToolsButton.IsEnabled = !vm.Running && !vm.Busy && vm.InstallComplete;
        ToolsButton.Style = Forms.Res(vm.GuestToolsOutdated ? "AccentButtonStyle" : "DefaultButtonStyle");
        ToolTipService.SetToolTip(ToolsButton, vm.Running ? Loc.Get("Tools_ShutDownFirst") : null);
    }

    // ---------------------------------------------------------------- Hardware

    private void RefreshHardware(VmInfo vm)
    {
        Fill(HardwareRows,
        [
            (Loc.Get("Label_Processors"), vm.CpuCores == 1 ? Loc.Get("Unit_OneCore") : Loc.GetFormat("Unit_Cores", vm.CpuCores)),
            (Loc.Get("Label_Memory"), $"{VmInfo.RamLabel(vm.RamMb)} ({vm.RamMb} MB)"),
            (Loc.Get("Label_Disk"), vm.HddGb + " GB"),
            (Loc.Get("Label_Gpu"), vm.GpuLabel),
            (Loc.Get("Label_Network"), vm.NetworkLabel),
        ]);
        EditButton.IsEnabled = !vm.Running && !vm.Busy;
        ToolTipService.SetToolTip(EditButton, EditButton.IsEnabled ? null : Loc.Get("Hardware_StopToEdit"));
    }

    // ---------------------------------------------------------------- Display

    private void RefreshDisplay(VmInfo vm)
    {
        int driver = vm.DisplayDriver;
        bool auto = S.Host.AutoUpdateGuestTools;

        DisplayUpdateButton.Visibility = driver == 0 && !vm.Running && !vm.Busy ? Visibility.Visible : Visibility.Collapsed;
        if (driver == 0)
        {
            DisplayNote.Severity = InfoBarSeverity.Warning;
            DisplayNote.Title = Loc.Get("DisplayOld_Title");
            DisplayNote.Message = Loc.Get(vm.Running
                ? auto ? "DisplayOld_RunningAuto" : "DisplayOld_RunningManual"
                : "DisplayOld_Stopped");
        }
        else if (driver >= 2)
        {
            DisplayNote.Severity = InfoBarSeverity.Success;
            DisplayNote.Title = "";
            DisplayNote.Message = Loc.Get("Display_Supported");
        }
        else
        {
            DisplayNote.Severity = InfoBarSeverity.Informational;
            DisplayNote.Title = "";
            DisplayNote.Message = Loc.Get(vm.Running ? "Display_OpenWindow" : "Display_SavedNow");
        }

        string lists = $"{vm.DisplayResolution}|{vm.DisplayHz}|{vm.DisplayBitrate}";
        if (lists != _displayLists)
        {
            _displayLists = lists;
            FillDisplayLists(vm);
        }

        bool performance = vm.DisplayPerformance;
        Forms.SelectTag(StreamCombo, performance ? "performance" : "quality");
        int video = vm.DisplayVideo;
        StreamNote.Text =
            performance && video == 1 ? (vm.DisplayVideoCodec.Length > 0 ? Loc.GetFormat("Stream_ActiveCodec", vm.DisplayVideoCodec) : Loc.Get("Stream_Active"))
            : performance && driver is >= 0 and < 3 ? Loc.Get("Stream_NeedsDriver")
            : performance && video == 2 ? Loc.Get("Stream_NotActive")
            : performance && video == 0 ? Loc.Get("Common_Starting")
            : performance ? Loc.Get("Stream_Applied")
            : "";
        StreamNote.Visibility = StreamNote.Text.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
        StreamOptions.Visibility = performance ? Visibility.Visible : Visibility.Collapsed;

        Forms.SelectTag(CodecCombo, vm.DisplayCodec);
        string inUse = vm.DisplayVideoCodec.Length > 0 ? Loc.GetFormat("Codec_InUse", vm.DisplayVideoCodec) + " " : "";
        CodecNote.Text = inUse + Loc.Get(
            vm.DisplayCodec != "h264" && !S.Host.HevcDecoder ? "Codec_NeedsHevc"
            : vm.DisplayCodec == "auto" ? "Codec_AutoNote"
            : "Codec_BitrateNote");
    }

    /// <summary>Resolution (Adaptive, the presets, and whatever else is saved), refresh rate and bit rate.</summary>
    private void FillDisplayLists(VmInfo vm)
    {
        ResolutionCombo.Items.Clear();
        ResolutionCombo.Items.Add(new ComboBoxItem { Content = Loc.Get("Display_Adaptive"), Tag = "adaptive" });
        foreach (var (value, note) in Presets)
            ResolutionCombo.Items.Add(new ComboBoxItem { Content = value.Replace("x", " × ") + "  ·  " + note, Tag = value });
        if (vm.DisplayResolution != "adaptive" && Presets.All(p => p.Value != vm.DisplayResolution))
            ResolutionCombo.Items.Add(new ComboBoxItem { Content = vm.DisplayResolution.Replace("x", " × "), Tag = vm.DisplayResolution });
        Forms.SelectTag(ResolutionCombo, vm.DisplayResolution);

        RateCombo.Items.Clear();
        foreach (int rate in Rates.Contains(vm.DisplayHz) ? Rates : [.. Rates, vm.DisplayHz])
            RateCombo.Items.Add(new ComboBoxItem { Content = rate + " Hz", Tag = rate });
        Forms.SelectTag(RateCombo, vm.DisplayHz);

        BitrateCombo.Items.Clear();
        foreach (int rate in Bitrates.Contains(vm.DisplayBitrate) ? Bitrates : [.. Bitrates, vm.DisplayBitrate])
            BitrateCombo.Items.Add(new ComboBoxItem { Content = rate == 0 ? Loc.Get("Display_BitrateAuto") : rate + " Mbit/s", Tag = rate });
        Forms.SelectTag(BitrateCombo, vm.DisplayBitrate);
    }

    private void Resolution_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_updating || Vm is not { } vm || ResolutionCombo.SelectedItem is not ComboBoxItem { Tag: string resolution }) return;
        HostBridge.Send("setDisplayMode", ("vmId", vm.Id), ("resolution", resolution), ("hz", vm.DisplayHz));
    }

    private void Rate_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_updating || Vm is not { } vm || RateCombo.SelectedItem is not ComboBoxItem { Tag: int hz }) return;
        HostBridge.Send("setDisplayMode", ("vmId", vm.Id), ("resolution", vm.DisplayResolution), ("hz", hz));
    }

    private void Stream_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_updating || Vm is not { } vm || StreamCombo.SelectedItem is not ComboBoxItem { Tag: string mode }) return;
        HostBridge.Send("setPerformanceMode", ("vmId", vm.Id), ("enabled", mode == "performance"));
    }

    private void OpenWindow_Toggled(object sender, RoutedEventArgs e)
    {
        if (_updating || Vm is not { } vm) return;
        HostBridge.Send("setStartWithoutWindow", ("vmId", vm.Id), ("value", !OpenWindowSwitch.IsOn));
    }

    private void Codec_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_updating || Vm is not { } vm || CodecCombo.SelectedItem is not ComboBoxItem { Tag: string codec }) return;
        HostBridge.Send("setVideoCodec", ("vmId", vm.Id), ("codec", codec));
    }

    private void Bitrate_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_updating || Vm is not { } vm || BitrateCombo.SelectedItem is not ComboBoxItem { Tag: int mbps }) return;
        HostBridge.Send("setVideoBitrate", ("vmId", vm.Id), ("mbps", mbps));
    }

    // ---------------------------------------------------------------- Snapshots

    private static DiskChoice DiskChoiceOf(VmInfo vm) => S.DiskChoices.TryGetValue(vm.Id, out var picked) ? picked : DiskChoice.Current;

    private void RefreshSnapshots(VmInfo vm)
    {
        bool locked = vm.Running || vm.BuildingVhdx || vm.Busy;
        var choice = DiskChoiceOf(vm);
        var current = DiskChoice.Current.Resolve(vm);
        var selected = choice.Resolve(vm);

        if (_treeSignature != vm.SnapshotSignature)
        {
            _treeSignature = vm.SnapshotSignature;
            SnapshotWarn.Visibility = Visibility.Collapsed;
        }

        SnapshotCurrent.Text = Loc.GetFormat("Snap_Current", DiskChoice.Current.Path(vm));
        SnapshotHelp.Text = Loc.Get(locked ? "Snap_Locked"
            : !vm.HasSnapshots ? "Snap_None"
            : choice.IsCurrent ? "Snap_ResumeCurrent"
            : selected.BranchIndex >= 0 ? "Snap_ResumeBranch"
            : "Snap_NewBranchFrom");

        bool editable = selected.SnapshotOf(vm) is not null || selected.BranchOf(vm) is not null;
        SnapshotNew.IsEnabled = !locked;
        SnapshotRename.IsEnabled = !locked && editable;
        SnapshotDelete.IsEnabled = !locked && editable;
        SnapshotFlatten.IsEnabled = !locked && vm.HasSnapshots;

        string built = $"{vm.SnapshotSignature}|{current}|{selected}|{locked}";
        if (built == _treeBuilt) return;
        _treeBuilt = built;

        SnapshotTree.Children.Clear();

        void Add(DiskChoice value, int depth, string name, string meta)
        {
            var text = new StackPanel { Spacing = 1 };
            text.Children.Add(new TextBlock { Text = name + (value == current ? " " + Loc.Get("Snap_CurrentSuffix") : "") });
            if (meta.Length > 0) text.Children.Add(Forms.Caption(meta));

            var row = new RadioButton
            {
                GroupName = "disk",
                Content = text,
                IsChecked = value == selected,
                IsEnabled = !locked,
                Margin = new Thickness(depth * 28, 0, 0, 0),
            };
            row.Checked += (_, _) =>
            {
                if (_updating || Vm is not { } now) return;
                SnapshotWarn.Visibility = Visibility.Collapsed;

                // Picking the disk the VM is already on is "no choice": the next
                // start just resumes it.
                if (!now.HasSnapshots || value == DiskChoice.Current.Resolve(now)) S.DiskChoices.Remove(now.Id);
                else S.DiskChoices[now.Id] = value;
                Refresh();
            };
            SnapshotTree.Children.Add(row);
        }

        void AddBranches(IReadOnlyList<SnapshotBranch> branches, int snapIndex, int depth)
        {
            for (int b = 0; b < branches.Count; b++)
            {
                string meta = branches[b].Date.Length > 0 ? Loc.GetFormat("Snap_Modified", branches[b].Date) : "";
                if (branches[b].SizeGb.Length > 0) meta += (meta.Length > 0 ? " · " : "") + Loc.GetFormat("Snap_SizeWithParents", branches[b].SizeGb);
                Add(new(snapIndex, b), depth, branches[b].Name.Length > 0 ? branches[b].Name : Loc.GetFormat("Disk_BranchNumber", b + 1), meta);
            }
        }

        // A snapshot sits under the one it was taken on, after that one's branches.
        void AddSnapshots(int parent, int depth)
        {
            for (int i = 0; i < vm.Snapshots.Count; i++)
            {
                if (vm.Snapshots[i].Parent != parent || depth > 64) continue;
                var snapshot = vm.Snapshots[i];
                Add(new(i, -1), depth, snapshot.Name, (snapshot.Date.Length > 0 ? Loc.GetFormat("Snap_Created", snapshot.Date) + " · " : "") + Loc.Get("Snap_NewBranchOnStart"));
                AddBranches(snapshot.Branches, i, depth + 1);
                AddSnapshots(i, depth + 1);
            }
        }

        Add(DiskChoice.Base, 0, Loc.Get("Disk_Base"), Loc.Get(vm.HasSnapshots ? "Snap_NewBranchOnStart" : "Snap_OriginalDisk"));
        if (vm.HasSnapshots)
        {
            AddBranches(vm.BaseBranches, -2, 1);
            AddSnapshots(-2, 1);
        }
    }

    /// <summary>The VM again after a question was open, if its snapshots are still the ones that were asked about.</summary>
    private VmInfo? Unchanged(string tree)
    {
        if (Vm is not { } vm || vm.Running || vm.BuildingVhdx) return null;
        if (vm.SnapshotSignature == tree) return vm;

        SnapshotWarn.Text = Loc.Get("Snap_ChangedWarn");
        SnapshotWarn.Visibility = Visibility.Visible;
        return null;
    }

    private async void SnapshotNew_Click(object sender, RoutedEventArgs e)
    {
        if (Vm is not { } vm || vm.Running || vm.BuildingVhdx) return;
        string tree = vm.SnapshotSignature;

        string? name = await Dialogs.Prompt(Loc.Get("Snap_NewTitle"),
            Loc.Get("Snap_NewMessage"),
            Loc.Get("Snap_NameLabel"), Loc.GetFormat("Snap_DefaultName", vm.Snapshots.Count + 1), Loc.Get("Common_Create"));
        if (name is null || Unchanged(tree) is not { } now) return;
        HostBridge.Send("snapTake", ("vmId", now.Id), ("name", name));
    }

    private async void SnapshotRename_Click(object sender, RoutedEventArgs e)
    {
        if (Vm is not { } vm || vm.Running || vm.BuildingVhdx) return;
        var selected = DiskChoiceOf(vm).Resolve(vm);
        string? old = selected.BranchOf(vm)?.Name ?? selected.SnapshotOf(vm)?.Name;
        if (old is null) return;
        string tree = vm.SnapshotSignature;

        string? name = await Dialogs.Prompt(Loc.Get("Rename_Title"), Loc.Get("Rename_Message"), Loc.Get("Rename_Label"), old, Loc.Get("Rename_Confirm"));
        if (name is null || name == old || Unchanged(tree) is not { } now) return;

        if (selected.BranchIndex >= 0)
            HostBridge.Send("snapRename", ("vmId", now.Id), ("snapIndex", selected.SnapIndex), ("name", name), ("branchIndex", selected.BranchIndex));
        else
            HostBridge.Send("snapRename", ("vmId", now.Id), ("snapIndex", selected.SnapIndex), ("name", name));
    }

    private async void SnapshotDelete_Click(object sender, RoutedEventArgs e)
    {
        if (Vm is not { } vm || vm.Running || vm.BuildingVhdx) return;
        var selected = DiskChoiceOf(vm).Resolve(vm);
        var branch = selected.BranchOf(vm);
        var snapshot = selected.SnapshotOf(vm);
        if (branch is null && snapshot is null) return;
        string tree = vm.SnapshotSignature;

        if (branch is null)
        {
            // A snapshot other snapshots were taken on holds their parent disk.
            var child = vm.Snapshots.FirstOrDefault(s => s.Parent == selected.SnapIndex);
            if (child is not null)
            {
                await Dialogs.Alert(Loc.Get("Snap_InUseTitle"),
                    Loc.GetFormat("Snap_InUseMessage", child.Name, snapshot!.Name));
                return;
            }
        }

        bool confirmed = await Dialogs.Confirm(Loc.Get(branch is not null ? "Snap_DeleteBranchTitle" : "Snap_DeleteSnapshotTitle"),
            branch is not null ? Loc.GetFormat("Snap_DeleteBranchMessage", branch.Name)
                               : Loc.GetFormat("Snap_DeleteSnapshotMessage", snapshot!.Name),
            Loc.Get("Common_Delete"), destructive: true);
        if (!confirmed || Unchanged(tree) is not { } now) return;

        S.DiskChoices.Remove(now.Id);
        if (branch is not null)
            HostBridge.Send("snapDeleteBranch", ("vmId", now.Id), ("snapIndex", selected.SnapIndex), ("branchIndex", selected.BranchIndex));
        else
            HostBridge.Send("snapDelete", ("vmId", now.Id), ("snapIndex", selected.SnapIndex));
    }

    /// <summary>Keep only the current state: it becomes the main disk and every snapshot goes.</summary>
    private async void SnapshotFlatten_Click(object sender, RoutedEventArgs e)
    {
        if (Vm is not { } vm || vm.Running || vm.BuildingVhdx || !vm.HasSnapshots) return;
        string tree = vm.SnapshotSignature;

        bool confirmed = await Dialogs.Confirm(Loc.Get("Snap_FlattenTitle"),
            Loc.GetFormat("Snap_FlattenMessage", DiskChoice.Current.Path(vm)),
            Loc.Get("Snap_FlattenConfirm"), destructive: true);
        if (!confirmed || Unchanged(tree) is not { } now) return;

        S.DiskChoices.Remove(now.Id);
        HostBridge.Send("snapFlatten", ("vmId", now.Id));
    }

    // ---------------------------------------------------------------- Actions

    private void Sections_SelectionChanged(SelectorBar sender, SelectorBarSelectionChangedEventArgs args)
    {
        if (_updating || sender.SelectedItem?.Tag is not string section) return;
        _section = section;
        _displayLists = _treeBuilt = "";
        Refresh();
    }

    private void Back_Click(object sender, RoutedEventArgs e) => MainWindow.Current?.ShowLibrary();

    private void Primary_Click(object sender, RoutedEventArgs e) { if (Vm is { } vm) VmActions.RunPrimary(vm); }

    private void ShutDown_Click(object sender, RoutedEventArgs e) { if (Vm is { } vm) VmActions.ShutDown(vm); }

    private void More_Click(object sender, RoutedEventArgs e)
    {
        if (Vm is { } vm)
            VmActions.Menu(vm, onVmPage: true).ShowAt(MoreButton, new Microsoft.UI.Xaml.Controls.Primitives.FlyoutShowOptions { Placement = Microsoft.UI.Xaml.Controls.Primitives.FlyoutPlacementMode.BottomEdgeAlignedRight });
    }

    private void Edit_Click(object sender, RoutedEventArgs e) => _ = EditVmDialog.ShowAsync(_id);

    private void UpdateTools_Click(object sender, RoutedEventArgs e) { if (Vm is { } vm) _ = VmActions.UpdateGuestTools(vm); }

    private void OpenFolder_Click(object sender, RoutedEventArgs e) => HostBridge.Send("openVmFolder", ("vmId", _id));

    private void CopyPath_Click(object sender, RoutedEventArgs e) => HostBridge.Send("copyVmPath", ("vmId", _id));

    private void ErrorBar_Close(InfoBar sender, object args) => HostBridge.Send("dismissVmError", ("vmId", _id));
}
