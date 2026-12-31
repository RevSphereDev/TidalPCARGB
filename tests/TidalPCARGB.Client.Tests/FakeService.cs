using System.Buffers.Binary;
using System.Collections.Concurrent;
using System.IO.Pipes;
using System.Text;
using System.Text.Json.Nodes;

namespace TidalPCARGB.Client.Tests;

/// <summary>A stand-in for the lighting service, on a pipe of its own.</summary>
internal sealed class FakeService : IDisposable
{
    private readonly CancellationTokenSource _stop = new();
    private volatile NamedPipeServerStream? _pipe;

    /// <param name="answer">Returns the result of a request. An exception becomes an error reply.</param>
    public FakeService(Func<string, JsonObject, Task<JsonNode>> answer, string? pipeName = null)
    {
        PipeName = pipeName ?? $"TidalPCARGB-Test-{Guid.NewGuid():N}";
        _ = Task.Run(() => RunAsync(answer));
    }

    public string PipeName { get; }

    /// <summary>The methods of all requests so far.</summary>
    public ConcurrentQueue<string> Requests { get; } = new();

    public static JsonObject State(bool on = true) => JsonNode.Parse($$"""
        {
          "on": {{(on ? "true" : "false")}}, "brightness": 80,
          "effects": [{ "id": "tide", "name": "Tide", "colors": 2, "animated": true, "directional": true, "sound": false }],
          "sensors": [{ "id": "cpu", "name": "CPU", "coolAt": 40, "hotAt": 80, "problem": "" }],
          "devices": [{
            "id": "board", "name": "Board", "vendor": "Test", "kind": "motherboard", "connection": "USB", "details": "",
            "enabled": true, "responding": true, "confirmed": false, "confirmedBy": 1, "problem": "",
            "zones": [{
              "id": "strip", "name": "Strip", "maxLeds": 100,
              "leds": [{ "x": 5, "y": 5, "width": 8, "height": 8 }, { "x": 15, "y": 5, "width": 8, "height": 8, "name": "B" }],
              "light": {
                "effect": "tide", "colors": ["#0028FF", "#00FFAA"], "speed": 40, "brightness": 100, "reverse": false,
                "follow": "cpu", "scale": ["#0028FF", "#00FF00", "#FF0000"], "coolAt": 45, "hotAt": 75
              }
            }]
          }],
          "others": [{ "name": "Mouse", "kind": "mouse", "title": "No lights", "message": "None", "action": "", "id": "" }],
          "rivals": ["Other RGB app"]
        }
        """)!.AsObject();

    public static JsonObject Hello() => new() { ["version"] = "1", ["protocol"] = 3, ["service"] = true };

    public async Task SendAsync(JsonNode message)
    {
        var text = Encoding.UTF8.GetBytes(message.ToJsonString());
        var packet = new byte[4 + text.Length];
        BinaryPrimitives.WriteInt32LittleEndian(packet, text.Length);
        text.CopyTo(packet, 4);
        await _pipe!.WriteAsync(packet);
    }

    public void Dispose()
    {
        _stop.Cancel();
        _pipe?.Dispose();
    }

    private async Task RunAsync(Func<string, JsonObject, Task<JsonNode>> answer)
    {
        while (!_stop.IsCancellationRequested)
        {
            try
            {
                await using var pipe = new NamedPipeServerStream(PipeName, PipeDirection.InOut, 1,
                    PipeTransmissionMode.Byte, PipeOptions.Asynchronous);
                await pipe.WaitForConnectionAsync(_stop.Token);
                _pipe = pipe;
                while (true)
                {
                    var header = new byte[4];
                    await pipe.ReadExactlyAsync(header, _stop.Token);
                    var body = new byte[BinaryPrimitives.ReadInt32LittleEndian(header)];
                    await pipe.ReadExactlyAsync(body, _stop.Token);
                    var request = JsonNode.Parse(body)!.AsObject();
                    var method = request["method"]!.GetValue<string>();
                    Requests.Enqueue(method);

                    var reply = new JsonObject { ["id"] = request["id"]!.DeepClone() };
                    try
                    {
                        reply["result"] = method == "hello" ? Hello() : await answer(method, request["params"]!.AsObject());
                    }
                    catch (InvalidOperationException exception)
                    {
                        reply["error"] = exception.Message;
                    }
                    await SendAsync(reply);
                }
            }
            catch (Exception exception) when (exception is IOException or OperationCanceledException or ObjectDisposedException)
            {
                // The client left, or the test is over.
            }
        }
    }
}
