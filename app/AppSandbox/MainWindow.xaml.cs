using AdaptiveNav = G2806.Common.Controls.AdaptiveNav;
using AdaptiveNavOptions = G2806.Common.Controls.AdaptiveNavOptions;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace AppSandbox;

/// <summary>
/// The shell: title bar, navigation, the notice bar, and what has to outlive
/// any one page — the notification-area icon and its menu, and the link to
/// the native host that runs the VMs. Pages are XAML (Views/*Page.xaml) and
/// read their state from <see cref="AppState"/>.
/// </summary>
public sealed partial class MainWindow : Window
{
    public static new MainWindow? Current { get; private set; }

    private readonly nint _hwnd;
    private readonly TrayIcon _tray;
    private bool _closedTipShown;
    private ContentDialog? _question;
    private int _questionSeq;
    private readonly TrayMenuHost _trayMenu;
    private readonly DispatcherTimer _noticeTimer = new() { Interval = TimeSpan.FromSeconds(7) };
    private bool _allowClose, _selectingWithoutNavigation;
    private readonly AdaptiveNav _pane;

    private static AppState S => AppState.Current;

    public nint Handle => _hwnd;

    public MainWindow()
    {
        InitializeComponent();
        _pane = AdaptiveNav.Attach(NavView, AppTitleBar, new AdaptiveNavOptions { StartCollapsed = true });
        Current = this;

        // Centered, clamped to the work area; the family's minimum (below it the pages have nowhere to go).
        WindowSetup.Apply(this, new MainWindowOptions
        {
            Title = "App Sandbox",
            IconPath = @"Assets\AppSandbox.ico",
            Width = 1180,
            Height = 840,
            MinWidth = 760,
            MinHeight = 520,
        });
        SetTitleBar(AppTitleBar);
        _hwnd = this.GetHwnd();

        // The family convention: one click opens the menu, a double click the window. This process is
        // elevated and Explorer is not: its "the taskbar is back" broadcast has to be let through, or the
        // icon is lost when Explorer restarts.
        _tray = new TrayIcon(this, @"Assets\AppSandbox.ico", "App Sandbox") { AllowFromLowerIntegrity = true };
        _trayMenu = new TrayMenuHost(_tray, cursor =>
        {
            var menu = new TrayMenuWindow();
            menu.ShowNear(cursor);
            return menu;
        });
        _tray.OpenRequested += () => ShowPage(CurrentPageTag(), navigate: false);

        ThemeService.Instance.Initialize(this,
            AppearanceValues.ParseTheme(UiSettings.Current.Theme), AppearanceValues.ParseBackdrop(UiSettings.Current.Backdrop));

        _noticeTimer.Tick += (_, _) =>
        {
            _noticeTimer.Stop();
            NoticeBar.IsOpen = false;
        };

        AppWindow.Closing += OnClosing;
        Closed += OnClosed;
        // The host card fits only the open pane. It follows IsPaneOpen itself, not PaneOpening/PaneClosing:
        // the pane starts folded (StartCollapsed) without a PaneClosing, and the card squeezed into the
        // strip of icons hid them until the pane was opened and closed once.
        void SyncHostCard() => HostCard.Visibility = NavView.IsPaneOpen ? Visibility.Visible : Visibility.Collapsed;
        NavView.RegisterPropertyChangedCallback(NavigationView.IsPaneOpenProperty, (_, _) => SyncHostCard());
        NavView.Loaded += (_, _) => SyncHostCard();
        SyncHostCard();

        S.Attach();
        S.Changed += OnStateChanged;
        S.ExitChanged += OnExitChanged;
        S.Notice += ShowNotice;
        S.Alert += notice => _ = Dialogs.Alert(notice);
        S.Document += (kind, title, text) => _ = Dialogs.Document(kind, title, text);
        S.WindowRequested += (show, reason) =>
        {
            if (show) { ShowPage(CurrentPageTag(), navigate: false); return; }
            HideToTray();
            // The close button hid the window: say once where App Sandbox went.
            if (reason == "closed" && !_closedTipShown)
            {
                _closedTipShown = true;
                _tray.ShowBalloon("App Sandbox", Loc.Get("Tray_StillRunning"), false);
            }
        };
        S.PageRequested += page => ShowPage(page);
        S.Question += question => _ = AskAsync(question);
        S.QuestionClosed += seq => { if (_question is { } open && _questionSeq == seq) open.Hide(); };
        S.ExitRequested += ExitNow;

        _selectingWithoutNavigation = true;
        NavView.SelectedItem = NavView.MenuItems[0];
        _selectingWithoutNavigation = false;
        NavigateTo(typeof(LibraryPage));

        // The host starts last: from here on it may show its window-less
        // dialogs over this window and send messages to every page.
        if (HostBridge.Start(_hwnd, DispatcherQueue))
        {
            HostBridge.Send("uiReady");
        }
        else
        {
            ShowNotice(new("error", "", Loc.Get("Notice_EngineFailed")));
            UiSettings.Log("asb_host_start failed");
        }

        OnStateChanged();

        // The quick overview, once, on the first start that shows the window (not a VM shortcut).
        if (!App.StartInTray && !App.ShotMode)
        {
            DispatcherQueue.TryEnqueue(Microsoft.UI.Dispatching.DispatcherQueuePriority.Low, async () =>
            {
                await Task.Delay(700);
                await WelcomeDialog.ShowFirstTimeAsync();
            });
        }
#if DEBUG
        // Debug builds only: every page and dialog to PNG files, off screen (ASB_UI_SHOT).
        if (App.ShotMode)
            DispatcherQueue.TryEnqueue(async () => await ShotRunner.RunAsync(this,
                Environment.GetEnvironmentVariable("ASB_UI_SHOT_VM") ?? "", Environment.GetEnvironmentVariable("ASB_UI_SHOT_SNAPVM") ?? ""));
        // Debug builds only: open on a given page, for looking at the shell.
        // ASB_UI_PAGE = settings | activity | create | tray | vm:<id>|<section>
        if (Environment.GetEnvironmentVariable("ASB_UI_PAGE") is { Length: > 0 } page)
        {
            DispatcherQueue.TryEnqueue(Microsoft.UI.Dispatching.DispatcherQueuePriority.Low, async () =>
            {
                await Task.Delay(600);
                if (page.StartsWith("vm:", StringComparison.Ordinal)) ContentFrame.Navigate(typeof(VmPage), page[3..]);
                else if (page == "create") _ = CreateVmDialog.ShowAsync();
                else if (page == "tray") { GetCursorPos(out var cursor); new TrayMenuWindow().ShowNear(cursor); }
                else if (page.StartsWith("edit:", StringComparison.Ordinal)) _ = EditVmDialog.ShowAsync(page[5..]);
                else ShowPage(page);
            });
        }
#endif
    }

#if DEBUG
    // ASB_UI_PAGE=tray opens the menu without a click on the icon; TrayMenuHost has no public open.
    [System.Runtime.InteropServices.DllImport("user32.dll")]
    private static extern bool GetCursorPos(out global::Windows.Graphics.PointInt32 point);
#endif

    // ---------------------------------------------------------------- Navigation

    private void NavView_SelectionChanged(NavigationView sender, NavigationViewSelectionChangedEventArgs args)
    {
        if (_selectingWithoutNavigation) return;

        if (args.IsSettingsSelected)
        {
            NavigateTo(typeof(SettingsPage));
            return;
        }

        switch ((args.SelectedItem as NavigationViewItem)?.Tag?.ToString())
        {
            case "activity": NavigateTo(typeof(ActivityPage)); break;
            case "extras": NavigateTo(typeof(ExtrasPage)); break;
            default: NavigateTo(typeof(LibraryPage)); break;
        }
    }

    /// <summary>With a VM's page open the list's item is already the selected one: clicking it goes back to the list.</summary>
    private void NavView_ItemInvoked(NavigationView sender, NavigationViewItemInvokedEventArgs args)
    {
        if (!args.IsSettingsInvoked && args.InvokedItemContainer?.Tag as string == "library") NavigateTo(typeof(LibraryPage));
    }

    private void NavigateTo(Type page, object? parameter = null)
    {
        if (ContentFrame.Content?.GetType() == page && parameter is null) return;
        ContentFrame.Navigate(page, parameter);
    }

    /// <summary>Opens one VM's own page, from its card.</summary>
    public void OpenVm(string id, string section = "overview") => ContentFrame.Navigate(typeof(VmPage), id + "|" + section);

    /// <summary>Back to the list, as from a VM that was deleted.</summary>
    public void ShowLibrary() => NavigateTo(typeof(LibraryPage));

    private string CurrentPageTag() => ContentFrame.Content switch
    {
        SettingsPage => "settings",
        ActivityPage => "activity",
        ExtrasPage => "extras",
        _ => "library",
    };

    /// <summary>Brings the window back from the tray or from behind other windows, on the page it shows.</summary>
    public void BringUp() => ShowPage(CurrentPageTag(), navigate: false);

    /// <summary>Brings the window back from the tray or from behind other windows, on the page asked for.</summary>
    public void ShowPage(string page, bool navigate = true)
    {
        if (!App.ShotMode) this.BringToFront();
        if (!navigate) return;

        _selectingWithoutNavigation = true;
        NavView.SelectedItem = page switch
        {
            "settings" => NavView.SettingsItem,
            "activity" => NavView.MenuItems[1],
            "extras" => NavView.MenuItems[2],
            _ => NavView.MenuItems[0],
        };
        _selectingWithoutNavigation = false;

        NavigateTo(page switch
        {
            "settings" => typeof(SettingsPage),
            "activity" => typeof(ActivityPage),
            "extras" => typeof(ExtrasPage),
            _ => typeof(LibraryPage),
        });
    }

    // ---------------------------------------------------------------- State

    private void OnStateChanged()
    {
        int running = S.Vms.Count(vm => vm.Running);
        RunningBadge.Visibility = running > 0 ? Visibility.Visible : Visibility.Collapsed;
        RunningText.Text = RunningLabel(running);

        VmCountBadge.Visibility = S.Vms.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
        VmCountBadge.Value = S.Vms.Count;

        var host = S.Host;
        HostCpuText.Text = host.HostCores > 0 ? Loc.GetFormat("Host_CoresInUse", host.VmCores, host.HostCores) : "–";
        HostCpuBar.Value = host.HostCores > 0 ? Math.Min(1.0, (double)host.VmCores / host.HostCores) : 0;
        HostRamText.Text = host.HostRamMb > 0 ? $"{VmInfo.RamLabel(host.VmRamMb)} / {VmInfo.RamLabel(host.HostRamMb)}" : "–";
        HostRamBar.Value = host.HostRamMb > 0 ? Math.Min(1.0, (double)host.VmRamMb / host.HostRamMb) : 0;
        HostDiskText.Text = host.FreeGb >= 0 ? host.FreeGb + " GB" : "–";
        HostGpuText.Text = host.Gpus.Count == 0 ? "–" : host.Gpus[0].Name + (host.Gpus.Count > 1 ? " +" + (host.Gpus.Count - 1) : "");
        ToolTipService.SetToolTip(HostGpuText, host.Gpus.Count > 0 ? string.Join("\n", host.Gpus.Select(gpu => gpu.Name)) : null);

        _tray.Tooltip = running == 0 ? "App Sandbox" : "App Sandbox · " + RunningLabel(running);
    }

    /// <summary>"1 VM running", "3 VMs running".</summary>
    public static string RunningLabel(int running)
        => running == 1 ? Loc.Get("Running_One") : Loc.GetFormat("Running_Many", running);

    private void OnExitChanged()
    {
        ExitBar.IsOpen = S.Exiting;
        if (!S.Exiting) return;

        ExitBar.Title = Loc.Get("Exit_Title");
        ExitBar.Message = S.ExitRemaining == 1 ? Loc.Get("Exit_RemainingOne")
            : S.ExitRemaining > 1 ? Loc.GetFormat("Exit_RemainingMany", S.ExitRemaining)
            : Loc.Get("Exit_Done");

        // When Windows itself is signing out or restarting there is nothing to cancel.
        ExitCancelButton.Visibility = S.ExitForSession ? Visibility.Collapsed : Visibility.Visible;
    }

    private void ExitCancel_Click(object sender, RoutedEventArgs e) => HostBridge.Send("cancelExit");

    /// <summary>News from the host. Errors stay until closed; the rest leaves after a few seconds.</summary>
    public void ShowNotice(HostNotice notice)
    {
        // An error waits to be read: something lesser does not take its place.
        if (NoticeBar.IsOpen && NoticeBar.Severity == InfoBarSeverity.Error && notice.Kind != "error")
        {
            if (!AppWindow.IsVisible) _tray.ShowBalloon("App Sandbox", notice.Message, false);
            return;
        }

        NoticeBar.Severity = notice.Kind switch
        {
            "error" => InfoBarSeverity.Error,
            "warning" => InfoBarSeverity.Warning,
            "success" => InfoBarSeverity.Success,
            _ => InfoBarSeverity.Informational,
        };
        NoticeBar.Title = notice.Title;
        NoticeBar.Message = notice.Message;
        NoticeBar.IsOpen = true;

        _noticeTimer.Stop();
        if (notice.Kind != "error") _noticeTimer.Start();

        // With the window in the tray the bar is not seen: say it from the icon.
        if (!AppWindow.IsVisible) _tray.ShowBalloon("App Sandbox", notice.Message, notice.Kind is "error" or "warning");
    }

    // ---------------------------------------------------------------- Questions from the host

    /// <summary>
    /// A question the host waits on (exiting with VMs running, VMs that did not shut down). The window comes
    /// up first: tray Quit asks it while the window is hidden, and a ContentDialog needs it on screen.
    /// </summary>
#if DEBUG
    /// <summary>ShotRunner: show a host question without a host.</summary>
    public void AskForShot(HostQuestion q) => _ = AskAsync(q);
#endif

    private async Task AskAsync(HostQuestion q)
    {
        // The host keeps the question open until it gets an answer: always send one.
        string answer = "cancel";
        bool dontAsk = false;
        try
        {
            (answer, dontAsk) = await AskCoreAsync(q);
        }
        catch (Exception ex)
        {
            UiSettings.Log("Question " + q.Id + ": " + ex.Message);
        }
        finally
        {
            HostBridge.Send("answer", ("id", q.Id), ("seq", q.Seq), ("choice", answer), ("dontAsk", dontAsk));
        }
    }

    private async Task<(string Choice, bool DontAsk)> AskCoreAsync(HostQuestion q)
    {
        ShowPage(CurrentPageTag(), navigate: false);

        var body = new StackPanel { Spacing = 12 };
        var dialog = new ContentDialog { Content = body, CloseButtonText = Loc.Get("Common_Cancel") };
        CheckBox? always = null;
        Func<ContentDialogResult, string> choice;

        if (q.Id == "exitTimeout")
        {
            dialog.Title = q.Count == 1 ? Loc.Get("ExitTimeout_TitleOne") : Loc.GetFormat("ExitTimeout_Title", q.Count);
            body.Children.Add(Text(Loc.GetFormat("ExitTimeout_Message", q.Names)));
            dialog.PrimaryButtonText = Loc.Get("ExitTimeout_Force");
            dialog.SecondaryButtonText = Loc.Get("ExitTimeout_Wait");
            dialog.CloseButtonText = Loc.Get("ExitTimeout_DontExit");
            dialog.DefaultButton = ContentDialogButton.Secondary;
            choice = r => r switch { ContentDialogResult.Primary => "force", ContentDialogResult.Secondary => "wait", _ => "cancel" };
        }
        else
        {
            dialog.Title = q.Running == 1 ? Loc.Get("Exit_RunningTitleOne")
                : q.Running > 1 ? Loc.GetFormat("Exit_RunningTitle", q.Running)
                : Loc.Get("Exit_BusyTitle");
            if (q.Running > 0) body.Children.Add(Text(Loc.Get("Exit_RunningMessage")));
            if (q.Busy > 0) body.Children.Add(Text(Loc.Plural("Exit_BusyMessage", q.Busy)));
            if (q.FromClose && q.Running > 0 && q.Busy == 0)
            {
                always = new CheckBox { Content = Loc.Get("Exit_AlwaysTray") };
                body.Children.Add(always);
            }
            dialog.PrimaryButtonText = Loc.Get("Exit_KeepInTray");
            dialog.SecondaryButtonText = Loc.Get(q.Running > 0 ? "Exit_ShutDown" : "Exit_Anyway");
            dialog.DefaultButton = ContentDialogButton.Primary;
            choice = r => r switch
            {
                ContentDialogResult.Primary => "tray",
                ContentDialogResult.Secondary => q.Running > 0 ? "shutdown" : "exitNow",
                _ => "cancel",
            };
        }

        _question = dialog;
        _questionSeq = q.Seq;
        try
        {
            var result = await Dialogs.ShowAsync(dialog);
            return (choice(result), always?.IsChecked == true);
        }
        finally
        {
            if (_question == dialog) _question = null;
        }

        static TextBlock Text(string text) => new() { Text = text, TextWrapping = TextWrapping.Wrap };
    }

    // ---------------------------------------------------------------- Closing

    /// <summary>
    /// Closing the window never ends the app by itself: ending the process turns every VM off. By default
    /// the close button hides it in the tray; with "Ask what to do" in Settings the host asks (keep running
    /// in the tray, shut the VMs down first, or exit). It answers with "window", "question" or "exit".
    /// </summary>
    private void OnClosing(AppWindow sender, AppWindowClosingEventArgs args)
    {
        if (_allowClose) return;
        args.Cancel = true;

        if (HostBridge.Started) HostBridge.Send("requestExit", ("fromClose", true));
        else ExitNow();
    }

    /// <summary>Quit from the tray menu: the same question, without the option to just hide.</summary>
    public void RequestExit()
    {
        if (HostBridge.Started) HostBridge.Send("requestExit", ("fromClose", false));
        else ExitNow();
    }

    private void HideToTray()
    {
        _trayMenu.Close();
        AppWindow.Hide();
    }

    private void ExitNow()
    {
        if (_allowClose) return;
        _allowClose = true;
        Close();
    }

    private void OnClosed(object sender, WindowEventArgs args)
    {
        _noticeTimer.Stop();
        _trayMenu.Dispose();
        _tray.Dispose();
        Application.Current.Exit();
    }
}
