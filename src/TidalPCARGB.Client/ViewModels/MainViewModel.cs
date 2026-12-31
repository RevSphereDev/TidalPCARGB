using System.Collections.ObjectModel;
using CommunityToolkit.Mvvm.ComponentModel;
using Microsoft.UI.Dispatching;
using TidalPCARGB.Client.Services;

namespace TidalPCARGB.Client.ViewModels;

/// <summary>The whole window.</summary>
public sealed partial class MainViewModel : ObservableObject, IDisposable
{
    private const string WindowsLightingHint = "windows lighting";
    private const string AllUpdatesHint = "new versions"; // Closed: the user does not want to hear about them.
    private static readonly string[] KindOrder = ["motherboard", "graphicsCard", "memory", "keyboard", "mouse"];

    private readonly ServiceClient _service = new(PipeName);
    private readonly Updates _updates = new(InstalledVersion, UpdatesAddress);
    private readonly CancellationTokenSource _closed = new();
    private readonly DispatcherQueue _ui;
    private readonly PageGroup _lit = new("Lights");
    private readonly PageGroup _unlit = new("Not lit");
    private LiveFrame? _nextFrame;
    private bool _hasLookedForService;
    private bool _loading;
    private bool _reloading;
    private bool _reloadAgain;

    public MainViewModel(DispatcherQueue ui)
    {
        _ui = ui;
        AllLights = new AllLightsViewModel(Devices);
        AllLights.Opened += device => Page = device;
        Lighting = new LightingViewModel(_service);
        Lighting.UsedEverywhere += Reload;
        _lit.Add(AllLights);
        Groups = [_lit, _unlit];
        Page = AllLights;

        _service.Connected += hello => _ui.TryEnqueue(() => OnConnected(hello));
        _service.Disconnected += () => _ui.TryEnqueue(OnDisconnected);
        _service.Changed += () => _ui.TryEnqueue(Reload);
        _service.FrameReceived += OnFrameReceived;
        _service.Start();
        _ = LookForUpdatesAsync();
    }

    private static Version InstalledVersion => typeof(MainViewModel).Assembly.GetName().Version!;

    // To try the message without a new release: TIDAL_UPDATES=address of an answer like that of GitHub.
    private static Uri UpdatesAddress =>
#if DEBUG
        Environment.GetEnvironmentVariable("TIDAL_UPDATES") is { Length: > 0 } address ? new Uri(address) :
#endif
        Updates.LatestRelease;

    // To try the window without touching the real lights: TIDAL_PIPE=name of the pipe of another service.
    private static string PipeName =>
#if DEBUG
        Environment.GetEnvironmentVariable("TIDAL_PIPE") ??
#endif
        ServiceClient.DefaultPipeName;

    public ObservableCollection<DeviceViewModel> Devices { get; } = [];

    public AllLightsViewModel AllLights { get; }

    /// <summary>Changes the lighting of whatever is selected.</summary>
    public LightingViewModel Lighting { get; }

    /// <summary>The list on the left.</summary>
    public IReadOnlyList<PageGroup> Groups { get; }

    [ObservableProperty]
    [NotifyPropertyChangedFor(nameof(CanChangeLighting))]
    public partial PageViewModel? Page { get; set; }

    [ObservableProperty]
    [NotifyPropertyChangedFor(nameof(CanChangeLighting))]
    public partial bool IsConnected { get; private set; }

    /// <summary>The service is not running, as opposed to "not known yet".</summary>
    [ObservableProperty]
    public partial bool IsServiceMissing { get; private set; }

    [ObservableProperty]
    [NotifyPropertyChangedFor(nameof(MissingTitle))]
    public partial bool IsStarting { get; private set; }

    public string MissingTitle => IsStarting ? "Starting the lights" : "The lighting service is not running";

    /// <summary>What went wrong, or empty.</summary>
    [ObservableProperty]
    [NotifyPropertyChangedFor(nameof(HasProblem))]
    public partial string Problem { get; private set; } = "";

    public bool HasProblem => Problem.Length > 0;

    /// <summary>The service runs as a normal program, so this window can also stop it.</summary>
    [ObservableProperty]
    public partial bool CanStopService { get; private set; }

    [ObservableProperty]
    public partial bool IsOn { get; set; }

    [ObservableProperty]
    public partial double Brightness { get; set; }

    /// <summary>Names of other running programs that control lights.</summary>
    [ObservableProperty]
    public partial string Rivals { get; private set; } = "";

    [ObservableProperty]
    public partial bool IsRivalsHintOpen { get; private set; }

    /// <summary>Windows itself also sets the colors of one of these devices.</summary>
    [ObservableProperty]
    public partial bool IsWindowsLightingHintOpen { get; private set; }

    /// <summary>A newer version of this app, for example "0.5.0", or empty.</summary>
    [ObservableProperty]
    [NotifyPropertyChangedFor(nameof(UpdateTitle), nameof(IsUpdateHintOpen))]
    public partial string NewVersion { get; private set; } = "";

    public string UpdateTitle => $"Version {NewVersion} is available";

    public string UpdateMessage => $"You have {InstalledVersion.ToString(3)}. Your settings stay when you update.";

    public bool IsUpdateHintOpen => NewVersion.Length > 0 && !ClosedHints.Contains(UpdateHint);

    /// <summary>Without this, the app never asks GitHub.</summary>
    public bool LooksForUpdates
    {
        get => !ClosedHints.Contains(AllUpdatesHint);
        set
        {
            if (value == LooksForUpdates) return;
            if (value) ClosedHints.Remove(AllUpdatesHint);
            else ClosedHints.Add(AllUpdatesHint);
            OnPropertyChanged();
            _ = AskForUpdateAsync();
        }
    }

    private string UpdateHint => $"version {NewVersion}"; // Comes back for the version after that.

    private string RivalsHint => $"rivals: {Rivals}"; // Comes back when yet another program is found.

    public bool CanChangeLighting => IsConnected && Page is AllLightsViewModel or DeviceViewModel;

    /// <summary>False while nobody can see the window. Then there is no need for live colors.</summary>
    public bool IsVisible
    {
        get;
        set
        {
            if (field == value) return;
            field = value;
            if (!IsConnected) return;
            _service.WatchFrames(value);
            if (value) Reload(); // Other settings may have changed too, such as those of Windows.
        }
    } = true;

    public async Task StartServiceAsync()
    {
        Problem = "";
        IsStarting = true;
        Problem = await Task.Run(ServiceLauncher.Start) ?? ""; // Waits while Windows asks for permission.
        for (var i = 0; i < 30 && !IsConnected && !HasProblem; i++) await Task.Delay(500);
        IsStarting = false;
        if (!IsConnected && !HasProblem) Problem = "The service was started but does not answer.";
    }

    public void CloseRivalsHint() => ClosedHints.Add(RivalsHint);

    public void CloseUpdateHint()
    {
        ClosedHints.Add(UpdateHint);
        OnPropertyChanged(nameof(IsUpdateHintOpen));
    }

    public void CloseWindowsLightingHint() => ClosedHints.Add(WindowsLightingHint);

    public void StopService() => _service.StopService();

    public void Rescan() => _service.Rescan();

    public void Dispose()
    {
        _closed.Cancel();
        _updates.Dispose();
        _service.Dispose();
    }

    // Now, and once a day while the window stays open.
    private async Task LookForUpdatesAsync()
    {
        using var timer = new PeriodicTimer(TimeSpan.FromDays(1));
        try
        {
            do await AskForUpdateAsync();
            while (await timer.WaitForNextTickAsync(_closed.Token));
        }
        catch (OperationCanceledException)
        {
            // The window was closed.
        }
    }

    private async Task AskForUpdateAsync()
    {
        var newest = LooksForUpdates ? await _updates.FindNewerAsync() : null;
        NewVersion = LooksForUpdates && newest is not null ? newest.ToString() : ""; // It can be turned off while waiting.
    }

    private void OnConnected(HelloReply hello)
    {
        _hasLookedForService = true;
        CanStopService = !hello.Service;
        _service.WatchFrames(IsVisible);
        Reload();
    }

    private async void OnDisconnected()
    {
        var isFirstLook = !_hasLookedForService;
        _hasLookedForService = true;
        IsConnected = false;
        IsServiceMissing = true;

        // Opening the app is enough to get the lights going. Later on the user decides, because they may
        // have stopped them on purpose. So may an installed service, which also needs their permission.
        if (isFirstLook && !ServiceLauncher.IsInstalled) await StartServiceAsync();
    }

    private async void Reload()
    {
        if (_reloading)
        {
            _reloadAgain = true;
            return;
        }
        _reloading = true;
        try
        {
            do
            {
                _reloadAgain = false;
                Show(await _service.GetStateAsync());
            }
            while (_reloadAgain);
            Problem = "";
        }
        catch (IOException)
        {
            // The connection ended. After the next one, everything is loaded again.
        }
        catch (ServiceException exception)
        {
            Problem = exception.Message;
        }
        finally
        {
            _reloading = false;
        }
    }

    private void Show(ServiceState state)
    {
        _loading = true;
        var page = Page;
        IsOn = state.On;
        Brightness = state.Brightness;
        Rivals = string.Join(", ", state.Rivals);
        IsRivalsHintOpen = Rivals.Length > 0 && !ClosedHints.Contains(RivalsHint);
        IsWindowsLightingHintOpen = DynamicLighting.IsOn && !ClosedHints.Contains(WindowsLightingHint)
            && state.Devices.Any(device => device.Kind is "keyboard" or "mouse");

        Lighting.Effects.Update(state.Effects, (effect, wanted) => effect.Info == wanted, wanted => new EffectViewModel(wanted), (_, _) => { });
        Lighting.EffectsFolder = state.EffectsFolder;
        Lighting.ShowSensors(state.Sensors);

        Devices.Update(
            [.. state.Devices.OrderBy(device => (uint)Array.IndexOf(KindOrder, device.Kind)).ThenBy(device => device.Name)],
            (device, wanted) => device.Id == wanted.Id,
            wanted => CreateDevice(wanted),
            (device, wanted) => device.Show(wanted, Lighting.Describe));
        _lit.Update([AllLights, .. Devices]);
        AllLights.Refresh();

        _unlit.Update(state.Others,
            (other, wanted) => ((OtherDeviceViewModel)other).Device == wanted,
            wanted => new OtherDeviceViewModel(wanted, _service),
            (_, _) => { });

        Page = FindPage(page);
        IsServiceMissing = false;
        IsConnected = true;
        _loading = false;
        UpdateTarget();
    }

    // A device can move from one group to the other, for example when memory lighting is turned on.
    private PageViewModel FindPage(PageViewModel? page)
    {
        PageViewModel[] pages = [.. _lit, .. _unlit];
        return pages.FirstOrDefault(other => other == page)
            ?? pages.FirstOrDefault(other => other.Id.Length > 0 && other.Id == page?.Id)
            ?? pages.FirstOrDefault(other => other.Kind == page?.Kind) ?? AllLights;
    }

    private DeviceViewModel CreateDevice(DeviceState state)
    {
        var device = new DeviceViewModel(state.Id, state.Kind, _service, Reload);
        device.PropertyChanged += (_, change) =>
        {
            if (change.PropertyName == nameof(DeviceViewModel.SelectedRow) && !_loading) UpdateTarget();
        };
        return device;
    }

    // The panel on the right always changes what is selected in the middle.
    private void UpdateTarget()
    {
        switch (Page)
        {
            case AllLightsViewModel:
                Lighting.SetTarget("All lights", "*", "*", [.. Devices.SelectMany(device => device.Zones)]);
                break;
            case DeviceViewModel { SelectedRow: ZoneViewModel zone } device:
                Lighting.SetTarget(device.Zones.Count == 1 ? device.Name : zone.Name, device.Id, zone.Id, [zone]);
                break;
            case DeviceViewModel device:
                Lighting.SetTarget($"All zones of {device.Name}", device.Id, "*", device.Zones);
                break;
        }
    }

    // On a background thread. If the window is slower than the service, it skips frames.
    private void OnFrameReceived(LiveFrame frame)
    {
        if (Interlocked.Exchange(ref _nextFrame, frame) is not null) return;
        _ui.TryEnqueue(DispatcherQueuePriority.Low, () =>
        {
            if (Interlocked.Exchange(ref _nextFrame, null) is not { } newest) return;
            foreach (var device in Devices)
            {
                if (newest.Colors.TryGetValue(device.Id, out var colors)) device.ShowColors(colors);
            }
            AllLights.ShowColors();
            Lighting.ShowLive(newest);
        });
    }

    partial void OnPageChanged(PageViewModel? value)
    {
        if (!_loading && value is not null) UpdateTarget();
    }

    partial void OnIsOnChanged(bool value) => SendMaster();

    partial void OnBrightnessChanged(double value) => SendMaster();

    private void SendMaster()
    {
        if (!_loading) _service.SetMaster(IsOn, (int)Math.Round(Brightness));
    }
}
