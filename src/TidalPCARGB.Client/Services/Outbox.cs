using System.Text.Json.Nodes;

namespace TidalPCARGB.Client.Services;

/// <summary>
/// Sends changes one after another, in the order they were made. Dragging a slider makes many changes
/// a second, so a change that still waits is merged with a newer one for the same device and zone.
/// All calls must come from the same thread.
/// </summary>
public sealed class Outbox(Func<string, JsonObject, Task> send)
{
    private static readonly TimeSpan Pause = TimeSpan.FromMilliseconds(20);

    private readonly List<(string Method, JsonObject Parameters)> _waiting = [];
    private Task _sending = Task.CompletedTask;

    /// <summary>Goes up with every change. Tells whether something changed since an earlier look.</summary>
    public int Version { get; private set; }

    public void Add(string method, JsonObject parameters)
    {
        Version++;
        if (_waiting.Count > 0 && _waiting[^1].Method == method && SameTarget(_waiting[^1].Parameters, parameters))
        {
            Merge(_waiting[^1].Parameters, parameters);
        }
        else
        {
            _waiting.Add((method, parameters));
        }
        if (_sending.IsCompleted) _sending = SendAsync();
    }

    /// <summary>Drops everything that was not sent yet.</summary>
    public void Clear() => _waiting.Clear();

    public Task WhenEmptyAsync() => _sending;

    private async Task SendAsync()
    {
        while (_waiting.Count > 0)
        {
            var (method, parameters) = _waiting[0];
            _waiting.RemoveAt(0);
            await send(method, parameters);
            await Task.Delay(Pause);
        }
    }

    private static bool SameTarget(JsonObject a, JsonObject b) =>
        JsonNode.DeepEquals(a["device"], b["device"]) && JsonNode.DeepEquals(a["zone"], b["zone"]);

    private static void Merge(JsonObject older, JsonObject newer)
    {
        foreach (var (name, value) in newer)
        {
            if (value is JsonObject inner && older[name] is JsonObject existing)
            {
                Merge(existing, inner);
            }
            else
            {
                older[name] = value?.DeepClone();
            }
        }
    }
}
