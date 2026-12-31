using System.Collections.Concurrent;

[assembly: Parallelize(Scope = ExecutionScope.MethodLevel)]

namespace TidalPCARGB.Client.Tests;

/// <summary>Runs a test the way the window runs: everything after an "await" continues on the same thread.</summary>
internal sealed class UiThread : SynchronizationContext
{
    private readonly BlockingCollection<(SendOrPostCallback Callback, object? State)> _work = [];

    public static void Run(Func<Task> test)
    {
        var before = Current;
        var thread = new UiThread();
        SetSynchronizationContext(thread);
        try
        {
            var done = test();
            done.ContinueWith(_ => thread._work.CompleteAdding(), TaskScheduler.Default);
            foreach (var (callback, state) in thread._work.GetConsumingEnumerable()) callback(state);
            done.GetAwaiter().GetResult();
        }
        finally
        {
            SetSynchronizationContext(before);
        }
    }

    public override void Post(SendOrPostCallback callback, object? state)
    {
        try
        {
            _work.Add((callback, state));
        }
        catch (InvalidOperationException)
        {
            // The test is over.
        }
    }
}
