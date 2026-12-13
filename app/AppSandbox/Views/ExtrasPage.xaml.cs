using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Shapes;

namespace AppSandbox.Views;

/// <summary>
/// What the optional features need on this PC, each with whether it is there and how to get it: a
/// guided list like the one Windows Subsystem for Android had. The host checks (getExtras); the page
/// only shows the answer and sends the install or link actions.
/// </summary>
public sealed partial class ExtrasPage : Page
{
    private static AppState S => AppState.Current;

    private enum Need { Required, Recommended, Optional }
    private enum State { Checking, Ready, Missing, PerVm, Info, On, Off }

    public ExtrasPage()
    {
        InitializeComponent();
        Loaded += (_, _) =>
        {
            S.ExtrasChanged += Render;
            S.McpChanged += Render;
            Render();
            HostBridge.Send("getExtras");
            HostBridge.Send("getMcpStatus");
        };
        Unloaded += (_, _) =>
        {
            S.ExtrasChanged -= Render;
            S.McpChanged -= Render;
        };
    }

    private void Refresh_Click(object sender, RoutedEventArgs e)
    {
        S.Extras = null;
        Render();
        HostBridge.Send("getExtras");
    }

    private void Render()
    {
        var x = S.Extras;
        State Of(Func<ExtrasInfo, bool> has) => x is null ? State.Checking : has(x) ? State.Ready : State.Missing;

        Cards.Children.Clear();
        Cards.Children.Add(Card("", "Extras_Vmp", Need.Required, Of(e => e.VmPlatform),
            Of(e => e.VmPlatform) == State.Missing ? Action("Extras_VmpTurnOn", true, () => HostBridge.Send("enableFeature")) : null));
        Cards.Children.Add(Card("", "Extras_Iso", Need.Required, State.Info,
            Action("Extras_IsoGet", false, () => Link("isos"))));
        Cards.Children.Add(Card("", "Extras_Hevc", Need.Recommended, Of(e => e.Hevc),
            Of(e => e.Hevc) == State.Missing ? Action("Extras_HevcGet", true, () => Link("hevc")) : null));
        Cards.Children.Add(Card("", "Extras_Usb", Need.Optional, Of(e => e.UsbHost),
            Of(e => e.UsbHost) == State.Missing ? Action("Extras_UsbInstall", false, () => _ = InstallUsbAsync()) : null,
            Action("Extras_LearnMore", false, () => Link("usbipd"), link: true)));
        Cards.Children.Add(Card("", "Extras_TestMode", Need.Optional, State.PerVm));
        Cards.Children.Add(Card("", "Extras_Mcp", Need.Optional, S.Mcp.Enabled ? State.On : State.Off,
            Action(S.Mcp.Enabled ? "Extras_McpOpen" : "Extras_McpTurnOn", false, () => MainWindow.Current?.ShowPage("settings"))));
        State debugger = x?.Debugger is { } found ? (found ? State.Ready : State.Missing) : State.Checking;
        Cards.Children.Add(Card("\uEBE8", "Extras_Debugger", Need.Optional, debugger,
            debugger == State.Missing ? Action("Extras_DebuggerGet", false, () => Link("windbg")) : null));
    }

    private static void Link(string which) => HostBridge.Send("openLink", ("which", which));

    private static async Task InstallUsbAsync()
    {
        if (await Dialogs.Confirm(Loc.Get("Extras_UsbConfirmTitle"), Loc.Get("Extras_UsbConfirmText"), Loc.Get("Extras_UsbInstall")))
        {
            HostBridge.Send("setupUsbHost");
            S.Extras = null;
            AppState.Current.RaiseExtrasChanged();
        }
    }

    private static ButtonBase Action(string key, bool accent, Action onClick, bool link = false)
    {
        ButtonBase button = link ? new HyperlinkButton { Content = Loc.Get(key) } : new Button { Content = Loc.Get(key) };
        if (accent) button.Style = (Style)Application.Current.Resources["AccentButtonStyle"];
        button.VerticalAlignment = VerticalAlignment.Center;
        button.Click += (_, _) => onClick();
        return button;
    }

    private static Border Card(string glyph, string key, Need need, State state, params ButtonBase?[] actions)
    {
        var res = Application.Current.Resources;
        var grid = new Grid { ColumnSpacing = 14 };
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        grid.ColumnDefinitions.Add(new ColumnDefinition());
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });

        var icon = new FontIcon { Glyph = glyph, Style = (Style)res["RowGlyphStyle"], VerticalAlignment = VerticalAlignment.Top, Margin = new Thickness(0, 4, 0, 0) };

        var title = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        title.Children.Add(new TextBlock { Text = Loc.Get(key + "Title"), Style = (Style)res["BodyStrongTextBlockStyle"], VerticalAlignment = VerticalAlignment.Center });
        title.Children.Add(NeedChip(need));
        title.Children.Add(StatePill(state));

        var words = new StackPanel { Spacing = 4 };
        words.Children.Add(title);
        words.Children.Add(new TextBlock { Text = Loc.Get(key + "Text"), Style = (Style)res["RowDescriptionStyle"], TextWrapping = TextWrapping.Wrap });
        if (state != State.Ready && Loc.TryGet(key + "How", out string how) && how.Length > 0)
            words.Children.Add(new TextBlock { Text = how, Style = (Style)res["RowDescriptionStyle"], TextWrapping = TextWrapping.Wrap, FontStyle = Windows.UI.Text.FontStyle.Italic });
        Grid.SetColumn(words, 1);

        var buttons = new StackPanel { Orientation = Orientation.Vertical, Spacing = 6, VerticalAlignment = VerticalAlignment.Center, HorizontalAlignment = HorizontalAlignment.Right };
        foreach (var a in actions ?? []) if (a is not null) buttons.Children.Add(a);
        Grid.SetColumn(buttons, 2);

        grid.Children.Add(icon);
        grid.Children.Add(words);
        grid.Children.Add(buttons);
        return new Border { Style = (Style)res["CardStyle"], Child = grid };
    }

    private static Border NeedChip(Need need)
    {
        var res = Application.Current.Resources;
        var text = new TextBlock { Text = Loc.Get("Extras_Need" + need), Style = (Style)res["ChipTextStyle"] };
        if (need == Need.Required)
        {
            text.Foreground = (Brush)res["TextOnAccentFillColorPrimaryBrush"];
            return new Border { Style = (Style)res["AccentChipStyle"], Child = text };
        }
        return new Border { Style = (Style)res["ChipStyle"], Child = text };
    }

    private static Border StatePill(State state)
    {
        var res = Application.Current.Resources;
        if (state == State.Info) return new Border { Visibility = Visibility.Collapsed };
        var row = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
        if (state == State.Checking)
            row.Children.Add(new ProgressRing { Width = 12, Height = 12, IsActive = true, VerticalAlignment = VerticalAlignment.Center });
        else if (state is State.Ready or State.Missing or State.On or State.Off)
            row.Children.Add(new Ellipse
            {
                Width = 8, Height = 8, VerticalAlignment = VerticalAlignment.Center,
                Fill = (Brush)res[state is State.Ready or State.On ? "SystemFillColorSuccessBrush" : state == State.Off ? "SystemFillColorNeutralBrush" : "SystemFillColorCautionBrush"],
            });
        row.Children.Add(new TextBlock { Text = Loc.Get("Extras_State" + state), FontSize = 12, VerticalAlignment = VerticalAlignment.Center });
        var pill = new Border { Style = (Style)res["StatusPillStyle"], Child = row, VerticalAlignment = VerticalAlignment.Center };
        return pill;
    }
}
