using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using TidalPCARGB.Client.ViewModels;

namespace TidalPCARGB.Client.Views;

public sealed partial class OtherDeviceView : UserControl
{
    public OtherDeviceView() => InitializeComponent();

    public OtherDeviceViewModel? ViewModel
    {
        get;
        set
        {
            field = value;
            Bindings.Update();
        }
    }

    private async void OnTurnOn(object sender, RoutedEventArgs e)
    {
        const string text = "Not enough users have confirmed yet that this model works. TidalPCARGB only sends colors and never "
            + "saves anything in the device.\n\n"
            + "If something looks wrong, turn it off again on its page. There you can also test the lights and tell others "
            + "whether it works.";
        if (await AskAsync($"Turn on {ViewModel?.Name}?", text)) ViewModel?.TurnOn();
    }

    private async void OnTurnOnMemory(object sender, RoutedEventArgs e)
    {
        const string text = "The lights of memory sticks share a bus with other parts of the PC. TidalPCARGB only talks to the "
            + "LED controllers there, but this is new and was not tested on many PCs.\n\n"
            + "Before you turn it on, close other programs that control memory lights, such as RGB Fusion or Armoury Crate. "
            + "If something looks wrong, turn it off here and restart the PC.";
        if (await AskAsync("Turn on memory lighting?", text)) ViewModel?.TurnOnMemory();
    }

    private async Task<bool> AskAsync(string title, string text)
    {
        var question = new ContentDialog
        {
            XamlRoot = XamlRoot,
            Title = title,
            Content = text,
            PrimaryButtonText = "Turn on",
            CloseButtonText = "Cancel",
            DefaultButton = ContentDialogButton.Close,
        };
        return await question.ShowAsync() == ContentDialogResult.Primary;
    }
}
