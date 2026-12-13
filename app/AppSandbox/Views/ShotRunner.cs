#if DEBUG
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.Graphics.Imaging;
using Windows.Storage;
using Windows.Storage.Streams;
using System.Runtime.InteropServices.WindowsRuntime;

namespace AppSandbox.Views;

/// <summary>
/// Debug builds only. ASB_UI_SHOT=&lt;folder&gt; (with ASB_UI_DEMO for the data) renders every page and the main
/// dialogs to PNG files in that folder with RenderTargetBitmap, with the window off screen and never activated,
/// then exits. For reviewing the design without touching anyone's desktop.
/// </summary>
internal static class ShotRunner
{
    public static string? Folder => Environment.GetEnvironmentVariable("ASB_UI_SHOT") is { Length: > 0 } f ? f : null;

    public static async Task RunAsync(MainWindow window, string vmId, string snapVmId)
    {
        string folder = Folder!;
        Directory.CreateDirectory(folder);
        string lang = Environment.GetEnvironmentVariable("ASB_LANG") is { Length: > 0 } l ? l : "en";
        await Task.Delay(1500);

        async Task Page(string name, Action open)
        {
            open();
            await Task.Delay(1200);
            await Save(window.Content as UIElement, name);
            // The page's whole length, not only what fits in the window.
            if (FindScroller(window.Content as DependencyObject) is { Content: UIElement whole }) await Save(whole, name + "-full");
        }

        try
        {
            await Page("01-library", () => window.ShowLibrary());
            await Page("02-vm-overview", () => window.OpenVm(vmId, "overview"));
            await Page("03-vm-hardware", () => window.OpenVm(vmId, "hardware"));
            await Page("04-vm-display", () => window.OpenVm(vmId, "display"));
            await Page("05-vm-snapshots", () => window.OpenVm(snapVmId, "snapshots"));
            await Page("06-activity", () => window.ShowPage("activity"));
            await Page("07-settings", () => window.ShowPage("settings"));
            await Page("07b-extras", () => window.ShowPage("extras"));
            window.ShowLibrary();
            await Task.Delay(800);

            _ = CreateVmDialog.ShowAsync();
            await Task.Delay(1500);
            await SavePopups(window, "08-create-vm");
            HideDialogs(window);
            await Task.Delay(800);

            for (int i = 0; i < 4; i++)
            {
                _ = WelcomeDialog.ShowAsync(i, save: false);
                await Task.Delay(1200);
                await SavePopups(window, $"09-welcome-{i + 1}");
                HideDialogs(window);
                await Task.Delay(800);
            }

            window.AskForShot(new HostQuestion("exit", 1, 2, 0, true, 0, ""));
            await Task.Delay(1200);
            await SavePopups(window, "10-exit-question");
            HideDialogs(window);
            await Task.Delay(800);

            window.AskForShot(new HostQuestion("exitTimeout", 2, 0, 0, false, 1, "Win11P"));
            await Task.Delay(1200);
            await SavePopups(window, "11-exit-timeout");
            HideDialogs(window);
        }
        catch (Exception ex)
        {
            File.WriteAllText(Path.Combine(folder, "error-" + lang + ".txt"), ex.ToString());
        }
        Application.Current.Exit();
    }

    private static ScrollViewer? FindScroller(DependencyObject? root)
    {
        if (root is null) return null;
        // The page's own ScrollViewer: the first one inside the content frame, breadth-first.
        var queue = new Queue<DependencyObject>();
        queue.Enqueue(root);
        while (queue.Count > 0)
        {
            var node = queue.Dequeue();
            if (node is Frame frame && frame.Content is DependencyObject page)
            {
                var inner = new Queue<DependencyObject>();
                inner.Enqueue(page);
                while (inner.Count > 0)
                {
                    var n = inner.Dequeue();
                    if (n is ScrollViewer sv) return sv;
                    for (int i = 0; i < VisualTreeHelper.GetChildrenCount(n); i++) inner.Enqueue(VisualTreeHelper.GetChild(n, i));
                }
                return null;
            }
            for (int i = 0; i < VisualTreeHelper.GetChildrenCount(node); i++) queue.Enqueue(VisualTreeHelper.GetChild(node, i));
        }
        return null;
    }

    private static async Task SavePopups(MainWindow window, string name)
    {
        if (window.Content is not UIElement { XamlRoot: { } root }) return;
        int n = 0;
        foreach (var popup in VisualTreeHelper.GetOpenPopupsForXamlRoot(root))
        {
            if (popup.Child is not UIElement child) continue;
            // A ContentDialog's popup holds the dimming layer and the dialog: render the dialog itself.
            var dialog = FindDialog(child) ?? child;
            await Save(dialog, n == 0 ? name : name + "-" + n);
            n++;
        }
    }

    private static UIElement? FindDialog(DependencyObject root)
    {
        if (root is ContentDialog d)
        {
            // Its template part "BackgroundElement" is the card the user sees.
            return Find(d, "BackgroundElement") as UIElement ?? d;
        }
        for (int i = 0; i < VisualTreeHelper.GetChildrenCount(root); i++)
            if (FindDialog(VisualTreeHelper.GetChild(root, i)) is { } found) return found;
        return null;
    }

    private static DependencyObject? Find(DependencyObject root, string name)
    {
        if (root is FrameworkElement { Name: var n } && n == name) return root;
        for (int i = 0; i < VisualTreeHelper.GetChildrenCount(root); i++)
            if (Find(VisualTreeHelper.GetChild(root, i), name) is { } found) return found;
        return null;
    }

    private static void HideDialogs(MainWindow window)
    {
        if (window.Content is not UIElement { XamlRoot: { } root }) return;
        foreach (var popup in VisualTreeHelper.GetOpenPopupsForXamlRoot(root))
        {
            if (popup.Child is DependencyObject child && FindContentDialog(child) is { } d) d.Hide();
            else popup.IsOpen = false;
        }
    }

    private static ContentDialog? FindContentDialog(DependencyObject root)
    {
        if (root is ContentDialog d) return d;
        for (int i = 0; i < VisualTreeHelper.GetChildrenCount(root); i++)
            if (FindContentDialog(VisualTreeHelper.GetChild(root, i)) is { } found) return found;
        return null;
    }

    private static async Task Save(UIElement? element, string name)
    {
        if (element is null) return;
        string lang = Environment.GetEnvironmentVariable("ASB_LANG") is { Length: > 0 } l ? l : "en";
        var rtb = new RenderTargetBitmap();
        await rtb.RenderAsync(element);
        var pixels = await rtb.GetPixelsAsync();
        if (rtb.PixelWidth == 0 || rtb.PixelHeight == 0) return;
        var file = await (await StorageFolder.GetFolderFromPathAsync(Folder!))
            .CreateFileAsync($"{name}-{lang}.png", CreationCollisionOption.ReplaceExisting);
        using IRandomAccessStream stream = await file.OpenAsync(FileAccessMode.ReadWrite);
        var encoder = await BitmapEncoder.CreateAsync(BitmapEncoder.PngEncoderId, stream);
        double dpi = 96 * (element.XamlRoot?.RasterizationScale ?? 1);
        encoder.SetPixelData(BitmapPixelFormat.Bgra8, BitmapAlphaMode.Premultiplied,
            (uint)rtb.PixelWidth, (uint)rtb.PixelHeight, dpi, dpi, pixels.ToArray());
        await encoder.FlushAsync();
    }
}
#endif
