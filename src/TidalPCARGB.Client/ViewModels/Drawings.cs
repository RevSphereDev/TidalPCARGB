using TidalPCARGB.Client.Services;

namespace TidalPCARGB.Client.ViewModels;

/// <summary>
/// How LEDs are drawn that have no interesting layout of their own. All strips get the same length,
/// so that long ones stay visible and short ones do not look lost.
/// </summary>
public static class Drawings
{
    public const float Width = 320; // Millimeters, as all sizes of LEDs
    public const float LineHeight = 13;

    public static bool IsStrip(IReadOnlyList<LedInfo> leds) => leds.All(led => led.Y == leds[0].Y);

    /// <summary>LEDs side by side. A single one becomes a bar.</summary>
    public static IEnumerable<LedInfo> Strip(int count, int line = 0, float left = 0, float width = Width, string? name = null)
    {
        var pitch = width / count;
        var gap = Math.Min(2, pitch * 0.2f);
        return Enumerable.Range(0, count)
            .Select(i => new LedInfo(name, left + pitch * (i + 0.5f), LineHeight * (line + 0.5f), pitch - gap, 8));
    }
}
