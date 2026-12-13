using Microsoft.UI.Xaml;

namespace AppSandbox;

public partial class App : Application
{
    /// <summary>Started by a VM shortcut: the manager's window stays out of the way.</summary>
    public static bool StartInTray { get; set; }

#if DEBUG
    /// <summary>ASB_UI_SHOT: render pages to files off screen (ShotRunner); the window is never activated.</summary>
    public static bool ShotMode => ShotRunner.Folder is not null;
#else
    public const bool ShotMode = false;
#endif

    /// <summary>The headless service is running: only a window that says so, no host.</summary>
    public static bool ServiceRunning { get; set; }

    private MainWindow? _window;

    public App()
    {
        // Development only: ASB_LANG=es starts in that language (a start without it removes the override).
        Loc.ApplyDevLanguage("ASB_LANG");
        // The VMs live in this process: a page that fails must not take them down.
        CrashHandler.Install(this, keepRunning: true);
        InitializeComponent();
#if DEBUG
        // Debug builds only: every exception, also the ones something catches.
        AppDomain.CurrentDomain.FirstChanceException += (_, e) =>
            UiSettings.Log("First chance: " + e.Exception.GetType().Name + ": " + e.Exception.Message + " @ " + (e.Exception.StackTrace?.Split('\n').FirstOrDefault()?.Trim() ?? ""));
#endif
    }

    protected override void OnLaunched(LaunchActivatedEventArgs args)
    {
        // One instance only: Program.Main has already handed a second launch
        // over to the first (the host's lock is machine-wide).
        if (ServiceRunning)
        {
            Views.ServiceRunningWindow.ShowAndExit();
            return;
        }
        _window = new MainWindow();
        if (ShotMode)
        {
            // Off every screen, shown without activation: it renders, nobody sees it.
            _window.AppWindow.Move(new Windows.Graphics.PointInt32(-12000, -12000));
            _window.AppWindow.Show(false);
            return;
        }
        if (!StartInTray) _window.Activate();
    }
}
