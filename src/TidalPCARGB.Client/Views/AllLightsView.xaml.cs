using Microsoft.UI.Xaml.Controls;
using TidalPCARGB.Client.ViewModels;

namespace TidalPCARGB.Client.Views;

public sealed partial class AllLightsView : UserControl
{
    public AllLightsView() => InitializeComponent();

    public AllLightsViewModel? ViewModel
    {
        get;
        set
        {
            field = value;
            Bindings.Update();
        }
    }

    private void OnDeviceClick(object sender, ItemClickEventArgs e) => ViewModel?.Open((DeviceViewModel)e.ClickedItem);
}
