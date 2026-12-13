using G2806.Common.Storage;

namespace AppSandbox.Services;

/// <summary>
/// How the window looks, and the answers to "don't ask again". Everything
/// about VMs is kept by the host in %ProgramData%\AppSandbox\vms.cfg; this is
/// only the shell's own, per user: %LOCALAPPDATA%\AppSandbox\shell.json
/// (PascalCase, indented: the store's default options).
/// </summary>
public sealed class UiSettings
{
    public string Theme { get; set; } = "System";
    public string Backdrop { get; set; } = "Mica";
    public bool SkipForceStopWarning { get; set; }
    /// <summary>The quick overview was shown (first start); Settings opens it again.</summary>
    public bool WelcomeShown { get; set; }

    // First used after AppInfo.Initialize (Program.Run), never from a static initializer that runs earlier.
    private static readonly JsonSettingsStore<UiSettings> Store =
        new(Path.Combine(AppInfo.DataFolder, "shell.json"), new() { Normalize = Normalize });

    public static UiSettings Current => Store.Value;

    private static void Normalize(UiSettings value)
    {
        if (value.Theme is not ("Light" or "Dark")) value.Theme = "System";
        if (value.Backdrop is not ("Mica" or "MicaAlt" or "Acrylic" or "None")) value.Backdrop = "Mica";
    }

    public void Save() => Store.Save();

    /// <summary>Problems of the shell itself, in shell.log (the VM log is the host's appsandbox.log).</summary>
    public static void Log(string message) => AppLog.Write(message);
}
