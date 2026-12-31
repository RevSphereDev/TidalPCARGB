namespace TidalPCARGB.Client.Services;

/// <summary>Remembers which hints the user closed, so that they do not come back with every start.</summary>
public static class ClosedHints
{
    private static readonly string FilePath = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "TidalPCARGB", "closed-hints.txt");

    private static readonly HashSet<string> Hints = Load();

    public static bool Contains(string hint) => Hints.Contains(hint);

    public static void Add(string hint)
    {
        if (Hints.Add(hint)) Save();
    }

    public static void Remove(string hint)
    {
        if (Hints.Remove(hint)) Save();
    }

    private static void Save()
    {
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(FilePath)!);
            File.WriteAllLines(FilePath, Hints);
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            // Then it is forgotten after the next start.
        }
    }

    private static HashSet<string> Load()
    {
        try
        {
            return File.Exists(FilePath) ? [.. File.ReadAllLines(FilePath)] : [];
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            return [];
        }
    }
}
