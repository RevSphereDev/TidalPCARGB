namespace TidalPCARGB.Client.Services;

/// <summary>The public home of this project.</summary>
public static class GitHub
{
    /// <summary>"owner/name", or empty to hide everything that needs it.</summary>
    public const string Repository = "RevSphereDev/TidalPCARGB";

    /// <summary>
    /// The page that starts a new issue with this result already in it. The user sees it there and sends it.
    /// The form is .github/ISSUE_TEMPLATE/light-test.yml.
    /// Null without a repository.
    /// </summary>
    public static Uri? NewLightTest(string repository, string title, string result) => repository.Length == 0
        ? null
        : new Uri($"https://github.com/{repository}/issues/new?template=light-test.yml&title={Uri.EscapeDataString(title)}&result={Uri.EscapeDataString(result)}");
}
