using Microsoft.Windows.Storage.Pickers;

namespace AppSandbox.Services;

/// <summary>
/// File and folder pickers from the Windows App SDK (Microsoft.Windows.Storage.Pickers). Unlike
/// Windows.Storage.Pickers they work in an elevated app, which App Sandbox always is. The dialog is the
/// Windows one every app shows; null when the user cancels or it cannot open.
/// </summary>
internal static class Pickers
{
    /// <summary>One file. types are extensions with the dot (".iso"); none means any file.</summary>
    public static async Task<string?> File(params string[] types)
    {
        if (MainWindow.Current is not { } window) return null;
        try
        {
            var picker = new FileOpenPicker(window.AppWindow.Id);
            foreach (string type in types.Length > 0 ? types : ["*"]) picker.FileTypeFilter.Add(type);
            var result = await picker.PickSingleFileAsync();
            return string.IsNullOrEmpty(result?.Path) ? null : result.Path;
        }
        catch (Exception ex)
        {
            UiSettings.Log("File picker: " + ex.Message);
            await Dialogs.Alert(Loc.Get("Picker_FailedTitle"), Loc.GetFormat("Picker_FailedMessage", ex.Message));
            return null;
        }
    }

    /// <summary>One folder (the picker opens where it was last used).</summary>
    public static async Task<string?> Folder()
    {
        if (MainWindow.Current is not { } window) return null;
        try
        {
            var picker = new FolderPicker(window.AppWindow.Id);
            var result = await picker.PickSingleFolderAsync();
            return string.IsNullOrEmpty(result?.Path) ? null : result.Path;
        }
        catch (Exception ex)
        {
            UiSettings.Log("Folder picker: " + ex.Message);
            await Dialogs.Alert(Loc.Get("Picker_FailedTitle"), Loc.GetFormat("Picker_FailedMessage", ex.Message));
            return null;
        }
    }
}
