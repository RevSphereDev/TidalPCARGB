using System.Net;
using TidalPCARGB.Client.Services;

namespace TidalPCARGB.Client.Tests;

[TestClass]
public sealed class UpdatesTests
{
    private sealed class FakeGitHub(Func<HttpResponseMessage> answer) : HttpMessageHandler
    {
        public string UserAgent { get; private set; } = "";

        protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellation)
        {
            UserAgent = request.Headers.UserAgent.ToString();
            return Task.FromResult(answer());
        }
    }

    private static async Task<Version?> Find(string installed, Func<HttpResponseMessage> answer)
    {
        using var updates = new Updates(Version.Parse(installed), Updates.LatestRelease, new FakeGitHub(answer));
        return await updates.FindNewerAsync();
    }

    private static HttpResponseMessage Release(string tag) => new() { Content = new StringContent($$"""{ "tag_name": "{{tag}}", "id": 1 }""") };

    [TestMethod]
    [DataRow("0.4.0", "v0.4.1", "0.4.1")]
    [DataRow("0.9.0", "v0.10.0", "0.10.0")] // Numbers, not letters
    [DataRow("0.4.0", "v0.4.0", null)]
    [DataRow("0.4.0.0", "v0.4.0", null)] // As .NET gives the version of a program
    [DataRow("0.5.0", "v0.4.9", null)]
    [DataRow("0.4.0", "9.9.9", null)]
    [DataRow("0.4.0", "v9.9", null)]
    [DataRow("0.4.0", "v9.9.9-beta", null)]
    public async Task FindsOnlyNewerVersions(string installed, string tag, string? expected) =>
        Assert.AreEqual(expected, (await Find(installed, () => Release(tag)))?.ToString());

    [TestMethod]
    [DataRow("")]
    [DataRow("<html>")]
    [DataRow("[]")]
    [DataRow("{}")]
    [DataRow("""{ "tag_name": 5 }""")]
    public void IgnoresAnswersWithoutAVersion(string answer) => Assert.IsNull(Updates.ReadVersion(answer));

    [TestMethod]
    public async Task IsQuietWithoutTheInternet()
    {
        Assert.IsNull(await Find("0.4.0", () => throw new HttpRequestException()));
        Assert.IsNull(await Find("0.4.0", () => throw new TaskCanceledException()));
        Assert.IsNull(await Find("0.4.0", () => new(HttpStatusCode.Forbidden)));
    }

    [TestMethod]
    public async Task TellsGitHubOnlyTheNameAndVersionOfTheApp()
    {
        var gitHub = new FakeGitHub(() => Release("v1.0.0"));
        using var updates = new Updates(new Version(0, 4, 0, 0), Updates.LatestRelease, gitHub);
        await updates.FindNewerAsync();
        Assert.AreEqual("TidalPCARGB/0.4.0", gitHub.UserAgent);
    }
}
