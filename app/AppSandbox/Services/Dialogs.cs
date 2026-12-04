using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace AppSandbox.Services;

/// <summary>
/// The app's dialogs. WinUI shows one ContentDialog at a time, so they queue:
/// an alert from the host waits for the question that is open.
/// </summary>
public static class Dialogs
{
    private static readonly SemaphoreSlim Gate = new(1, 1);

    /// <summary>Shows a dialog when no other is open, in the app's theme.</summary>
    public static async Task<ContentDialogResult> ShowAsync(ContentDialog dialog)
    {
        // The queue stays the app's: the library's ShowAsync answers None when a dialog is already open, and
        // host alerts arrive while a question is open. Inside it the library applies the app theme and, for
        // a window started in the tray (a VM shortcut), waits for its XamlRoot instead of dropping what the
        // host has to say.
        await Gate.WaitAsync();
        try
        {
            return await G2806.Common.Controls.Dialogs.ShowAsync(dialog);
        }
        catch (Exception ex)
        {
            UiSettings.Log("Dialog: " + ex.Message);
            return ContentDialogResult.None;
        }
        finally
        {
            Gate.Release();
        }
    }

    private static TextBlock Body(string text) => new() { Text = text, TextWrapping = TextWrapping.Wrap, IsTextSelectionEnabled = true };

    public static Task Alert(string title, string message)
        => ShowAsync(new ContentDialog { Title = title, Content = Body(message), CloseButtonText = Loc.Get("Common_OK"), DefaultButton = ContentDialogButton.Close });

    /// <summary>An alert from the host: its own title, or one that fits its kind.</summary>
    public static Task Alert(HostNotice notice)
        => Alert(notice.Title.Length > 0 ? notice.Title : notice.Kind switch
        {
            "error" => Loc.Get("Alert_Error"),
            "warning" => Loc.Get("Alert_Warning"),
            _ => "App Sandbox",
        }, notice.Message);

    public static async Task<bool> Confirm(string title, string message, string confirm, bool destructive = false)
    {
        var dialog = new ContentDialog
        {
            Title = title,
            Content = Body(message),
            PrimaryButtonText = confirm,
            CloseButtonText = Loc.Get("Common_Cancel"),
            DefaultButton = destructive ? ContentDialogButton.Close : ContentDialogButton.Primary,
        };
        return await ShowAsync(dialog) == ContentDialogResult.Primary;
    }

    /// <summary>A question with "Don't show this again"; the second value is whether it was ticked.</summary>
    public static async Task<(bool Confirmed, bool DontAskAgain)> ConfirmWithOptOut(string title, string message, string confirm)
    {
        var check = new CheckBox { Content = Loc.Get("Dialog_DontShowAgain") };
        var panel = new StackPanel { Spacing = 12 };
        panel.Children.Add(Body(message));
        panel.Children.Add(check);
        var dialog = new ContentDialog
        {
            Title = title,
            Content = panel,
            PrimaryButtonText = confirm,
            CloseButtonText = Loc.Get("Common_Cancel"),
            DefaultButton = ContentDialogButton.Close,
        };
        bool confirmed = await ShowAsync(dialog) == ContentDialogResult.Primary;
        return (confirmed, confirmed && check.IsChecked == true);
    }

    /// <summary>Asks for a name. Null when cancelled. Names go into vms.cfg lines: no brackets, backslashes or line breaks.</summary>
    public static async Task<string?> Prompt(string title, string message, string label, string value, string confirm)
    {
        var box = new TextBox { Header = label, Text = value, MaxLength = 127 };
        box.SelectAll();
        var panel = new StackPanel { Spacing = 12, MinWidth = 380 };
        panel.Children.Add(Body(message));
        panel.Children.Add(box);
        var dialog = new ContentDialog
        {
            Title = title,
            Content = panel,
            PrimaryButtonText = confirm,
            CloseButtonText = Loc.Get("Common_Cancel"),
            DefaultButton = ContentDialogButton.Primary,
        };

        string Clean() => new string([.. box.Text.Where(c => c is not ('\n' or '\r' or '\t' or '[' or ']' or '\\'))]).Trim();
        dialog.IsPrimaryButtonEnabled = Clean().Length > 0;
        box.TextChanged += (_, _) => dialog.IsPrimaryButtonEnabled = Clean().Length > 0;

        return await ShowAsync(dialog) == ContentDialogResult.Primary ? Clean() : null;
    }

    /// <summary>The licence or the notices: long text to read and scroll.</summary>
    public static async Task Document(string kind, string title, string text)
    {
        var dialog = new ContentDialog
        {
            Title = title,
            Content = new ScrollViewer
            {
                MaxHeight = 460,
                Content = new TextBlock
                {
                    Text = text,
                    TextWrapping = TextWrapping.Wrap,
                    IsTextSelectionEnabled = true,
                    FontFamily = new Microsoft.UI.Xaml.Media.FontFamily("Cascadia Mono, Consolas"),
                    FontSize = 12,
                },
            },
            PrimaryButtonText = Loc.Get("Document_OpenGitHub"),
            CloseButtonText = Loc.Get("Common_Close"),
            DefaultButton = ContentDialogButton.Close,
        };
        dialog.Resources["ContentDialogMaxWidth"] = 760.0;
        if (await ShowAsync(dialog) == ContentDialogResult.Primary) HostBridge.Send("openLink", ("which", kind));
    }
}
