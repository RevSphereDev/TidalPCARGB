using System.Text.Json.Serialization;

namespace TidalPCARGB.Client.Services;

// What the service sends. The names match src/TidalPCARGB.Core/ipc/Api.cpp.

public sealed record HelloReply(string Version, int Protocol, bool Service);

/// <param name="EffectsFolder">Where users put their own effects.</param>
public sealed record ServiceState(
    bool On,
    int Brightness,
    IReadOnlyList<EffectInfo> Effects,
    IReadOnlyList<SensorInfo> Sensors,
    IReadOnlyList<DeviceState> Devices,
    IReadOnlyList<OtherDeviceState> Others,
    IReadOnlyList<string> Rivals,
    string EffectsFolder = "");

/// <param name="Colors">How many colors the user picks.</param>
/// <param name="Sound">Moves with the music.</param>
/// <param name="Author">Only for effects that are scripts, like the rest.</param>
/// <param name="Preview">What it looks like on 8 LEDs, as RRGGBB without anything between them, or empty.</param>
/// <param name="Problem">Why it does not run, or empty.</param>
/// <param name="Screen">Shows the colors of the screen.</param>
public sealed record EffectInfo(string Id, string Name, int Colors, bool Animated, bool Directional, bool Sound,
    string Author = "", string Preview = "", string Problem = "", bool Screen = false);

/// <summary>A temperature that lights can follow.</summary>
/// <param name="CoolAt">What is cool for this part, in degrees Celsius. A suggestion, as <paramref name="HotAt"/>.</param>
/// <param name="Problem">Why it cannot be read, or empty.</param>
public sealed record SensorInfo(string Id, string Name, int CoolAt, int HotAt, string Problem);

/// <param name="Confirmed">Enough users did the light test and nobody has a problem. Otherwise it is experimental.</param>
/// <param name="ConfirmedBy">For how many users everything was right.</param>
/// <param name="Problem">What a user reported as wrong, or empty.</param>
public sealed record DeviceState(
    string Id,
    string Name,
    string Vendor,
    string Kind,
    string Connection,
    string Details,
    bool Enabled,
    bool Responding,
    bool Confirmed,
    int ConfirmedBy,
    string Problem,
    IReadOnlyList<ZoneState> Zones);

/// <param name="MaxLeds">Above 0 when the user sets the LED count, as for ARGB headers.</param>
public sealed record ZoneState(string Id, string Name, int MaxLeds, IReadOnlyList<LedInfo> Leds, LightState Light);

/// <summary>Center and size in millimeters.</summary>
public sealed record LedInfo(string? Name, float X, float Y, float Width, float Height);

/// <param name="Colors">As #RRGGBB.</param>
/// <param name="Custom">One color per LED as RRGGBB, without anything between them.</param>
/// <param name="Follow">What decides on the color instead: "sound", the ID of a temperature sensor, or empty for nothing.</param>
/// <param name="Scale">The colors for that: cool, warm and hot, or quiet, medium and loud.</param>
public sealed record LightState(
    string Effect,
    IReadOnlyList<string> Colors,
    int Speed,
    int Brightness,
    bool Reverse,
    string? Custom,
    string Follow,
    IReadOnlyList<string> Scale,
    int CoolAt,
    int HotAt);

/// <summary>A device that is there but is not controlled, and why.</summary>
/// <param name="Action">What the user can do: "enable-memory", "turn-on" or empty.</param>
/// <param name="Id">For "turn-on". Later the device has the same ID.</param>
public sealed record OtherDeviceState(string Name, string Kind, string Title, string Message, string Action, string Id);

/// <summary>A change to a <see cref="LightState"/>. What is null stays as it is.</summary>
public sealed record LightEdit
{
    public string? Effect { get; init; }
    public IReadOnlyList<string>? Colors { get; init; }
    public int? Speed { get; init; }
    public int? Brightness { get; init; }
    public bool? Reverse { get; init; }
    public string? Custom { get; init; }
    public string? Follow { get; init; }
    public IReadOnlyList<string>? Scale { get; init; }
    public int? CoolAt { get; init; }
    public int? HotAt { get; init; }

    public LightState ApplyTo(LightState light) => new(
        Effect ?? light.Effect,
        Colors ?? light.Colors,
        Speed ?? light.Speed,
        Brightness ?? light.Brightness,
        Reverse ?? light.Reverse,
        Custom ?? light.Custom,
        Follow ?? light.Follow,
        Scale ?? light.Scale,
        CoolAt ?? light.CoolAt,
        HotAt ?? light.HotAt);
}

/// <summary>What the lights show right now, and what they follow.</summary>
/// <param name="Colors">For each device ID, 3 bytes (red, green, blue) per LED for every zone.</param>
/// <param name="Temperatures">By the ID of the sensor, in degrees Celsius. Only of those that a light follows.</param>
/// <param name="Loudness">Of the music, from 0 to 1. Null while no light follows it.</param>
/// <param name="Screen">Whether the screen can be read. Null while no light follows it.</param>
public sealed record LiveFrame(
    IReadOnlyDictionary<string, byte[][]> Colors,
    IReadOnlyDictionary<string, double> Temperatures,
    double? Loudness,
    bool? Screen = null);

[JsonSourceGenerationOptions(PropertyNamingPolicy = JsonKnownNamingPolicy.CamelCase,
    DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull)]
[JsonSerializable(typeof(HelloReply))]
[JsonSerializable(typeof(ServiceState))]
[JsonSerializable(typeof(LightEdit))]
internal sealed partial class ProtocolJson : JsonSerializerContext;
