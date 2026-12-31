using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using TidalPCARGB.Client.ViewModels;
using Windows.UI;

namespace TidalPCARGB.Client.Views;

/// <summary>Small functions for bindings.</summary>
public static class Ui
{
    public static bool Not(bool value) => !value;

    public static Visibility HiddenIf(bool value) => value ? Visibility.Collapsed : Visibility.Visible;

    public static SolidColorBrush Brush(Color color) => new(color);

    public static string Percent(double value) => $"{Math.Round(value)}%";

    /// <summary>For the SelectionChanged event: Ctrl+click must not leave a list without a selection.</summary>
    public static void KeepSelection(object sender, SelectionChangedEventArgs e)
    {
        var list = (ListViewBase)sender;
        if (list.SelectedItem is null && e.RemovedItems.FirstOrDefault() is { } item && list.Items.Contains(item))
        {
            list.SelectedItem = item;
        }
    }
}

public sealed partial class PageTemplateSelector : DataTemplateSelector
{
    public DataTemplate? AllLights { get; set; }
    public DataTemplate? Device { get; set; }
    public DataTemplate? Other { get; set; }

    protected override DataTemplate? SelectTemplateCore(object item) => item switch
    {
        AllLightsViewModel => AllLights,
        DeviceViewModel => Device,
        OtherDeviceViewModel => Other,
        _ => null,
    };

    protected override DataTemplate? SelectTemplateCore(object item, DependencyObject container) => SelectTemplateCore(item);
}

public sealed partial class ZoneRowTemplateSelector : DataTemplateSelector
{
    public DataTemplate? AllZones { get; set; }
    public DataTemplate? Zone { get; set; }

    protected override DataTemplate? SelectTemplateCore(object item) => item is AllZonesRow ? AllZones : Zone;

    protected override DataTemplate? SelectTemplateCore(object item, DependencyObject container) => SelectTemplateCore(item);
}
