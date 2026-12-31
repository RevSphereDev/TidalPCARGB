using System.Collections.ObjectModel;
using CommunityToolkit.Mvvm.ComponentModel;
using TidalPCARGB.Client.Services;

namespace TidalPCARGB.Client.ViewModels;

/// <summary>A device whose lights can be controlled.</summary>
public sealed partial class DeviceViewModel(string id, string kind, ServiceClient service, Action requestReload)
    : PageViewModel(kind)
{
    private bool _loading;

    public override string Id { get; } = id;

    public ObservableCollection<ZoneViewModel> Zones { get; } = [];

    /// <summary>The zones, after a row for all of them if there are several.</summary>
    public ObservableCollection<ZoneRow> Rows { get; } = [];

    [ObservableProperty]
    public partial ZoneRow? SelectedRow { get; set; }

    [ObservableProperty]
    public partial string Details { get; private set; } = "";

    /// <summary>How well this model was tested.</summary>
    [ObservableProperty]
    public partial string Trust { get; private set; } = "";

    [ObservableProperty]
    public partial bool IsEnabled { get; set; }

    [ObservableProperty]
    public partial bool IsResponding { get; private set; } = true;

    /// <summary>All zones in one drawing.</summary>
    [ObservableProperty]
    public partial IReadOnlyList<LedInfo> Drawing { get; private set; } = [];

    [ObservableProperty]
    public partial byte[] Colors { get; private set; } = [];

    /// <summary>The zones that a change applies to right now.</summary>
    public IReadOnlyList<ZoneViewModel> SelectedZones => SelectedRow is ZoneViewModel zone ? [zone] : Zones;

    /// <param name="describe">Says in a few words how a zone is lit.</param>
    public void Show(DeviceState device, Func<LightState, string> describe)
    {
        _loading = true;
        Name = device.Name;
        Details = string.Join("  \u00B7  ", new[] { device.Vendor, device.Connection, device.Details }.Where(text => text.Length > 0));
        Trust = DescribeTrust(device);
        IsEnabled = device.Enabled;
        IsResponding = device.Responding;

        Zones.Update(device.Zones,
            (zone, state) => zone.Id == state.Id,
            state => new ZoneViewModel(state.Id, this, service),
            (zone, state) => zone.Show(state, describe));
        Drawing = Zones.Count == 1 ? Zones[0].Drawing : DrawTogether();

        ZoneRow[] rows = Zones.Count > 1 ? [Rows.OfType<AllZonesRow>().FirstOrDefault() ?? new AllZonesRow(), .. Zones] : [.. Zones];
        Rows.Update(rows);
        if (SelectedRow is null || !Rows.Contains(SelectedRow)) SelectedRow = Rows.FirstOrDefault();

        Subtitle = !device.Enabled ? "Turned off here" : !device.Responding ? "Does not respond" : KindName;
        _loading = false;
    }

    public void ShowColors(byte[][] zones)
    {
        for (var i = 0; i < Zones.Count; i++) Zones[i].ShowColors(i < zones.Length ? zones[i] : []);
        Colors = [.. zones.SelectMany(zone => zone)];
        ShowGlimpse(Colors);
    }

    public LightTestViewModel CreateLightTest() =>
        new(this, service, typeof(DeviceViewModel).Assembly.GetName().Version?.ToString(3) ?? "");

    /// <summary>Asks the service again, for example because a changed LED count changes the drawing.</summary>
    public void RequestReload() => requestReload();

    private static string DescribeTrust(DeviceState device)
    {
        var users = device.ConfirmedBy == 1 ? "1 user" : $"{device.ConfirmedBy} users";
        if (device.Confirmed) return $"Confirmed by {users}";
        if (device.Problem.Length > 0) return $"Experimental. A user reported a problem: {device.Problem}";
        return device.ConfirmedBy == 0 ? "Experimental. Nobody has confirmed it yet" : $"Experimental. Works for {users}";
    }

    private string KindName => Kind switch
    {
        "motherboard" => "Motherboard",
        "graphicsCard" => "Graphics card",
        "memory" => "Memory",
        "keyboard" => "Keyboard",
        "mouse" => "Mouse",
        _ => "Lights",
    };

    // Every strip gets a line of its own. Zones with a single light share the last line.
    private List<LedInfo> DrawTogether()
    {
        var singles = Zones.Count(zone => zone.Leds.Count == 1);
        var lastLine = Zones.Count - singles;
        var drawing = new List<LedInfo>();
        var line = 0;
        var left = 0f;
        foreach (var zone in Zones)
        {
            if (zone.Leds.Count == 1)
            {
                var width = Drawings.Width / singles;
                drawing.AddRange(Drawings.Strip(1, lastLine, left, width, zone.Name));
                left += width;
            }
            else
            {
                drawing.AddRange(Drawings.Strip(zone.Leds.Count, line++));
            }
        }
        return drawing;
    }

    partial void OnIsEnabledChanged(bool value)
    {
        if (_loading) return;
        if (Kind == "memory")
        {
            service.SetMemoryEnabled(value); // Off then means that nothing talks to the memory at all.
        }
        else
        {
            service.SetDeviceEnabled(Id, value);
        }
        RequestReload();
    }
}
