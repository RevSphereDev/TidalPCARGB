using Microsoft.UI.Xaml;

namespace TidalPCARGB.Client;

public sealed partial class App : Application
{
    private MainWindow? _window;

    public App()
    {
        InitializeComponent();
        UnhandledException += (_, e) => WriteCrashLog(e.Exception);
#if DEBUG
        // To check the other theme without changing the settings of Windows: TIDAL_THEME=Light or Dark.
        if (Enum.TryParse<ApplicationTheme>(Environment.GetEnvironmentVariable("TIDAL_THEME"), out var theme)) RequestedTheme = theme;
#endif
    }

    protected override void OnLaunched(LaunchActivatedEventArgs args)
    {
        _window = new MainWindow();
        _window.Activate();
    }

    // The program ends after this. The file tells why.
    private static void WriteCrashLog(Exception exception)
    {
        var folder = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "TidalPCARGB");
        Directory.CreateDirectory(folder);
        File.AppendAllText(Path.Combine(folder, "client.log"), $"{DateTime.Now:yyyy-MM-dd HH:mm:ss} {exception}\n\n");
    }
}
