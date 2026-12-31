using Windows.UI;

namespace TidalPCARGB.Client.ViewModels;

/// <summary>Colors as text, the way the service writes them.</summary>
public static class ColorText
{
    /// <summary>Reads RRGGBB, with or without a leading #. Anything else becomes black.</summary>
    public static Color Parse(string text)
    {
        var digits = text.StartsWith('#') ? text[1..] : text;
        return digits.Length == 6 && uint.TryParse(digits, System.Globalization.NumberStyles.HexNumber, null, out var value)
            ? Color.FromArgb(255, (byte)(value >> 16), (byte)(value >> 8), (byte)value)
            : Color.FromArgb(255, 0, 0, 0);
    }

    /// <summary>RRGGBB.</summary>
    public static string Digits(Color color) => $"{color.R:X2}{color.G:X2}{color.B:X2}";

    /// <summary>#RRGGBB.</summary>
    public static string Format(Color color) => "#" + Digits(color);
}
