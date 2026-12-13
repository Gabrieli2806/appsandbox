using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Windows.Graphics;

namespace AppSandbox.Views;

/// <summary>
/// The notification-area menu: which VMs run, and what can be done to each
/// without opening the app.
///
/// Built as a WinUI window for the same reason as the rest of the family: a
/// classic popup menu is a list of strings, and the running state is the point.
/// </summary>
public sealed partial class TrayMenuWindow : Window
{
    private const double MenuWidth = 312;

    public TrayMenuWindow()
    {
        InitializeComponent();
        Title = Loc.Get("Tray_WindowTitle");

        // Borderless, topmost, out of the switchers, acrylic in the app theme; closes when you click away
        // from it, and on Escape.
        PopupChrome.Configure(this);
        Root.Width = MenuWidth;

        Closed += (_, _) => AppState.Current.Changed -= Refresh;

        // A VM that stops while the menu is open leaves it.
        AppState.Current.Changed += Refresh;
        Refresh();
    }

    /// <summary>Places the menu by the pointer, inside the work area, and shows it.</summary>
    public void ShowNear(PointInt32 cursor) => PopupChrome.ShowNear(this, Root, MenuWidth, cursor);

    private void Refresh()
    {
        var state = AppState.Current;
        var running = state.Vms.Where(vm => vm.Running).ToList();
        var busy = state.Vms.Count(vm => !vm.Running && vm.Busy);

        var tint = Forms.Brush(running.Count > 0 ? "SystemFillColorSuccessBrush" : "TextFillColorSecondaryBrush");
        StatusGlyph.Foreground = tint;
        StatusHalo.Fill = tint;

        if (state.Exiting)
        {
            StatusTitle.Text = Loc.Get("Exit_Title");
            StatusDetail.Text = Loc.Get("Tray_ExitingDetail");
        }
        else if (state.Core != CoreState.Ready)
        {
            StatusTitle.Text = Loc.Get(state.Core == CoreState.Starting ? "Common_Starting" : "Tray_NotReady");
            StatusDetail.Text = Loc.Get(state.Core == CoreState.Starting ? "Tray_FindingVms" : "Prereq_Off");
        }
        else
        {
            StatusTitle.Text = running.Count == 0 ? Loc.Get("Tray_NoVmRunning") : MainWindow.RunningLabel(running.Count);
            StatusDetail.Text = busy > 0
                ? busy == 1 ? Loc.Get("Tray_BusyOne") : Loc.GetFormat("Tray_BusyMany", busy)
                : state.Vms.Count switch { 0 => Loc.Get("Library_NoVms"), 1 => Loc.Get("Tray_VmCountOne"), _ => Loc.GetFormat("Tray_VmCountMany", state.Vms.Count) };
        }

        VmRows.Children.Clear();
        foreach (var vm in running)
        {
            VmRows.Children.Add(new Border { Height = 1, Margin = new Thickness(0, 4, 0, 6), Background = Forms.Brush("DividerStrokeColorDefaultBrush") });

            var heading = new Grid { Margin = new Thickness(10, 2, 10, 4), ColumnSpacing = 8 };
            heading.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            heading.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            heading.Children.Add(new TextBlock
            {
                Text = vm.Name,
                Style = (Style)Application.Current.Resources["BodyStrongTextBlockStyle"],
                TextTrimming = TextTrimming.CharacterEllipsis,
            });
            var status = new TextBlock
            {
                Text = vm.Status.Label,
                Style = (Style)Application.Current.Resources["CaptionTextBlockStyle"],
                Foreground = Forms.Brush("TextFillColorSecondaryBrush"),
                VerticalAlignment = VerticalAlignment.Center,
            };
            Grid.SetColumn(status, 1);
            heading.Children.Add(status);
            VmRows.Children.Add(heading);

            // While the app exits, or while something is being done to the VM,
            // its rows stay but cannot be used.
            bool usable = !vm.Busy && !state.Exiting;
            string id = vm.Id;
            VmRows.Children.Add(Item("", Loc.Get("Action_Connect"), usable && !vm.IsTemplate, () => HostBridge.Send("connectIddVm", ("vmId", id))));
            VmRows.Children.Add(Item("", Loc.Get("Action_ShutDown"), usable && !vm.ShuttingDown, () => HostBridge.Send("shutdownVm", ("vmId", id))));
            var target = vm;
            VmRows.Children.Add(Item("", Loc.Get("Action_ForceStop"), usable, () =>
            {
                // The question is a ContentDialog: the window comes up for it.
                MainWindow.Current?.BringUp();
                _ = VmActions.ForceStop(target);
            }));
        }

        // The height follows the rows; before the menu is shown this only sizes it.
        PopupChrome.Relayout(this, Root, MenuWidth);
    }

    private Button Item(string glyph, string text, bool enabled, Action action)
    {
        var grid = new Grid { ColumnSpacing = 12 };
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        grid.Children.Add(new FontIcon { Glyph = glyph, FontSize = 16 });
        var label = new TextBlock { Text = text, VerticalAlignment = VerticalAlignment.Center };
        Grid.SetColumn(label, 1);
        grid.Children.Add(label);

        var button = new Button
        {
            Style = (Style)Application.Current.Resources["TrayMenuItemStyle"],
            Content = grid,
            IsEnabled = enabled,
        };
        button.Click += (_, _) =>
        {
            Close();
            action();
        };
        return button;
    }

    // ---------------------------------------------------------------- Actions

    private void Open_Click(object sender, RoutedEventArgs e) { Close(); MainWindow.Current?.ShowPage("library"); }

    private void Settings_Click(object sender, RoutedEventArgs e) { Close(); MainWindow.Current?.ShowPage("settings"); }

    private void Exit_Click(object sender, RoutedEventArgs e) { Close(); MainWindow.Current?.RequestExit(); }
}
