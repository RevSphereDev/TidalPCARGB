using Microsoft.Win32;

namespace TidalPCARGB.Client.Services;

/// <summary>Windows' own RGB control (Settings, Personalization, Dynamic Lighting).</summary>
public static class DynamicLighting
{
    public static readonly Uri SettingsPage = new("ms-settings:personalization-lighting");

    /// <summary>When on, Windows sets the colors of the same keyboards and mice as this app.</summary>
    public static bool IsOn
    {
        get
        {
            using var key = Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Lighting");
            return key?.GetValue("AmbientLightingEnabled") is 1;
        }
    }
}
