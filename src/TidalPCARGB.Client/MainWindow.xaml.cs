using System.Runtime.InteropServices;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using TidalPCARGB.Client.Services;
using TidalPCARGB.Client.ViewModels;
using Windows.Graphics;
using Windows.System;

namespace TidalPCARGB.Client;

public sealed partial class MainWindow : Window
{
    public MainWindow()
    {
        ViewModel = new MainViewModel(DispatcherQueue);
        InitializeComponent();
        ExtendsContentIntoTitleBar = true;
        SetTitleBar(AppTitleBar);
        AppWindow.TitleBar.PreferredTheme = TitleBarTheme.UseDefaultAppMode; // Like the rest of the window
        AppWindow.SetIcon(Path.Combine(AppContext.BaseDirectory, "Assets", "TidalPCARGB.ico"));
        SetSize(width: 1160, height: 780, minWidth: 1040, minHeight: 560);

        VisibilityChanged += (_, e) => ViewModel.IsVisible = e.Visible;
        Closed += (_, _) => ViewModel.Dispose();
    }

    public MainViewModel ViewModel { get; }

    // AppWindow counts in physical pixels.
    private void SetSize(int width, int height, int minWidth, int minHeight)
    {
        var scale = GetDpiForWindow(WinRT.Interop.WindowNative.GetWindowHandle(this)) / 96.0;
        var screen = DisplayArea.GetFromWindowId(AppWindow.Id, DisplayAreaFallback.Nearest).WorkArea;
        var size = new SizeInt32(Math.Min((int)(width * scale), screen.Width), Math.Min((int)(height * scale), screen.Height));
        AppWindow.MoveAndResize(new RectInt32(
            screen.X + (screen.Width - size.Width) / 2, screen.Y + (screen.Height - size.Height) / 2, size.Width, size.Height));

        if (AppWindow.Presenter is not OverlappedPresenter presenter) return;
        presenter.PreferredMinimumWidth = Math.Min((int)(minWidth * scale), screen.Width);
        presenter.PreferredMinimumHeight = Math.Min((int)(minHeight * scale), screen.Height);
    }

    private async void OnStartService(object sender, RoutedEventArgs e) => await ViewModel.StartServiceAsync();

    private async void OnOpenWindowsLighting(object sender, RoutedEventArgs e) =>
        await Launcher.LaunchUriAsync(DynamicLighting.SettingsPage);

    private async void OnOpenDownloadPage(object sender, RoutedEventArgs e) => await Launcher.LaunchUriAsync(Updates.DownloadPage);

    [DllImport("user32.dll")]
    private static extern uint GetDpiForWindow(nint window);
}
