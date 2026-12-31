using System.Collections.ObjectModel;
using CommunityToolkit.Mvvm.ComponentModel;
using TidalPCARGB.Client.Services;

namespace TidalPCARGB.Client.ViewModels;

/// <summary>An entry of the list on the left. The middle of the window shows the selected one.</summary>
public abstract partial class PageViewModel(string kind) : ObservableObject
{
    private const int GlimpseLeds = 5;

    /// <summary>"keyboard", "mouse" and so on.</summary>
    public string Kind { get; } = kind;

    /// <summary>The ID of the device, or empty.</summary>
    public virtual string Id => "";

    /// <summary>A character of the font "Segoe Fluent Icons".</summary>
    public string Glyph { get; } = kind switch
    {
        "all" => "\uE8A9",
        "motherboard" => "\uE950",
        "graphicsCard" => "\uF211",
        "memory" => "\uEEA0",
        "keyboard" => "\uE765",
        "mouse" => "\uE962",
        _ => "\uE781",
    };

    [ObservableProperty]
    public partial string Name { get; protected set; } = "";

    [ObservableProperty]
    public partial string Subtitle { get; protected set; } = "";

    public virtual bool HasGlimpse => true;

    /// <summary>A few LEDs that show at a glance what the device does right now.</summary>
    public IReadOnlyList<LedInfo> Glimpse { get; } =
        [.. Enumerable.Range(0, GlimpseLeds).Select(i => new LedInfo(null, 4 + 10 * i, 4, 8, 8))];

    [ObservableProperty]
    public partial byte[] GlimpseColors { get; private set; } = [];

    /// <summary>Picks a few evenly spread LEDs from the colors of the whole device.</summary>
    protected void ShowGlimpse(byte[] colors)
    {
        var leds = colors.Length / 3;
        var glimpse = new byte[GlimpseLeds * 3];
        for (var i = 0; i < GlimpseLeds && leds > 0; i++)
        {
            var led = (2 * i + 1) * leds / (2 * GlimpseLeds);
            colors.AsSpan(3 * led, 3).CopyTo(glimpse.AsSpan(3 * i));
        }
        GlimpseColors = glimpse;
    }

    // Screen readers use this for entries in a list. The same goes for the other classes here.
    public override string ToString() => $"{Name}, {Subtitle}";
}

/// <summary>Entries of the list on the left that belong together.</summary>
public sealed class PageGroup(string title) : ObservableCollection<PageViewModel>
{
    public string Title { get; } = title;

    public override string ToString() => Title;
}

/// <summary>Changes everything at once.</summary>
public sealed class AllLightsViewModel : PageViewModel
{
    public AllLightsViewModel(ObservableCollection<DeviceViewModel> devices) : base("all")
    {
        Devices = devices;
        Name = "All lights";
    }

    public ObservableCollection<DeviceViewModel> Devices { get; }

    /// <summary>The user wants to see the page of a device.</summary>
    public event Action<DeviceViewModel>? Opened;

    public void Open(DeviceViewModel device) => Opened?.Invoke(device);

    public void Refresh()
    {
        var leds = Devices.Sum(device => device.Zones.Sum(zone => zone.Leds.Count));
        Subtitle = $"{Devices.Count} {(Devices.Count == 1 ? "device" : "devices")}, {leds} LEDs";
    }

    public void ShowColors() => ShowGlimpse([.. Devices.SelectMany(device => device.GlimpseColors)]);
}

/// <summary>A device that is there but cannot be lit, and what can be done about it.</summary>
public sealed class OtherDeviceViewModel : PageViewModel
{
    private readonly ServiceClient _service;

    public OtherDeviceViewModel(OtherDeviceState device, ServiceClient service) : base(device.Kind)
    {
        _service = service;
        Device = device;
        Name = device.Name;
        Subtitle = device.Title;
    }

    public OtherDeviceState Device { get; }

    public override bool HasGlimpse => false;

    public override string Id => Device.Id;

    /// <summary>It is experimental, and nothing is sent to it before the user agrees.</summary>
    public bool CanTurnOn => Device.Action == "turn-on";

    public void TurnOn() => _service.SetDeviceEnabled(Id, true);

    public bool CanTurnOnMemory => Device.Action == "enable-memory";

    public void TurnOnMemory() => _service.SetMemoryEnabled(true);
}
