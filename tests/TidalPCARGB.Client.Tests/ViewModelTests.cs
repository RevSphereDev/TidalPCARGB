using System.Collections.ObjectModel;
using TidalPCARGB.Client.Services;
using TidalPCARGB.Client.ViewModels;
using Windows.UI;

namespace TidalPCARGB.Client.Tests;

[TestClass]
public sealed class ViewModelTests
{
    private static readonly EffectInfo[] Effects =
    [
        new("tide", "Tide", 2, true, true, false), new("static", "Static", 1, false, false, false),
        new("custom", "Custom colors", 0, false, false, false), new("pulse", "Music pulse", 2, false, false, true),
    ];

    private static readonly SensorInfo[] Sensors = [new("cpu", "CPU", 40, 80, ""), new("ssd", "SSD", 35, 70, "It is asleep.")];

    private readonly ServiceClient _service = new("TidalPCARGB-Test-none"); // Never connected: changes go nowhere.

    private static LedInfo[] Leds(int count) => [.. Enumerable.Range(0, count).Select(i => new LedInfo(null, 10 * i + 5, 5, 8, 8))];

    private static ZoneState Zone(string id, string effect, int leds = 3, int speed = 40, string? custom = null, int maxLeds = 0,
        string follow = "") =>
        new(id, id, maxLeds, Leds(leds), new LightState(effect, ["#FF0000", "#00FF00"], speed, 100, false, custom,
            follow, ["#000001", "#000002", "#000003"], 45, 75));

    private DeviceViewModel Device(params ZoneState[] zones)
    {
        var device = new DeviceViewModel("board", "motherboard", _service, () => { });
        device.Show(new DeviceState("board", "Board", "", "motherboard", "", "", true, true, false, 1, "", zones), light => light.Effect);
        return device;
    }

    private LightingViewModel Lighting(DeviceViewModel device)
    {
        var lighting = new LightingViewModel(_service);
        foreach (var effect in Effects) lighting.Effects.Add(new EffectViewModel(effect));
        lighting.ShowSensors(Sensors);
        lighting.SetTarget("Board", device.Id, "*", device.Zones);
        return lighting;
    }

    [TestMethod]
    public void ChangesOnlyWhatTheUserChanged()
    {
        var device = Device(Zone("a", "tide", speed: 10), Zone("b", "tide", speed: 90));
        var lighting = Lighting(device);
        Assert.IsTrue(lighting.IsMixed);

        lighting.Brightness = 55;
        CollectionAssert.AreEqual(new[] { 55, 55 }, device.Zones.Select(zone => zone.Light.Brightness).ToArray());
        CollectionAssert.AreEqual(new[] { 10, 90 }, device.Zones.Select(zone => zone.Light.Speed).ToArray());

        lighting.Speed = 20;
        Assert.IsFalse(lighting.IsMixed);
    }

    [TestMethod]
    public void ShowsNoEffectWhileZonesHaveDifferentOnes()
    {
        var device = Device(Zone("a", "tide"), Zone("b", "static"));
        var lighting = Lighting(device);
        Assert.IsNull(lighting.SelectedEffect);
        Assert.IsFalse(lighting.HasSpeed);

        lighting.SelectedEffect = lighting.Effects[1];
        Assert.AreEqual("static", device.Zones[0].Light.Effect);
        Assert.HasCount(1, lighting.Colors);

        lighting.SelectedEffect = null; // Ctrl+click in the list
        Assert.AreEqual("Static", lighting.SelectedEffect?.Name);
        Assert.AreEqual("static", device.Zones[0].Light.Effect);
    }

    [TestMethod]
    public void KeepsColorsThatTheEffectDoesNotUse()
    {
        var device = Device(Zone("a", "static"));
        var lighting = Lighting(device);
        lighting.SetColor(lighting.Colors[0], Color.FromArgb(255, 1, 2, 3));

        CollectionAssert.AreEqual(new[] { "#010203", "#00FF00" }, device.Zones[0].Light.Colors.ToArray());
    }

    [TestMethod]
    public void ExplainsAnEffectThatDoesNotRun()
    {
        const string Preview = "FF0000FF0000FF0000FF0000FF0000FF0000FF0000FF0001";
        var good = new EffectViewModel(new("script:good", "Good", 1, true, false, false, "Somebody", Preview));
        var bad = new EffectViewModel(new("script:bad", "Bad", 0, true, false, false, "Somebody", "", "Too slow."));
        Assert.AreEqual(1, good.SampleColors[23]);
        Assert.AreEqual("Good by Somebody", good.Hint);
        Assert.HasCount(24, bad.SampleColors);

        var device = Device(Zone("a", "script:good"));
        var lighting = Lighting(device);
        Assert.AreEqual("Missing effect", lighting.Describe(device.Zones[0].Light));
        Assert.Contains("\"good\" is not on this PC any more", lighting.EffectProblem);

        lighting.Effects.Add(good);
        lighting.Effects.Add(bad);
        lighting.Refresh();
        Assert.IsFalse(lighting.HasEffectProblem);
        Assert.HasCount(1, lighting.Colors);

        lighting.SelectedEffect = bad;
        Assert.AreEqual("script:bad", device.Zones[0].Light.Effect);
        Assert.Contains("Too slow.", lighting.EffectProblem);

        lighting.SelectedEffect = lighting.Effects[0];
        Assert.IsFalse(lighting.HasEffectProblem);
    }

    private static LiveFrame Live(double? loudness = null, params (string Id, double Value)[] temperatures) =>
        new(new Dictionary<string, byte[][]>(), temperatures.ToDictionary(sensor => sensor.Id, sensor => sensor.Value), loudness);

    [TestMethod]
    public void FollowsATemperature()
    {
        var device = Device(Zone("a", "tide"), Zone("b", "tide"));
        var lighting = Lighting(device);
        CollectionAssert.AreEqual(new[] { "My own colors", "CPU temperature", "SSD temperature", "Music" },
            lighting.Sources.Select(source => source.Name).ToArray());
        Assert.AreEqual("My own colors", lighting.SelectedSource?.Name);
        Assert.IsTrue(lighting.HasOwnColors);

        lighting.SelectedSource = lighting.Sources[1];
        foreach (var zone in device.Zones)
        {
            Assert.AreEqual(("cpu", 40, 80), (zone.Light.Follow, zone.Light.CoolAt, zone.Light.HotAt)); // What suits a CPU
            Assert.AreEqual("Tide by CPU temperature, 3 LEDs", zone.Summary);
        }
        Assert.IsTrue(lighting.HasScale && lighting.IsTemperature);
        Assert.AreEqual((40.0, 80.0), (lighting.CoolAt, lighting.HotAt));
        CollectionAssert.AreEqual(new[] { "Cool", "Warm", "Hot" }, lighting.Scale.Select(slot => slot.Name).ToArray());

        lighting.SetColor(lighting.Scale[1], Color.FromArgb(255, 0xAB, 0xCD, 0xEF));
        CollectionAssert.AreEqual(new[] { "#000001", "#ABCDEF", "#000003" }, device.Zones[1].Light.Scale.ToArray());
        CollectionAssert.AreEqual(new[] { "#FF0000", "#00FF00" }, device.Zones[1].Light.Colors.ToArray()); // Kept for later

        lighting.SelectedSource = null; // The box does this while its list changes.
        Assert.AreEqual("cpu", device.Zones[0].Light.Follow);
        lighting.Refresh();
        lighting.SelectedSource = lighting.Sources[0];
        Assert.AreEqual("", device.Zones[0].Light.Follow);
        Assert.AreEqual("Tide, 3 LEDs", device.Zones[0].Summary);
    }

    [TestMethod]
    public void KeepsHotAboveCool()
    {
        var device = Device(Zone("a", "static", follow: "cpu"));
        var lighting = Lighting(device);
        Assert.AreEqual((45.0, 75.0), (lighting.CoolAt, lighting.HotAt));

        lighting.CoolAt = 90;
        Assert.AreEqual((90, 91), (device.Zones[0].Light.CoolAt, device.Zones[0].Light.HotAt));
        Assert.AreEqual(91.0, lighting.HotAt);
        lighting.HotAt = 50;
        Assert.AreEqual((49, 50), (device.Zones[0].Light.CoolAt, device.Zones[0].Light.HotAt));

        lighting.HotAt = double.NaN; // Emptied by the user
        Assert.AreEqual(50.0, lighting.HotAt);
        lighting.CoolAt = double.NaN;
        Assert.AreEqual(49.0, lighting.CoolAt);
        Assert.AreEqual((49, 50), (device.Zones[0].Light.CoolAt, device.Zones[0].Light.HotAt));
    }

    [TestMethod]
    public void TellsWhatIsMeasured()
    {
        var device = Device(Zone("a", "static", follow: "cpu"), Zone("b", "pulse"), Zone("c", "static", follow: "ssd"));
        var lighting = Lighting(device);
        ZoneViewModel zone = device.Zones[0];
        lighting.SetTarget("a", "board", "a", [zone]);
        lighting.ShowLive(Live(null, ("cpu", 51.6)));
        Assert.AreEqual("Now 52 \u00B0C", lighting.Status);
        lighting.ShowLive(Live());
        Assert.IsFalse(lighting.HasStatus);

        lighting.SetTarget("b", "board", "b", [device.Zones[1]]);
        for (var i = 0; i < 30; i++) lighting.ShowLive(Live(0));
        Assert.IsFalse(lighting.HasStatus); // A short pause is part of the music.
        for (var i = 0; i < 30; i++) lighting.ShowLive(Live(0));
        Assert.AreEqual("Nothing is playing right now.", lighting.Status);
        lighting.ShowLive(Live(0.1));
        Assert.IsFalse(lighting.HasStatus);

        lighting.SetTarget("c", "board", "c", [device.Zones[2]]);
        Assert.AreEqual("It is asleep.", lighting.SourceProblem);
    }

    [TestMethod]
    public void TellsWhenTheScreenCannotBeRead()
    {
        var device = Device(Zone("a", "screen"));
        var lighting = Lighting(device);
        lighting.Effects.Add(new EffectViewModel(new("screen", "Screen colors", 0, false, true, false, Screen: true)));
        lighting.Refresh();
        lighting.ShowLive(Live() with { Screen = false });
        Assert.Contains("only the average colors", lighting.Status); // It has just started.
        for (var i = 0; i < 50; i++) lighting.ShowLive(Live() with { Screen = false });
        Assert.AreEqual("The screen cannot be read right now.", lighting.Status);
        lighting.ShowLive(Live() with { Screen = true });
        Assert.Contains("only the average colors", lighting.Status);

        lighting.SelectedEffect = lighting.Effects[0];
        lighting.ShowLive(Live());
        Assert.IsFalse(lighting.HasStatus);
    }

    [TestMethod]
    public void KnowsWhenOnlyTheScaleDiffers()
    {
        var device = Device(Zone("a", "static", follow: "cpu"), Zone("b", "static", follow: "sound"));
        var lighting = Lighting(device);
        Assert.IsTrue(lighting.IsMixed);
        lighting.SelectedSource = ColorSource.Music;
        Assert.IsFalse(lighting.IsMixed);
        CollectionAssert.AreEqual(new[] { "Quiet", "Medium", "Loud" }, lighting.Scale.Select(slot => slot.Name).ToArray());
        Assert.AreEqual("Static by music, 3 LEDs", device.Zones[0].Summary);
    }

    [TestMethod]
    public void KeepsAFollowedSensorThatIsGone()
    {
        var device = Device(Zone("a", "static", follow: "old-ssd"));
        var lighting = Lighting(device);
        Assert.AreEqual("Missing sensor", lighting.SelectedSource?.Name);
        Assert.AreEqual("Static by a missing sensor", lighting.Describe(device.Zones[0].Light));
        Assert.IsTrue(lighting.HasSourceProblem);
        Assert.HasCount(5, lighting.Sources);

        lighting.ShowSensors([.. Sensors, new("old-ssd", "Old SSD", 30, 60, "")]);
        lighting.Refresh();
        Assert.AreEqual("Old SSD temperature", lighting.SelectedSource?.Name);
        Assert.HasCount(5, lighting.Sources);
    }

    [TestMethod]
    public void PaintsOnlyTheClickedLeds()
    {
        var device = Device(Zone("a", "custom", leds: 4, custom: "111111222222")); // Two LEDs were added later.
        var lighting = Lighting(device);
        lighting.SetColor(lighting.Paint, Color.FromArgb(255, 0xAB, 0xCD, 0xEF));
        device.Zones[0].Paint(1, 2);
        Assert.AreEqual("111111ABCDEFABCDEF000000", device.Zones[0].Light.Custom);

        device.Zones[0].Paint(3, 5); // More than there are
        Assert.AreEqual("111111ABCDEFABCDEFABCDEF", device.Zones[0].Light.Custom);

        lighting.SelectedEffect = lighting.Effects[0];
        device.Zones[0].Paint(0, 1); // Not in this effect
        Assert.AreEqual("111111ABCDEFABCDEFABCDEF", device.Zones[0].Light.Custom);
    }

    [TestMethod]
    public void StartsPaintingWithTheOldColor()
    {
        var device = Device(Zone("a", "static", leds: 2), Zone("b", "static", leds: 1, custom: "123456"));
        var lighting = Lighting(device);
        lighting.SelectedEffect = lighting.Effects[2];

        Assert.AreEqual("FF0000FF0000", device.Zones[0].Light.Custom);
        Assert.AreEqual("123456", device.Zones[1].Light.Custom); // Painted before
    }

    [TestMethod]
    public void KeepsTheSelectionWhenTheStateIsLoadedAgain()
    {
        var device = Device(Zone("a", "tide"), Zone("b", "tide"));
        Assert.IsInstanceOfType<AllZonesRow>(device.SelectedRow);
        var zone = device.Zones[1];
        device.SelectedRow = zone;
        device.Show(new DeviceState("board", "Board", "", "motherboard", "", "", true, true, false, 1, "", [Zone("a", "static"), Zone("b", "static")]),
            light => light.Effect);

        Assert.AreSame(zone, device.SelectedRow);
        Assert.AreEqual("static", zone.Light.Effect);
        Assert.HasCount(3, device.Rows);
    }

    [TestMethod]
    public void DrawsEveryLedOfADevice()
    {
        var device = Device(Zone("a", "tide", leds: 30, maxLeds: 100), Zone("b", "tide", leds: 1), Zone("c", "tide", leds: 1));
        Assert.HasCount(32, device.Drawing); // In the same order as the live colors
        Assert.IsTrue(device.Drawing.All(led => led.X - led.Width / 2 >= -0.01 && led.X + led.Width / 2 <= Drawings.Width + 0.01));
        Assert.AreEqual(device.Drawing[30].Y, device.Drawing[31].Y);
        Assert.AreNotEqual(device.Drawing[0].Y, device.Drawing[30].Y);
    }

    [TestMethod]
    public void UpdatesListsInPlace()
    {
        var a = "a";
        var c = "c";
        var items = new ObservableCollection<string>([a, "b", c]);
        items.Update<string>([a, c, "d"]);

        CollectionAssert.AreEqual(new[] { "a", "c", "d" }, items);
        Assert.AreSame(c, items[1]);
        items.Update<string>([]);
        Assert.IsEmpty(items);
    }

    [TestMethod]
    [DataRow("#0A64FF", "0A64FF")]
    [DataRow("0A64FF", "0A64FF")]
    [DataRow("#XYZ", "000000")]
    [DataRow("", "000000")]
    public void ReadsColors(string text, string digits) => Assert.AreEqual(digits, ColorText.Digits(ColorText.Parse(text)));

    [TestMethod]
    public void SaysHowWellADeviceWasTested()
    {
        var device = Device(Zone("a", "tide"));
        string Trust(bool confirmed, int users, string problem = "")
        {
            device.Show(new DeviceState("board", "Board", "", "motherboard", "", "", true, true, confirmed, users, problem, []),
                light => light.Effect);
            return device.Trust;
        }
        Assert.AreEqual("Experimental. Nobody has confirmed it yet", Trust(false, 0));
        Assert.AreEqual("Experimental. Works for 1 user", Trust(false, 1));
        Assert.AreEqual("Experimental. Works for 2 users", Trust(false, 2));
        Assert.AreEqual("Confirmed by 3 users", Trust(true, 3));
        Assert.AreEqual("Experimental. A user reported a problem: Dark", Trust(false, 9, "Dark"));
    }

    [TestMethod]
    public void LightTestAsksForColorsMovementAndEveryZone()
    {
        var test = Device(Zone("a", "tide"), Zone("b", "tide")).CreateLightTest();
        Assert.AreEqual("Are all lights of this device red?", test.Question);
        Assert.AreEqual("Step 1 of 7", test.Progress);
        Assert.IsFalse(test.CanBeEmpty);
        Assert.AreEqual("", test.Report);
        for (var i = 0; i < 5; i++) test.Yes();
        Assert.AreEqual("Does only \"a\" blink?", test.Question);
        Assert.IsTrue(test.CanBeEmpty);
        test.Yes();
        test.Empty();

        Assert.IsTrue(test.IsDone);
        Assert.IsTrue(test.IsAllRight);
        StringAssert.Contains(test.Report, "- Hardware ID: board\n");
        StringAssert.Contains(test.Report, "- Result: Everything works\n");
        StringAssert.Contains(test.Report, "| Moving colors | Yes |\n| Zone \"a\" | Yes |\n| Zone \"b\" | Nothing connected |\n");
        test.No(); // Too late
        Assert.IsTrue(test.IsAllRight);
    }

    [TestMethod]
    public void LightTestWithOneNoIsNotAllRight()
    {
        var test = Device(Zone("a", "tide")).CreateLightTest();
        test.No();
        for (var i = 0; i < 4; i++) test.Yes(); // A single zone does not have to blink.
        Assert.IsTrue(test.IsDone);
        Assert.IsFalse(test.IsAllRight);
        StringAssert.Contains(test.Report, "- Result: Something is wrong\n");
        StringAssert.Contains(test.Report, "| Red | No |\n");
    }

    [TestMethod]
    public void OpensAnIssueWithTheWholeResult()
    {
        Assert.IsNull(GitHub.NewLightTest("", "a", "b"));
        Assert.AreEqual("https://github.com/me/app/issues/new?template=light-test.yml&title=A%20%26%20B&result=1%0A%7C%23",
            GitHub.NewLightTest("me/app", "A & B", "1\n|#")!.AbsoluteUri);
    }
}
