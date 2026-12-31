using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using TidalPCARGB.Client.ViewModels;
using Windows.UI;
using Launcher = Windows.System.Launcher;

namespace TidalPCARGB.Client.Views;

/// <summary>A color to choose with one click.</summary>
public sealed record ColorPreset(string Name, Color Color)
{
    public override string ToString() => Name;
}

public sealed partial class LightingPanel : UserControl
{
    // LEDs mix colors differently than a screen: orange and warm white need less green and blue there.
    private static readonly ColorPreset[] Presets =
    [
        new("Red", ColorText.Parse("#FF0000")),
        new("Orange", ColorText.Parse("#FF4800")),
        new("Yellow", ColorText.Parse("#FFB000")),
        new("Green", ColorText.Parse("#00FF00")),
        new("Sea green", ColorText.Parse("#00FFAA")),
        new("Cyan", ColorText.Parse("#00FFFF")),
        new("Sky blue", ColorText.Parse("#0078FF")),
        new("Blue", ColorText.Parse("#0028FF")),
        new("Purple", ColorText.Parse("#8000FF")),
        new("Pink", ColorText.Parse("#FF0080")),
        new("Warm white", ColorText.Parse("#FFB060")),
        new("White", ColorText.Parse("#FFFFFF")),
    ];

    private ColorSlot? _slot; // What the color picker changes

    public LightingPanel()
    {
        InitializeComponent();
        PresetGrid.ItemsSource = Presets;
    }

    public LightingViewModel? ViewModel
    {
        get;
        set
        {
            field = value;
            Bindings.Update();
        }
    }

    // Ctrl+click clears the selection, but there always is an effect. The view model has already put
    // it back, which the grid ignores while it is still busy with the click.
    private void OnEffectSelectionChanged(object sender, SelectionChangedEventArgs e) =>
        EffectGrid.SelectedItem = ViewModel?.SelectedEffect;

    private void OnColorClick(object sender, RoutedEventArgs e)
    {
        var button = (Button)sender;
        _slot = null; // The picker shows the color of the new slot. That is not a change by the user.
        var slot = (ColorSlot)button.Tag;
        Picker.Color = slot.Color;
        _slot = slot;
        ColorFlyout.ShowAt(button);
    }

    private void OnColorChanged(ColorPicker sender, ColorChangedEventArgs args)
    {
        if (_slot is not null) ViewModel?.SetColor(_slot, args.NewColor);
    }

    private void OnPresetClick(object sender, ItemClickEventArgs e) => Picker.Color = ((ColorPreset)e.ClickedItem).Color;

    private void OnPaintAll(object sender, RoutedEventArgs e) => ViewModel?.PaintAll();

    // Launches folders only, never a file.
    private async void OnOpenEffectsFolder(object sender, RoutedEventArgs e)
    {
        if (ViewModel is { HasEffectsFolder: true } lighting) await Launcher.LaunchFolderPathAsync(lighting.EffectsFolder);
    }

    private void OnUseEverywhere(object sender, RoutedEventArgs e) => ViewModel?.UseEverywhere();
}
