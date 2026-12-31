using System.Text.Json.Nodes;
using TidalPCARGB.Client.Services;

namespace TidalPCARGB.Client.Tests;

[TestClass]
public sealed class ServiceClientTests
{
    private static readonly TimeSpan Patience = TimeSpan.FromSeconds(10);

    /// <summary>Completes when the client raises "Connected" for the next time.</summary>
    private static Task NextConnect(ServiceClient client)
    {
        var connected = new TaskCompletionSource();
        client.Connected += _ => connected.TrySetResult();
        return connected.Task.WaitAsync(Patience);
    }

    private static async Task<ServiceClient> ConnectAsync(FakeService service, TimeSpan? requestTimeout = null)
    {
        var client = new ServiceClient(service.PipeName, requestTimeout);
        var connected = NextConnect(client);
        client.Start();
        await connected;
        return client;
    }

    [TestMethod]
    public void ReadsTheState() => UiThread.Run(async () =>
    {
        using var service = new FakeService((_, _) => Task.FromResult<JsonNode>(FakeService.State()));
        using var client = await ConnectAsync(service);
        var state = await client.GetStateAsync();

        Assert.IsTrue(state.On);
        Assert.AreEqual(80, state.Brightness);
        Assert.AreEqual(new EffectInfo("tide", "Tide", 2, true, true, false), state.Effects.Single());
        Assert.AreEqual(new SensorInfo("cpu", "CPU", 40, 80, ""), state.Sensors.Single());
        var zone = state.Devices.Single().Zones.Single();
        Assert.AreEqual(100, zone.MaxLeds);
        Assert.AreEqual(new LedInfo("B", 15, 5, 8, 8), zone.Leds[1]);
        Assert.IsNull(zone.Leds[0].Name);
        Assert.AreEqual("#00FFAA", zone.Light.Colors[1]);
        Assert.IsNull(zone.Light.Custom);
        Assert.AreEqual("cpu", zone.Light.Follow);
        Assert.AreEqual("#FF0000", zone.Light.Scale[2]);
        Assert.AreEqual((45, 75), (zone.Light.CoolAt, zone.Light.HotAt));
        Assert.AreEqual("No lights", state.Others.Single().Title);
        Assert.AreEqual("Other RGB app", state.Rivals.Single());
    });

    [TestMethod]
    public void NeverReturnsAStateFromBeforeAChange() => UiThread.Run(async () =>
    {
        ServiceClient? client = null;
        var ui = SynchronizationContext.Current!;
        var on = true;
        var asked = 0;
        using var service = new FakeService(async (method, parameters) =>
        {
            if (method == "setMaster") on = parameters["on"]!.GetValue<bool>();
            if (method != "getState") return new JsonObject();
            var state = FakeService.State(on);
            if (++asked == 1)
            {
                // The user turns the lights off while the answer is on its way.
                var changed = new TaskCompletionSource();
                ui.Post(_ => { client!.SetMaster(false, 80); changed.SetResult(); }, null);
                await changed.Task;
            }
            return state;
        });
        using (client = await ConnectAsync(service))
        {
            Assert.IsFalse((await client.GetStateAsync()).On);
            Assert.AreEqual(2, asked);
        }
    });

    [TestMethod]
    public void SendsOnlyTheChangedFields() => UiThread.Run(async () =>
    {
        JsonObject? received = null;
        using var service = new FakeService((method, parameters) =>
        {
            if (method == "setZone") received = parameters;
            return Task.FromResult<JsonNode>(FakeService.State());
        });
        using var client = await ConnectAsync(service);
        client.SetLight("board", "*", new LightEdit { Speed = 7 });
        await client.GetStateAsync();

        Assert.AreEqual("""{"device":"board","zone":"*","light":{"speed":7}}""", received!.ToJsonString());
    });

    [TestMethod]
    public void ReportsWhenAChangeIsRefused() => UiThread.Run(async () =>
    {
        using var service = new FakeService((_, _) => throw new InvalidOperationException("No such device or zone"));
        using var client = await ConnectAsync(service);
        var changed = new TaskCompletionSource();
        client.Changed += () => changed.TrySetResult();
        client.Identify("gone", "zone");
        await changed.Task.WaitAsync(Patience);

        var error = await Assert.ThrowsExactlyAsync<ServiceException>(client.GetStateAsync);
        Assert.AreEqual("No such device or zone", error.Message);
    });

    [TestMethod]
    public void PassesOnEvents() => UiThread.Run(async () =>
    {
        using var service = new FakeService((_, _) => Task.FromResult<JsonNode>(FakeService.State()));
        using var client = await ConnectAsync(service);
        var frame = new TaskCompletionSource<LiveFrame>();
        client.FrameReceived += live => frame.TrySetResult(live);
        await service.SendAsync(JsonNode.Parse(
            """{"event":"frame","devices":{"board":["FF000001FF02",""]},"temperatures":{"cpu":51.5},"screen":false}""")!);

        var live = await frame.Task.WaitAsync(Patience);
        CollectionAssert.AreEqual(new byte[] { 0xFF, 0, 0, 1, 0xFF, 2 }, live.Colors["board"][0]);
        Assert.IsEmpty(live.Colors["board"][1]);
        Assert.AreEqual(51.5, live.Temperatures["cpu"]);
        Assert.IsNull(live.Loudness);
        Assert.IsFalse(live.Screen);
    });

    [TestMethod]
    public void ConnectsAgainAfterTheServiceRestarts() => UiThread.Run(async () =>
    {
        var answer = (string _, JsonObject _) => Task.FromResult<JsonNode>(FakeService.State());
        var service = new FakeService(answer);
        using var client = await ConnectAsync(service);
        var disconnected = new TaskCompletionSource();
        client.Disconnected += () => disconnected.TrySetResult();
        service.Dispose();
        await disconnected.Task.WaitAsync(Patience);
        await Assert.ThrowsExactlyAsync<IOException>(client.GetStateAsync);

        var connected = NextConnect(client);
        using var restarted = new FakeService(answer, service.PipeName);
        await connected;
        Assert.IsTrue((await client.GetStateAsync()).On);
    });

    [TestMethod]
    public void TreatsASilentServiceAsGone() => UiThread.Run(async () =>
    {
        using var service = new FakeService(async (_, _) =>
        {
            await Task.Delay(Timeout.Infinite);
            return new JsonObject();
        });
        using var client = await ConnectAsync(service, requestTimeout: TimeSpan.FromMilliseconds(300));
        var disconnected = new TaskCompletionSource();
        client.Disconnected += () => disconnected.TrySetResult();

        await Assert.ThrowsExactlyAsync<IOException>(client.GetStateAsync);
        await disconnected.Task.WaitAsync(Patience);
    });
}
