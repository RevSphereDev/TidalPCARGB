using TidalPCARGB.Client.Services;

namespace TidalPCARGB.Client.ViewModels;

/// <summary>What decides on the colors of an effect.</summary>
/// <param name="Id">As in <see cref="LightState.Follow"/>.</param>
/// <param name="Sensor">Only for temperatures.</param>
public sealed record ColorSource(string Id, string Name, SensorInfo? Sensor = null)
{
    private const string SoundId = "sound";

    public static ColorSource OwnColors { get; } = new("", "My own colors");

    public static ColorSource Music { get; } = new(SoundId, "Music") { InText = "music" };

    public static ColorSource Temperature(SensorInfo sensor) => new(sensor.Id, $"{sensor.Name} temperature", sensor);

    /// <summary>For lights that follow a sensor which is gone, for example of a drive that was taken out.</summary>
    public static ColorSource Missing(string id) =>
        new(id, "Missing sensor", new SensorInfo(id, "", 40, 80, "This sensor is not there right now.")) { InText = "a missing sensor" };

    /// <summary>The name in the middle of a sentence.</summary>
    public string InText { get; init; } = Name;

    public bool IsMusic => Id == SoundId;

    public bool IsTemperature => Sensor is not null;

    /// <summary>What the three colors of the scale stand for.</summary>
    public IReadOnlyList<string> ScaleNames => IsMusic ? ["Quiet", "Medium", "Loud"] : ["Cool", "Warm", "Hot"];

    public override string ToString() => Name;
}
