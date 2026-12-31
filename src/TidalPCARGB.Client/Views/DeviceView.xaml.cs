using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using TidalPCARGB.Client.Controls;
using TidalPCARGB.Client.ViewModels;

namespace TidalPCARGB.Client.Views;

public sealed partial class DeviceView : UserControl
{
    public DeviceView() => InitializeComponent();

    public DeviceViewModel? ViewModel
    {
        get;
        set
        {
            field = value;
            Bindings.Update();
        }
    }

    private async void OnTestLights(object sender, RoutedEventArgs e)
    {
        if (ViewModel is { } device) await new LightTestDialog(device.CreateLightTest()) { XamlRoot = XamlRoot }.ShowAsync();
    }

    private void OnPainted(LedPreview sender, LedRange range) =>
        (sender.DataContext as ZoneViewModel)?.Paint(range.First, range.Count);
}
