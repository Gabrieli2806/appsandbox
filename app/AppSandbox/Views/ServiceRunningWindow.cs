using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;

namespace AppSandbox.Views;

/// <summary>
/// The only window when the headless service already runs (it holds the app's lock): it says so, and
/// closing it or OK ends the process. The host is not started.
/// </summary>
internal static class ServiceRunningWindow
{
    public static void ShowAndExit()
    {
        // The crash handler keeps the process alive: an error here must not leave it running unseen.
        try
        {
            Show();
        }
        catch (Exception ex)
        {
            UiSettings.Log("Service notice: " + ex.Message);
            Application.Current.Exit();
        }
    }

    private static void Show()
    {
        var window = new Window { Title = "App Sandbox", SystemBackdrop = new MicaBackdrop() };

        var ok = new Button
        {
            Content = Loc.Get("Common_OK"),
            Style = (Style)Application.Current.Resources["AccentButtonStyle"],
            HorizontalAlignment = HorizontalAlignment.Right,
            MinWidth = 120,
        };
        ok.Click += (_, _) => window.Close();

        var panel = new StackPanel { Spacing = 12, Padding = new Thickness(24), VerticalAlignment = VerticalAlignment.Center };
        panel.Children.Add(new TextBlock
        {
            Text = Loc.Get("ServiceRunning_Title"),
            Style = (Style)Application.Current.Resources["SubtitleTextBlockStyle"],
        });
        panel.Children.Add(new TextBlock { Text = Loc.Get("ServiceRunning_Message"), TextWrapping = TextWrapping.Wrap });
        panel.Children.Add(ok);
        window.Content = panel;

        window.Closed += (_, _) => Application.Current.Exit();
        window.AppWindow.Resize(new Windows.Graphics.SizeInt32(
            (int)(480 * Scale(window)), (int)(220 * Scale(window))));
        if (window.Content is FrameworkElement root) root.RequestedTheme = ElementTheme.Default;
        window.Activate();
    }

    private static double Scale(Window window)
    {
        var display = Microsoft.UI.Windowing.DisplayArea.GetFromWindowId(window.AppWindow.Id,
            Microsoft.UI.Windowing.DisplayAreaFallback.Primary);
        // No XamlRoot yet: take the monitor's DPI from Win32.
        uint dpi = GetDpiForWindow(WinRT.Interop.WindowNative.GetWindowHandle(window));
        return display is null || dpi == 0 ? 1.0 : dpi / 96.0;
    }

    [System.Runtime.InteropServices.DllImport("user32.dll")]
    private static extern uint GetDpiForWindow(nint hwnd);
}
