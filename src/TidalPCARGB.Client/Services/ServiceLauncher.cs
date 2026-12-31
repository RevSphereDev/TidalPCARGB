using System.ComponentModel;
using System.Diagnostics;
using Microsoft.Win32;

namespace TidalPCARGB.Client.Services;

/// <summary>Starts the lighting service when it is not running.</summary>
public static class ServiceLauncher
{
    private const string ServiceName = "TidalPCARGB";

    /// <summary>The service program lies next to this one, both in the build folder and once installed.</summary>
    private static string ProgramPath => Path.GetFullPath(
        Path.Combine(AppContext.BaseDirectory, "..", "TidalPCARGB.Service", "TidalPCARGB.Service.exe"));

    public static bool IsInstalled
    {
        get
        {
            using var key = Registry.LocalMachine.OpenSubKey($@"SYSTEM\CurrentControlSet\Services\{ServiceName}");
            return key is not null;
        }
    }

    /// <summary>
    /// Starts the Windows service (Windows asks for permission), or, when it is not installed, runs
    /// the program invisibly in the background. Returns what went wrong, or null.
    /// </summary>
    public static string? Start()
    {
        try
        {
            if (IsInstalled)
            {
                Process.Start(new ProcessStartInfo(Path.Combine(Environment.SystemDirectory, "sc.exe"), $"start {ServiceName}")
                {
                    UseShellExecute = true,
                    Verb = "runas",
                    WindowStyle = ProcessWindowStyle.Hidden,
                })?.Dispose();
                return null;
            }

            if (!File.Exists(ProgramPath)) return $"{ProgramPath} is missing.";
            Process.Start(new ProcessStartInfo(ProgramPath, "--console") { CreateNoWindow = true })?.Dispose();
            return null;
        }
        catch (Win32Exception exception)
        {
            return exception.Message; // For example when the user answers "No".
        }
    }
}
