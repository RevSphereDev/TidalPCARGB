using System.Text.Json.Nodes;
using TidalPCARGB.Client.Services;

namespace TidalPCARGB.Client.Tests;

[TestClass]
public sealed class OutboxTests
{
    private readonly List<string> _sent = [];
    private readonly TaskCompletionSource _firstIsDone = new();

    private Outbox CreateOutbox() => new(async (method, parameters) =>
    {
        _sent.Add($"{method} {parameters.ToJsonString()}".Replace("\"", ""));
        if (_sent.Count == 1) await _firstIsDone.Task;
    });

    private static JsonObject Light(string zone, string field, int value) =>
        new() { ["zone"] = zone, ["light"] = new JsonObject { [field] = value } };

    [TestMethod]
    public void MergesChangesThatWaitForTheSameZone() => UiThread.Run(async () =>
    {
        var outbox = CreateOutbox();
        outbox.Add("setZone", Light("a", "speed", 1)); // On its way, so it cannot change anymore.
        outbox.Add("setZone", Light("a", "speed", 2));
        outbox.Add("setZone", Light("a", "brightness", 9));
        outbox.Add("setZone", Light("a", "speed", 3));
        _firstIsDone.SetResult();
        await outbox.WhenEmptyAsync();

        CollectionAssert.AreEqual(new[] { "setZone {zone:a,light:{speed:1}}", "setZone {zone:a,light:{speed:3,brightness:9}}" }, _sent);
    });

    [TestMethod]
    public void KeepsTheOrderOfDifferentTargets() => UiThread.Run(async () =>
    {
        var outbox = CreateOutbox();
        outbox.Add("setZone", Light("a", "speed", 1));
        outbox.Add("setZone", Light("a", "speed", 2));
        outbox.Add("setZone", Light("*", "speed", 3));
        outbox.Add("setZone", Light("a", "speed", 4)); // Merging this with the 2 would let the 3 win.
        outbox.Add("setLedCount", new JsonObject { ["zone"] = "a", ["count"] = 5 });
        _firstIsDone.SetResult();
        await outbox.WhenEmptyAsync();

        CollectionAssert.AreEqual(new[]
        {
            "setZone {zone:a,light:{speed:1}}", "setZone {zone:a,light:{speed:2}}", "setZone {zone:*,light:{speed:3}}",
            "setZone {zone:a,light:{speed:4}}", "setLedCount {zone:a,count:5}",
        }, _sent);
    });

    [TestMethod]
    public void WorksAgainAfterItWasEmpty() => UiThread.Run(async () =>
    {
        var outbox = CreateOutbox();
        _firstIsDone.SetResult();
        outbox.Add("rescan", []);
        await outbox.WhenEmptyAsync();
        outbox.Add("rescan", []);
        await outbox.WhenEmptyAsync();

        Assert.HasCount(2, _sent);
        Assert.AreEqual(2, outbox.Version);
    });
}
