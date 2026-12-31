using System.Buffers.Binary;
using System.Collections.Concurrent;
using System.Diagnostics;
using System.IO.Pipes;
using System.Security.Principal;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization.Metadata;

namespace TidalPCARGB.Client.Services;

/// <summary>The service answered a request with an error.</summary>
public sealed class ServiceException(string message) : Exception(message);

/// <summary>
/// The connection to the lighting service. It connects in the background and keeps trying, so the
/// window also works when the service starts later or restarts.
/// All functions must be called from the same thread. All events come from a background thread.
/// </summary>
public sealed class ServiceClient : IDisposable
{
    public const string DefaultPipeName = "TidalPCARGB";

    private const int SupportedProtocol = 3;
    private const int MaxMessage = 16 * 1024 * 1024;
    private static readonly TimeSpan RetryDelay = TimeSpan.FromMilliseconds(500);

    private readonly string _pipeName;
    private readonly TimeSpan _requestTimeout;
    private readonly CancellationTokenSource _stop = new();
    private readonly SemaphoreSlim _writeLock = new(1, 1);
    private readonly ConcurrentDictionary<int, TaskCompletionSource<JsonElement>> _waiting = new();
    private readonly Outbox _outbox;
    private volatile Stream? _pipe;
    private int _lastRequestId;

    /// <param name="requestTimeout">A service that takes longer to answer counts as gone. Default: 5 seconds.</param>
    public ServiceClient(string pipeName, TimeSpan? requestTimeout = null)
    {
        _pipeName = pipeName;
        _requestTimeout = requestTimeout ?? TimeSpan.FromSeconds(5);
        _outbox = new Outbox(SendChangeAsync);
    }

    public event Action<HelloReply>? Connected;

    /// <summary>Raised when the connection ends, and also when the first attempt finds no service.</summary>
    public event Action? Disconnected;

    /// <summary>
    /// Something changed that this client did not do itself, or a change was refused. Time to call
    /// <see cref="GetStateAsync"/>.
    /// </summary>
    public event Action? Changed;

    public event Action<LiveFrame>? FrameReceived;

    public void Start() => _ = Task.Run(() => RunAsync(_stop.Token));

    public void Dispose() => _stop.Cancel();

    /// <summary>The current state, with all changes made here so far.</summary>
    /// <exception cref="IOException">The connection ended.</exception>
    /// <exception cref="ServiceException">The service could not answer.</exception>
    public async Task<ServiceState> GetStateAsync()
    {
        while (true)
        {
            await _outbox.WhenEmptyAsync();
            var version = _outbox.Version;
            var result = await RequestAsync("getState");
            if (version != _outbox.Version) continue; // Already outdated: the user made another change.
            return Parse(result, ProtocolJson.Default.ServiceState);
        }
    }

    // The changes below are sent in the background. For device and zone, "*" stands for all.

    public void SetLight(string device, string zone, LightEdit edit) => _outbox.Add("setZone", new JsonObject
    {
        ["device"] = device,
        ["zone"] = zone,
        ["light"] = JsonSerializer.SerializeToNode(edit, ProtocolJson.Default.LightEdit),
    });

    public void SetLedCount(string device, string zone, int count) =>
        _outbox.Add("setLedCount", new JsonObject { ["device"] = device, ["zone"] = zone, ["count"] = count });

    /// <summary>Also turns on an experimental device that was not used before.</summary>
    public void SetDeviceEnabled(string device, bool enabled) =>
        _outbox.Add("setDeviceEnabled", new JsonObject { ["device"] = device, ["enabled"] = enabled });

    public void SetMaster(bool on, int brightness) =>
        _outbox.Add("setMaster", new JsonObject { ["on"] = on, ["brightness"] = brightness });

    public void SetMemoryEnabled(bool enabled) =>
        _outbox.Add("setMemoryEnabled", new JsonObject { ["enabled"] = enabled });

    /// <summary>Lets one zone blink for a few seconds.</summary>
    public void Identify(string device, string zone) =>
        _outbox.Add("identify", new JsonObject { ["device"] = device, ["zone"] = zone });

    /// <summary>Shows something on a device for 10 seconds, whatever is set.</summary>
    /// <param name="show">A color as #RRGGBB, "moving", or "blink" for one zone.</param>
    public void TestLight(string device, string show, string? zone = null)
    {
        var parameters = new JsonObject { ["device"] = device, ["show"] = show };
        if (zone is not null) parameters["zone"] = zone;
        _outbox.Add("testLight", parameters);
    }

    public void EndTest(string device) => _outbox.Add("endTest", new JsonObject { ["device"] = device });

    public void Rescan() => _outbox.Add("rescan", []);

    /// <summary>Only possible while the service runs as a normal program.</summary>
    public void StopService() => _outbox.Add("stop", []);

    public void WatchFrames(bool on) => _outbox.Add("watchFrames", new JsonObject { ["on"] = on });

    private async Task SendChangeAsync(string method, JsonObject parameters)
    {
        try
        {
            await RequestAsync(method, parameters);
        }
        catch (ServiceException)
        {
            Changed?.Invoke(); // Show what is really set.
        }
        catch (IOException)
        {
            _outbox.Clear(); // The window loads everything again after the next connect.
        }
    }

    private async Task<JsonElement> RequestAsync(string method, JsonObject? parameters = null)
    {
        var pipe = _pipe ?? throw new IOException("Not connected to the service");
        var id = Interlocked.Increment(ref _lastRequestId);
        var reply = new TaskCompletionSource<JsonElement>(TaskCreationOptions.RunContinuationsAsynchronously);
        _waiting[id] = reply;
        try
        {
            var request = new JsonObject { ["id"] = id, ["method"] = method, ["params"] = parameters ?? [] };
            await WriteAsync(pipe, Encoding.UTF8.GetBytes(request.ToJsonString())).ConfigureAwait(false);
            return await reply.Task.WaitAsync(_requestTimeout).ConfigureAwait(false);
        }
        catch (TimeoutException exception)
        {
            await pipe.DisposeAsync().ConfigureAwait(false); // Ends the read loop, which then connects again.
            throw new IOException("The service does not answer", exception);
        }
        catch (Exception exception) when (exception is ObjectDisposedException or InvalidOperationException)
        {
            throw new IOException("The connection to the service was closed", exception);
        }
        finally
        {
            _waiting.TryRemove(id, out _);
        }
    }

    private static T Parse<T>(JsonElement json, JsonTypeInfo<T> type)
    {
        try
        {
            return json.Deserialize(type) ?? throw new ServiceException("The service sent an empty answer");
        }
        catch (JsonException exception)
        {
            throw new ServiceException($"The service sent something unexpected: {exception.Message}");
        }
    }

    private async Task WriteAsync(Stream pipe, byte[] message)
    {
        // Every message starts with its length, as 4 bytes in little-endian order.
        var packet = new byte[4 + message.Length];
        BinaryPrimitives.WriteInt32LittleEndian(packet, message.Length);
        message.CopyTo(packet, 4);

        await _writeLock.WaitAsync().ConfigureAwait(false);
        try
        {
            await pipe.WriteAsync(packet).ConfigureAwait(false);
        }
        finally
        {
            _writeLock.Release();
        }
    }

    private async Task RunAsync(CancellationToken stop)
    {
        var reportedMissing = false;
        while (!stop.IsCancellationRequested)
        {
            var connected = false;
            try
            {
                // "ReadWrite" and not "FullControl": the service gives normal users just that.
                // "Anonymous" keeps whoever owns the pipe from acting in the name of this user.
                await using var pipe = new NamedPipeClientStream(".", _pipeName, PipeAccessRights.ReadWrite,
                    PipeOptions.Asynchronous, TokenImpersonationLevel.Anonymous, HandleInheritability.None);
                await pipe.ConnectAsync(50, stop).ConfigureAwait(false);

                _pipe = pipe;
                var reading = ReadAsync(pipe, stop);
                var hello = Parse(await RequestAsync("hello").ConfigureAwait(false), ProtocolJson.Default.HelloReply);
                if (hello.Protocol != SupportedProtocol) throw new IOException("The service has another version");

                connected = true;
                Connected?.Invoke(hello);
                await reading.ConfigureAwait(false);
            }
            catch (Exception exception)
            {
                // Not running, stopped, or it sent something wrong. Whatever it was, a new attempt may work.
                Debug.WriteLine($"Connection: {exception.Message}");
            }

            _pipe = null;
            if (connected || !reportedMissing) Disconnected?.Invoke();
            reportedMissing = true;

            try
            {
                await Task.Delay(RetryDelay, stop).ConfigureAwait(false);
            }
            catch (OperationCanceledException)
            {
                return;
            }
        }
    }

    private async Task ReadAsync(Stream pipe, CancellationToken stop)
    {
        try
        {
            var header = new byte[4];
            while (true)
            {
                await pipe.ReadExactlyAsync(header, stop).ConfigureAwait(false);
                var length = BinaryPrimitives.ReadInt32LittleEndian(header);
                if (length is <= 0 or > MaxMessage) throw new IOException("The service sent something unreadable");
                var message = new byte[length];
                await pipe.ReadExactlyAsync(message, stop).ConfigureAwait(false);
                Handle(message);
            }
        }
        finally
        {
            foreach (var waiting in _waiting.Values) waiting.TrySetException(new IOException("The service is gone"));
        }
    }

    private void Handle(byte[] message)
    {
        using var document = JsonDocument.Parse(message);
        var root = document.RootElement;

        if (root.TryGetProperty("event", out var name))
        {
            if (name.ValueEquals("changed")) Changed?.Invoke();
            if (name.ValueEquals("frame")) FrameReceived?.Invoke(ReadFrame(root));
            return;
        }

        if (!root.TryGetProperty("id", out var id) || id.ValueKind != JsonValueKind.Number) return;
        if (!_waiting.TryGetValue(id.GetInt32(), out var waiting)) return;
        if (root.TryGetProperty("error", out var error))
        {
            waiting.TrySetException(new ServiceException(error.GetString() ?? "Unknown error"));
        }
        else
        {
            waiting.TrySetResult(root.GetProperty("result").Clone());
        }
    }

    private static LiveFrame ReadFrame(JsonElement frame) => new(
        frame.GetProperty("devices").EnumerateObject().ToDictionary(
            device => device.Name,
            device => device.Value.EnumerateArray().Select(zone => Convert.FromHexString(zone.GetString() ?? "")).ToArray()),
        frame.GetProperty("temperatures").EnumerateObject().ToDictionary(sensor => sensor.Name, sensor => sensor.Value.GetDouble()),
        frame.TryGetProperty("loudness", out var loudness) ? loudness.GetDouble() : null,
        frame.TryGetProperty("screen", out var screen) ? screen.GetBoolean() : null);
}
