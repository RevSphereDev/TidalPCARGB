using System.Net.Http.Headers;
using System.Text.Json;

namespace TidalPCARGB.Client.Services;

/// <summary>Asks GitHub for the newest release. Nothing is downloaded or installed: the user does that.</summary>
public sealed class Updates : IDisposable
{
    private readonly HttpClient _http;
    private readonly Uri _address;
    private readonly Version _installed;

    public Updates(Version installed, Uri address, HttpMessageHandler? handler = null)
    {
        _installed = installed;
        _address = address;
        _http = new HttpClient(handler ?? new HttpClientHandler())
        {
            Timeout = TimeSpan.FromSeconds(15),
            MaxResponseContentBufferSize = 1024 * 1024,
        };
        // GitHub wants a name. It gets nothing about the user or the PC.
        _http.DefaultRequestHeaders.UserAgent.Add(new ProductInfoHeaderValue("TidalPCARGB", installed.ToString(3)));
    }

    public static Uri LatestRelease { get; } = new($"https://api.github.com/repos/{GitHub.Repository}/releases/latest");

    /// <summary>For the browser.</summary>
    public static Uri DownloadPage { get; } = new($"https://github.com/{GitHub.Repository}/releases/latest");

    /// <summary>The newest version if it is newer than the installed one. Null otherwise, and also without the internet.</summary>
    public async Task<Version?> FindNewerAsync()
    {
        try
        {
            return ReadVersion(await _http.GetStringAsync(_address)) is { } newest && newest > _installed ? newest : null;
        }
        catch (Exception exception) when (exception is HttpRequestException or OperationCanceledException or InvalidOperationException)
        {
            return null; // Not important enough to bother the user.
        }
    }

    public void Dispose() => _http.Dispose();

    /// <summary>The version in the answer of GitHub, such as 1.2.3 for "v1.2.3". Null when there is none.</summary>
    public static Version? ReadVersion(string answer)
    {
        try
        {
            using var json = JsonDocument.Parse(answer);
            return json.RootElement.ValueKind == JsonValueKind.Object
                && json.RootElement.TryGetProperty("tag_name", out var tag) && tag.ValueKind == JsonValueKind.String
                && tag.GetString() is ['v', .. var number]
                && Version.TryParse(number, out var version) && version is { Build: >= 0, Revision: < 0 } ? version : null;
        }
        catch (JsonException)
        {
            return null;
        }
    }
}
