using System.Text;
using CommunityToolkit.Mvvm.ComponentModel;
using TidalPCARGB.Client.Services;

namespace TidalPCARGB.Client.ViewModels;

/// <summary>
/// Shows known colors on a device and asks the user what they see. Only the user can tell: a device can
/// accept every color without an error and still stay dark or stand still.
/// </summary>
public sealed partial class LightTestViewModel : ObservableObject
{
    private sealed record Step(string Name, string Question, string Show, string? Zone = null);

    private readonly DeviceViewModel _device;
    private readonly ServiceClient _service;
    private readonly string _appVersion;
    private readonly Step[] _steps;
    private readonly List<string> _answers = [];

    public LightTestViewModel(DeviceViewModel device, ServiceClient service, string appVersion)
    {
        _device = device;
        _service = service;
        _appVersion = appVersion;
        _steps =
        [
            Color("Red", "#FF0000"), Color("Green", "#00FF00"), Color("Blue", "#0000FF"), Color("White", "#FFFFFF"),
            new("Moving colors", "Do the colors change smoothly, without stopping?", "moving"),
            // With a single zone there is nothing to mix up.
            .. device.Zones.Where(_ => device.Zones.Count > 1)
                .Select(zone => new Step($"Zone \"{zone.Name}\"", $"Does only \"{zone.Name}\" blink?", "blink", zone.Id)),
        ];
        Title = $"Test the lights of {device.Name}";
    }

    public string Title { get; }

    public string Question => IsRunning ? _steps[_answers.Count].Question : "";

    public string Progress => IsRunning ? $"Step {_answers.Count + 1} of {_steps.Length}" : "";

    public bool IsRunning => _answers.Count < _steps.Length;

    public bool IsDone => !IsRunning;

    public string CloseText => IsDone ? "Done" : "End test";

    /// <summary>Headers for strips and fans are often empty, and nobody can say whether an empty one works.</summary>
    public bool CanBeEmpty => IsRunning && _steps[_answers.Count].Zone is not null && _device.Kind == "motherboard";

    public bool IsAllRight => IsDone && !_answers.Contains("No");

    public string Result => IsAllRight ? "Everything works" : "Something is wrong";

    /// <summary>All that is sent, in the format of GitHub. No serial numbers, and nothing about the user.</summary>
    public string Report
    {
        get
        {
            if (!IsDone) return "";
            var text = new StringBuilder()
                .Append("**Light test**\n\n")
                .Append($"- Device: {_device.Name}\n")
                .Append($"- Hardware ID: {_device.Id}\n")
                .Append($"- Details: {_device.Details}\n")
                .Append($"- TidalPCARGB: {_appVersion}\n")
                .Append($"- Result: {Result}\n\n")
                .Append("| Test | Right? |\n|---|---|\n");
            foreach (var (step, answer) in _steps.Zip(_answers)) text.Append($"| {step.Name} | {answer} |\n");
            return text.ToString();
        }
    }

    public Uri? SendPage => GitHub.NewLightTest(GitHub.Repository, $"Light test: {_device.Name}", Report);

    public bool CanSend => IsDone && GitHub.Repository.Length > 0;

    /// <summary>
    /// Shows the colors of this step. The service goes back to the normal lighting after 10 seconds, so call
    /// this again and again while the user looks.
    /// </summary>
    public void Show()
    {
        if (IsRunning) _service.TestLight(_device.Id, _steps[_answers.Count].Show, _steps[_answers.Count].Zone);
    }

    public void Yes() => Answer("Yes");

    public void No() => Answer("No");

    public void Empty() => Answer("Nothing connected");

    public void Stop() => _service.EndTest(_device.Id);

    private void Answer(string answer)
    {
        if (!IsRunning) return;
        _answers.Add(answer);
        OnPropertyChanged(string.Empty); // Everything here depends on the answers.
        if (IsRunning)
        {
            Show();
        }
        else
        {
            Stop();
        }
    }

    private static Step Color(string name, string color) =>
        new(name, $"Are all lights of this device {name.ToLowerInvariant()}?", color);
}
