using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using TidalPCARGB.Client.ViewModels;
using Windows.ApplicationModel.DataTransfer;
using DispatcherQueueTimer = Microsoft.UI.Dispatching.DispatcherQueueTimer;
using Launcher = Windows.System.Launcher;

namespace TidalPCARGB.Client.Views;

/// <summary>Leads the user through the light test of one device.</summary>
public sealed partial class LightTestDialog : ContentDialog
{
    private readonly DispatcherQueueTimer _repeat;

    public LightTestDialog(LightTestViewModel viewModel)
    {
        ViewModel = viewModel;
        InitializeComponent();
        _repeat = DispatcherQueue.CreateTimer();
        _repeat.Interval = TimeSpan.FromSeconds(4);
        _repeat.Tick += (_, _) => ViewModel.Show();
    }

    public LightTestViewModel ViewModel { get; }

    private void OnOpened(ContentDialog sender, ContentDialogOpenedEventArgs args)
    {
        ViewModel.Show();
        _repeat.Start();
    }

    private void OnClosed(ContentDialog sender, ContentDialogClosedEventArgs args)
    {
        _repeat.Stop();
        ViewModel.Stop();
    }

    private void OnCopy(object sender, RoutedEventArgs e)
    {
        var data = new DataPackage();
        data.SetText(ViewModel.Report);
        Clipboard.SetContent(data);
    }

    private async void OnSend(object sender, RoutedEventArgs e)
    {
        if (ViewModel.SendPage is { } page) await Launcher.LaunchUriAsync(page);
    }
}
