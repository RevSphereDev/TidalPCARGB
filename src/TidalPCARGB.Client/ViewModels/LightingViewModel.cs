using System.Collections.ObjectModel;
using CommunityToolkit.Mvvm.ComponentModel;
using TidalPCARGB.Client.Services;
using Windows.UI;

namespace TidalPCARGB.Client.ViewModels;

/// <summary>An effect to choose from.</summary>
public sealed class EffectViewModel(EffectInfo info)
{
    private const int Dots = 8;

    public EffectInfo Info { get; } = info;

    public string Name => Info.Name;

    /// <summary>For the pointer on it: who made it, or what is wrong.</summary>
    public string Hint => Info.Problem.Length > 0 ? Info.Problem : Info.Author.Length > 0 ? $"{Name} by {Info.Author}" : Name;

    public override string ToString() => Name;

    /// <summary>A little strip that shows what the effect looks like.</summary>
    public static IReadOnlyList<LedInfo> Drawing { get; } =
        [.. Enumerable.Range(0, Dots).Select(i => new LedInfo(null, 5 + 10 * i, 5, 8, 8))];

    public byte[] SampleColors { get; } = Convert.FromHexString(info.Id switch
    {
        "tide" => "0028FF0050E60090D000D0B800FFAA00D0B80090D00050E6",
        "static" => "0078FF0078FF0078FF0078FF0078FF0078FF0078FF0078FF",
        "breathing" => "1A050C4D0F268C1C46E62E73FF337FE62E738C1C464D0F26",
        "rainbow" => "FF0000FFBF0080FF0000FF4000FFFF0040FF7F00FFFF00BF",
        "cycle" => "FF2020FF2020FFC000FFC00020E06020E0603060FF3060FF",
        "comet" => "00060A000E18001C30003860006AA800A8E000E0FFFFFFFF",
        "twinkle" => "001A3300CFFF001A33001A33FFFFFF001A3300CFFF001A33",
        "bars" => "0024E60047F3002D68006AAF00313E007E7E00382E006644",
        "pulse" => "1A10004D3000B37000FFC040FFC040B370004D30001A1000",
        "screen" => "1E3CA03C78D278C8F0F0E6A0FFAA3CF0642DA0326E46287D",
        "custom" => "FF0000FF0000FFB400FFFFFFFFFFFF00C8FF0050FF0050FF",
        _ when info.Preview.Length == 6 * Dots => info.Preview,
        _ => "000000000000000000000000000000000000000000000000",
    });
}

/// <summary>One of the colors of an effect.</summary>
public sealed partial class ColorSlot(int index, string name) : ObservableObject
{
    public int Index { get; } = index;

    [ObservableProperty]
    public partial string Name { get; set; } = name;

    [ObservableProperty]
    [NotifyPropertyChangedFor(nameof(Text))]
    public partial Color Color { get; set; }

    public string Text => ColorText.Format(Color);
}

/// <summary>Shows and changes how the selected zones are lit.</summary>
public sealed partial class LightingViewModel(ServiceClient service) : ObservableObject
{
    private const string ScriptPrefix = "script:";
    private const int SilentFrames = 40; // About 2 seconds. Shorter pauses are part of the music.
    private const int BlindFrames = 40; // It takes a moment until the screen can be read.

    private string _device = "";
    private string _zone = "";
    private IReadOnlyList<ZoneViewModel> _zones = [];
    private bool _loading;
    private int _silentFrames;
    private int _blindFrames;

    public ObservableCollection<EffectViewModel> Effects { get; } = [];

    /// <summary>The colors that the selected effect uses.</summary>
    public ObservableCollection<ColorSlot> Colors { get; } = [];

    /// <summary>Where the colors can come from.</summary>
    public ObservableCollection<ColorSource> Sources { get; } = [];

    /// <summary>The three colors for a temperature or the music. (x:Bind cannot use [0] with a read-only list.)</summary>
    public IList<ColorSlot> Scale { get; } = [new(0, ""), new(1, ""), new(2, "")];

    /// <summary>What the mouse paints with while the effect is "Custom colors".</summary>
    public ColorSlot Paint { get; } = new(0, "Paint color") { Color = Color.FromArgb(255, 0, 200, 255) };

    [ObservableProperty]
    public partial string TargetName { get; private set; } = "";

    /// <summary>Null while the zones have different effects.</summary>
    [ObservableProperty]
    [NotifyPropertyChangedFor(nameof(HasColors), nameof(ColorsTitle), nameof(HasSpeed), nameof(HasDirection),
        nameof(HasBrightness), nameof(IsCustom), nameof(CanUseEverywhere), nameof(ListensToMusic))]
    public partial EffectViewModel? SelectedEffect { get; set; }

    [ObservableProperty]
    [NotifyPropertyChangedFor(nameof(HasOwnColors), nameof(HasScale), nameof(IsTemperature), nameof(SourceProblem),
        nameof(HasSourceProblem), nameof(ListensToMusic))]
    public partial ColorSource? SelectedSource { get; set; }

    /// <summary>The temperature for the first color of the scale, in degrees Celsius.</summary>
    [ObservableProperty]
    public partial double CoolAt { get; set; }

    /// <summary>The temperature for the last color.</summary>
    [ObservableProperty]
    public partial double HotAt { get; set; }

    /// <summary>What the lights follow right now, or empty.</summary>
    [ObservableProperty]
    [NotifyPropertyChangedFor(nameof(HasStatus))]
    public partial string Status { get; private set; } = "";

    [ObservableProperty]
    public partial double Speed { get; set; }

    [ObservableProperty]
    public partial double Brightness { get; set; }

    [ObservableProperty]
    public partial bool IsReversed { get; set; }

    /// <summary>The selected zones are not all lit the same way.</summary>
    [ObservableProperty]
    public partial bool IsMixed { get; private set; }

    public bool HasColors => SelectedEffect is { Info.Colors: > 0 };

    public string ColorsTitle => SelectedEffect is { Info.Colors: 1 } ? "Color" : "Colors";

    public bool HasOwnColors => SelectedSource is not { Id.Length: > 0 };

    public bool HasScale => !HasOwnColors;

    public bool IsTemperature => SelectedSource is { IsTemperature: true };

    public string SourceProblem => SelectedSource?.Sensor?.Problem ?? "";

    public bool HasSourceProblem => SourceProblem.Length > 0;

    public bool HasStatus => Status.Length > 0;

    public bool ListensToMusic => SelectedEffect is { Info.Sound: true } || (HasColors && SelectedSource is { IsMusic: true });

    private bool FollowsScreen => SelectedEffect is { Info.Screen: true };

    public bool HasSpeed => SelectedEffect is { Info.Animated: true };

    public bool HasDirection => SelectedEffect is { Info.Directional: true };

    public bool HasBrightness => SelectedEffect?.Info.Id != "off";

    public bool IsCustom => SelectedEffect?.Info.Id == "custom";

    /// <summary>Custom colors belong to the LEDs of one zone, so they cannot be copied to others.</summary>
    public bool CanUseEverywhere => _device != "*" && SelectedEffect is not null && !IsCustom;

    /// <summary>Why the lights show another effect than the selected one, or empty.</summary>
    [ObservableProperty]
    [NotifyPropertyChangedFor(nameof(HasEffectProblem))]
    public partial string EffectProblem { get; private set; } = "";

    public bool HasEffectProblem => EffectProblem.Length > 0;

    /// <summary>Where users put their own effects, or empty.</summary>
    [ObservableProperty]
    [NotifyPropertyChangedFor(nameof(HasEffectsFolder))]
    public partial string EffectsFolder { get; set; } = "";

    public bool HasEffectsFolder => EffectsFolder.Length > 0;

    /// <summary>For example "Tide by CPU temperature".</summary>
    public string Describe(LightState light)
    {
        var effect = Effects.FirstOrDefault(effect => effect.Info.Id == light.Effect);
        if (effect is null) return light.Effect.StartsWith(ScriptPrefix) ? "Missing effect" : light.Effect;
        var usesOwnColors = effect.Info.Colors == 0 || light.Follow.Length == 0;
        return usesOwnColors ? effect.Name : $"{effect.Name} by {FindSource(light.Follow).InText}";
    }

    public void ShowSensors(IReadOnlyList<SensorInfo> sensors)
    {
        _loading = true;
        Sources.Update<ColorSource, ColorSource>(
            [ColorSource.OwnColors, .. sensors.Select(ColorSource.Temperature), ColorSource.Music],
            (source, wanted) => source == wanted, source => source, (_, _) => { });
        _loading = false;
    }

    /// <summary>Shows what is measured for the selected zones.</summary>
    public void ShowLive(LiveFrame frame)
    {
        _silentFrames = frame.Loudness is 0 ? _silentFrames + 1 : 0;
        _blindFrames = frame.Screen is false ? _blindFrames + 1 : 0;
        if (HasColors && IsTemperature)
        {
            Status = frame.Temperatures.TryGetValue(SelectedSource!.Id, out var temperature) ? $"Now {Math.Round(temperature)} \u00B0C" : "";
        }
        else if (FollowsScreen)
        {
            Status = _blindFrames > BlindFrames
                ? "The screen cannot be read right now."
                : "Uses only the average colors of your main screen. The picture is never saved or sent.";
        }
        else
        {
            Status = ListensToMusic && _silentFrames > SilentFrames ? "Nothing is playing right now." : "";
        }
    }

    /// <summary>Chooses what is changed. For device and zone, "*" stands for all.</summary>
    public void SetTarget(string name, string device, string zone, IReadOnlyList<ZoneViewModel> zones)
    {
        foreach (var old in _zones) old.PaintColor = null;
        _device = device;
        _zone = zone;
        _zones = zones;
        TargetName = name;
        OnPropertyChanged(nameof(CanUseEverywhere));
        Refresh();
    }

    /// <summary>Shows the current settings of the target.</summary>
    public void Refresh()
    {
        if (_zones.Count == 0) return;
        _loading = true;
        var light = _zones[0].Light;
        var effect = Effects.FirstOrDefault(effect => effect.Info.Id == light.Effect);
        SelectedEffect = _zones.All(zone => zone.Light.Effect == light.Effect) ? effect : null;
        IsMixed = _zones.Any(zone => !LooksLike(zone.Light, light, effect?.Info));
        EffectProblem = FindEffectProblem(light.Effect, effect?.Info);
        Speed = light.Speed;
        Brightness = light.Brightness;
        IsReversed = light.Reverse;
        ShowColors(light.Colors, SelectedEffect?.Info.Colors ?? 0);
        ShowScale(light);
        SetPaintColor();
        _loading = false;
    }

    private string FindEffectProblem(string id, EffectInfo? effect)
    {
        const string Instead = "The lights show the Tide instead.";
        if (_zones.Any(zone => zone.Light.Effect != id)) return "";
        if (effect is { Problem.Length: > 0 }) return $"{Instead} {effect.Problem}";
        return effect is null && id.StartsWith(ScriptPrefix)
            ? $"The effect \"{id[ScriptPrefix.Length..]}\" is not on this PC any more. {Instead}" : "";
    }

    public void SetColor(ColorSlot slot, Color color)
    {
        if (slot.Color == color) return;
        slot.Color = color;
        if (slot == Paint) SetPaintColor();
        if (slot == Paint || _zones.Count == 0) return;

        // All colors are sent, also those that this effect does not use.
        var isScale = Scale.Contains(slot);
        var colors = (isScale ? _zones[0].Light.Scale : _zones[0].Light.Colors).ToList();
        while (colors.Count <= slot.Index) colors.Add(slot.Text);
        colors[slot.Index] = slot.Text;
        Edit(isScale ? new LightEdit { Scale = colors } : new LightEdit { Colors = colors });
    }

    /// <summary>Gives all LEDs the paint color.</summary>
    public void PaintAll()
    {
        foreach (var zone in _zones) zone.PaintAll(Paint.Color);
    }

    /// <summary>Copies the lighting shown here to every zone of every device.</summary>
    public void UseEverywhere()
    {
        if (!CanUseEverywhere || _zones.Count == 0) return;
        var light = _zones[0].Light;
        service.SetLight("*", "*", new LightEdit
        {
            Effect = light.Effect,
            Colors = light.Colors,
            Speed = light.Speed,
            Brightness = light.Brightness,
            Reverse = light.Reverse,
            Follow = light.Follow,
            Scale = light.Scale,
            CoolAt = light.CoolAt,
            HotAt = light.HotAt,
        });
        UsedEverywhere?.Invoke();
    }

    /// <summary>Zones outside of the target were changed too.</summary>
    public event Action? UsedEverywhere;

    private void Edit(LightEdit edit)
    {
        foreach (var zone in _zones) zone.Apply(edit, Describe);
        service.SetLight(_device, _zone, edit);
        IsMixed = _zones.Any(zone => !LooksLike(zone.Light, _zones[0].Light, SelectedEffect?.Info));
    }

    private void ShowColors(IReadOnlyList<string> colors, int count)
    {
        while (Colors.Count > count) Colors.RemoveAt(Colors.Count - 1);
        while (Colors.Count < count) Colors.Add(new ColorSlot(Colors.Count, $"Color {Colors.Count + 1}"));
        for (var i = 0; i < Math.Min(count, colors.Count); i++) Colors[i].Color = ColorText.Parse(colors[i]);
    }

    private void ShowScale(LightState light)
    {
        var source = FindSource(light.Follow);
        if (!Sources.Contains(source)) Sources.Add(source);
        SelectedSource = source;
        for (var i = 0; i < Scale.Count; i++)
        {
            Scale[i].Name = source.ScaleNames[i];
            if (i < light.Scale.Count) Scale[i].Color = ColorText.Parse(light.Scale[i]);
        }
        CoolAt = light.CoolAt;
        HotAt = light.HotAt;
    }

    private ColorSource FindSource(string id) => Sources.FirstOrDefault(source => source.Id == id) ?? ColorSource.Missing(id);

    // Compares only what can be seen with this effect.
    private bool LooksLike(LightState a, LightState b, EffectInfo? effect) =>
        a.Effect == b.Effect
        && (effect is null
            || (a.Brightness == b.Brightness
                && (!effect.Animated || a.Speed == b.Speed)
                && (!effect.Directional || a.Reverse == b.Reverse)
                && HasSameColors(a, b, effect.Colors)));

    private bool HasSameColors(LightState a, LightState b, int count)
    {
        if (count == 0) return true;
        if (a.Follow != b.Follow) return false;
        if (a.Follow.Length == 0) return a.Colors.Take(count).SequenceEqual(b.Colors.Take(count));
        return a.Scale.SequenceEqual(b.Scale)
            && (!FindSource(a.Follow).IsTemperature || (a.CoolAt == b.CoolAt && a.HotAt == b.HotAt));
    }

    partial void OnSelectedEffectChanged(EffectViewModel? value)
    {
        if (_loading) return;
        if (value is null)
        {
            Refresh(); // Ctrl+click removes a selection. There always is an effect, so show it again.
            return;
        }
        if (IsCustom) StartPainting();
        Edit(new LightEdit { Effect = value.Info.Id });
        Refresh();
    }

    partial void OnSelectedSourceChanged(ColorSource? value)
    {
        if (_loading || value is null) return; // The box on the screen is empty for a moment while the list changes.
        Edit(new LightEdit { Follow = value.Id, CoolAt = value.Sensor?.CoolAt, HotAt = value.Sensor?.HotAt });
        Refresh();
    }

    // "Hot" always stays above "cool", so one can push the other.
    partial void OnCoolAtChanged(double value) => SetRange(value, Math.Max(HotAt, value + 1));

    partial void OnHotAtChanged(double value) => SetRange(Math.Min(CoolAt, value - 1), value);

    private void SetRange(double cool, double hot)
    {
        if (_loading) return;
        var isEmptied = double.IsNaN(cool) || double.IsNaN(hot); // Then the last number comes back.
        if (!isEmptied) Edit(new LightEdit { CoolAt = (int)Math.Round(cool), HotAt = (int)Math.Round(hot) });
        Refresh();
    }

    private void SetPaintColor()
    {
        foreach (var zone in _zones) zone.PaintColor = IsCustom ? Paint.Color : null;
    }

    // Painting starts with the first color of the effect before, not in the dark.
    private void StartPainting()
    {
        foreach (var zone in _zones)
        {
            if (zone.Light.Custom is { Length: > 0 }) continue;
            zone.PaintAll(ColorText.Parse(zone.Light.Colors.FirstOrDefault() ?? "#FFFFFF"));
        }
    }

    partial void OnSpeedChanged(double value)
    {
        if (!_loading) Edit(new LightEdit { Speed = (int)Math.Round(value) });
    }

    partial void OnBrightnessChanged(double value)
    {
        if (!_loading) Edit(new LightEdit { Brightness = (int)Math.Round(value) });
    }

    partial void OnIsReversedChanged(bool value)
    {
        if (!_loading) Edit(new LightEdit { Reverse = value });
    }
}
