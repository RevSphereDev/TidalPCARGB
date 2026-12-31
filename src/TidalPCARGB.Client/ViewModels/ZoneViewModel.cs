using System.Text;
using CommunityToolkit.Mvvm.ComponentModel;
using TidalPCARGB.Client.Services;
using Windows.UI;

namespace TidalPCARGB.Client.ViewModels;

/// <summary>A row on the page of a device: one of its zones, or all of them together.</summary>
public abstract class ZoneRow : ObservableObject;

/// <summary>Stands for all zones of a device.</summary>
public sealed class AllZonesRow : ZoneRow
{
    public override string ToString() => "All zones";
}

/// <summary>A group of LEDs that is set up together.</summary>
public sealed partial class ZoneViewModel(string id, DeviceViewModel device, ServiceClient service) : ZoneRow
{
    private bool _loading;

    public string Id { get; } = id;

    public DeviceViewModel Device { get; } = device;

    [ObservableProperty]
    public partial string Name { get; private set; } = "";

    [ObservableProperty]
    public partial string Summary { get; private set; } = "";

    [ObservableProperty]
    public partial LightState Light { get; private set; } = new("", [], 1, 0, false, null, "", [], 0, 0);

    public IReadOnlyList<LedInfo> Leds { get; private set; } = [];

    /// <summary>What the preview draws.</summary>
    [ObservableProperty]
    public partial IReadOnlyList<LedInfo> Drawing { get; private set; } = [];

    /// <summary>The live colors, 3 bytes per LED.</summary>
    [ObservableProperty]
    public partial byte[] Colors { get; private set; } = [];

    /// <summary>The user sets the LED count, because the hardware cannot tell what is plugged in.</summary>
    [ObservableProperty]
    public partial bool HasLedCount { get; private set; }

    [ObservableProperty]
    public partial double MaxLeds { get; private set; }

    [ObservableProperty]
    public partial double LedCount { get; set; }

    /// <summary>The color that LEDs get when the user clicks them in the drawing. Null while that is not possible.</summary>
    [ObservableProperty]
    [NotifyPropertyChangedFor(nameof(IsPaintable))]
    public partial Color? PaintColor { get; set; }

    public bool IsPaintable => PaintColor is not null;

    public void Show(ZoneState zone, Func<LightState, string> describe)
    {
        _loading = true;
        Name = zone.Name;
        Light = zone.Light;
        if (!Leds.SequenceEqual(zone.Leds))
        {
            Leds = zone.Leds;
            Drawing = Drawings.IsStrip(Leds) ? [.. Drawings.Strip(Leds.Count)] : Leds;
        }
        HasLedCount = zone.MaxLeds > 0;
        MaxLeds = zone.MaxLeds;
        LedCount = Leds.Count;
        ShowSummary(describe);
        _loading = false;
    }

    public void ShowColors(byte[] colors) => Colors = colors;

    public override string ToString() => $"{Name}, {Summary}";

    /// <summary>Changes the lighting on the screen only. Whoever calls this tells the service.</summary>
    public void Apply(LightEdit edit, Func<LightState, string> describe)
    {
        Light = edit.ApplyTo(Light);
        ShowSummary(describe);
    }

    public void Identify() => service.Identify(Device.Id, Id);

    /// <summary>Gives some LEDs the paint color.</summary>
    public void Paint(int first, int count)
    {
        if (PaintColor is not { } color) return;
        var colors = new StringBuilder(Light.Custom);
        while (colors.Length < 6 * Leds.Count) colors.Append("000000"); // LEDs that were added later
        for (var led = first; led < first + count && led < Leds.Count; led++)
        {
            colors.Remove(6 * led, 6).Insert(6 * led, ColorText.Digits(color));
        }
        SetCustomColors(colors.ToString());
    }

    public void PaintAll(Color color) => SetCustomColors(string.Concat(Enumerable.Repeat(ColorText.Digits(color), Leds.Count)));

    private void ShowSummary(Func<LightState, string> describe) =>
        Summary = Leds.Count == 1 ? describe(Light) : $"{describe(Light)}, {Leds.Count} LEDs";

    private void SetCustomColors(string colors)
    {
        var edit = new LightEdit { Custom = colors };
        Light = edit.ApplyTo(Light);
        service.SetLight(Device.Id, Id, edit);
    }

    partial void OnLedCountChanged(double value)
    {
        if (_loading) return;
        // An emptied box gives NaN. Then there is nothing to send, and the reload brings the number back.
        if (!double.IsNaN(value)) service.SetLedCount(Device.Id, Id, (int)value);
        Device.RequestReload();
    }
}
