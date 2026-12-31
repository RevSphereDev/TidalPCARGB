using Microsoft.UI;
using Microsoft.UI.Input;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Automation.Peers;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using TidalPCARGB.Client.Services;
using Windows.Foundation;
using Windows.UI;

namespace TidalPCARGB.Client.Controls;

/// <summary>Some neighboring LEDs.</summary>
public sealed record LedRange(int First, int Count);

/// <summary>
/// Draws LEDs where they really are, in the colors they have right now. Where LEDs would become too
/// small to see, one dot stands for several of them.
/// </summary>
public sealed partial class LedPreview : Panel
{
    private const int MaxDotsPerLine = 64;
    private const double MaxStripHeight = 24;
    private const double MaxKeyHeight = 44;
    private const double ReachAroundDot = 8; // So that small dots can be hit too.
    private const double SmallestText = 5.5;

    private static readonly Size Unlimited = new(double.PositiveInfinity, double.PositiveInfinity);
    private static readonly SolidColorBrush DarkText = new(Color.FromArgb(200, 0, 0, 0));
    private static readonly SolidColorBrush LightText = new(Color.FromArgb(200, 255, 255, 255));
    private static readonly SolidColorBrush Outline = new(Color.FromArgb(40, 255, 255, 255));

    private readonly List<Dot> _dots = [];
    private Rect _area; // Around all LEDs, in millimeters
    private Dot? _lastPainted;

    public LedPreview()
    {
        Background = new SolidColorBrush(Colors.Transparent); // Without one, gaps would let the mouse through.
        PointerPressed += OnPointerPressed;
        PointerMoved += OnPointerMoved;
        PointerReleased += (_, e) => ReleasePointerCapture(e.Pointer);
    }

    /// <summary>The user clicked an LED or dragged the mouse over it. Only while <see cref="IsPaintable"/>.</summary>
    public event TypedEventHandler<LedPreview, LedRange>? Painted;

    public IReadOnlyList<LedInfo> Leds
    {
        get;
        set
        {
            if (ReferenceEquals(field, value)) return;
            field = value;
            CreateDots();
        }
    } = [];

    /// <summary>3 bytes (red, green, blue) for every LED. LEDs without a color are dark.</summary>
    public byte[] LedColors
    {
        get;
        set
        {
            field = value;
            foreach (var dot in _dots) ShowColor(dot);
        }
    } = [];

    public bool IsPaintable
    {
        get;
        set
        {
            field = value;
            ProtectedCursor = value ? InputSystemCursor.Create(InputSystemCursorShape.Cross) : null;
            ManipulationMode = value ? ManipulationModes.None : ManipulationModes.System; // Touch paints and does not scroll.
        }
    }

    protected override Size MeasureOverride(Size availableSize)
    {
        var scale = ScaleFor(availableSize);
        foreach (var dot in _dots)
        {
            dot.Shape.Measure(new Size(dot.Place.Width * scale, dot.Place.Height * scale));
            if (dot.Name is null) continue;
            var size = Math.Min(dot.Place.Height * scale * 0.42, 13);
            var room = dot.Place.Width * scale - 4;
            dot.Name.FontSize = 10;
            dot.Name.Measure(Unlimited);
            size = Math.Min(size, 10 * room / dot.Name.ActualWidth);
            dot.Name.FontSize = Math.Max(size, 1);
            dot.Name.Opacity = size >= SmallestText ? 1 : 0;
            dot.Name.Measure(Unlimited);
        }
        return new Size(_area.Width * scale, _area.Height * scale);
    }

    protected override Size ArrangeOverride(Size finalSize)
    {
        var scale = ScaleFor(finalSize);
        var left = (finalSize.Width - _area.Width * scale) / 2;
        var top = (finalSize.Height - _area.Height * scale) / 2;
        foreach (var dot in _dots)
        {
            dot.Bounds = new Rect(left + (dot.Place.X - _area.X) * scale, top + (dot.Place.Y - _area.Y) * scale,
                dot.Place.Width * scale, dot.Place.Height * scale);
            dot.Shape.CornerRadius = new CornerRadius(Math.Min(4, dot.Bounds.Height * 0.3));
            dot.Shape.Arrange(dot.Bounds);
            if (dot.Name is not { } name) continue;
            name.Arrange(new Rect(dot.Bounds.X + (dot.Bounds.Width - name.DesiredSize.Width) / 2,
                dot.Bounds.Y + (dot.Bounds.Height - name.DesiredSize.Height) / 2,
                name.DesiredSize.Width, name.DesiredSize.Height));
        }
        return finalSize;
    }

    private double ScaleFor(Size size)
    {
        if (_dots.Count == 0) return 0;
        // Without a limit, a wide window would show huge LEDs.
        var smallest = _dots.Min(dot => dot.Place.Height);
        var isStrip = _area.Height < 1.5 * smallest;
        var scale = Math.Min(size.Width / _area.Width, (isStrip ? MaxStripHeight : MaxKeyHeight) / smallest);
        return Math.Min(scale, size.Height / _area.Height);
    }

    private void CreateDots()
    {
        _dots.Clear();
        Children.Clear();
        _area = Rect.Empty;
        foreach (var led in Leds) _area.Union(PlaceOf(led));

        for (var i = 0; i < Leds.Count; i++)
        {
            var place = PlaceOf(Leds[i]);
            if (_dots.LastOrDefault() is { } last && last.Place.Y == place.Y
                && place.Right > last.Place.X && place.Right - last.Place.X < _area.Width / MaxDotsPerLine)
            {
                last.Place.Union(place);
                last.Count++;
                continue;
            }
            _dots.Add(new Dot { First = i, Count = 1, Place = place, Name = CreateName(Leds[i].Name) });
        }

        foreach (var dot in _dots)
        {
            Children.Add(dot.Shape);
            if (dot.Name is not null) Children.Add(dot.Name);
            ShowColor(dot);
        }
        InvalidateMeasure();
    }

    private static Rect PlaceOf(LedInfo led) => new(led.X - led.Width / 2, led.Y - led.Height / 2, led.Width, led.Height);

    private static TextBlock? CreateName(string? name)
    {
        if (string.IsNullOrEmpty(name)) return null;
        // Two keys can have the same label. Their place in the drawing tells which one it is.
        foreach (var prefix in (string[])["Num ", "Right "])
        {
            if (name.StartsWith(prefix, StringComparison.Ordinal)) name = name[prefix.Length..];
        }
        var text = new TextBlock { Text = name, IsHitTestVisible = false, IsTextScaleFactorEnabled = false };
        AutomationProperties.SetAccessibilityView(text, AccessibilityView.Raw); // Only a picture.
        return text;
    }

    private void ShowColor(Dot dot)
    {
        var at = 3 * (dot.First + dot.Count / 2);
        var color = at + 2 < LedColors.Length
            ? Color.FromArgb(255, LedColors[at], LedColors[at + 1], LedColors[at + 2])
            : Colors.Black;
        if (dot.Fill.Color != color) dot.Fill.Color = color;

        if (dot.Name is null) return;
        var text = 0.3 * color.R + 0.59 * color.G + 0.11 * color.B > 130 ? DarkText : LightText;
        if (dot.Name.Foreground != text) dot.Name.Foreground = text;
    }

    private void OnPointerPressed(object sender, PointerRoutedEventArgs e)
    {
        var point = e.GetCurrentPoint(this);
        if (!IsPaintable || !point.Properties.IsLeftButtonPressed || !CapturePointer(e.Pointer)) return;
        _lastPainted = null;
        PaintAt(point.Position);
        e.Handled = true;
    }

    private void OnPointerMoved(object sender, PointerRoutedEventArgs e)
    {
        if (!IsPaintable || PointerCaptures is not { Count: > 0 }) return;
        // Also the points in between, so that a fast movement leaves no gaps.
        foreach (var point in e.GetIntermediatePoints(this).Reverse()) PaintAt(point.Position);
        e.Handled = true;
    }

    private void PaintAt(Point point)
    {
        var dot = _dots.MinBy(dot => DistanceTo(dot.Bounds, point));
        if (dot is null || dot == _lastPainted || DistanceTo(dot.Bounds, point) > ReachAroundDot) return;
        _lastPainted = dot;
        Painted?.Invoke(this, new LedRange(dot.First, dot.Count));
    }

    private static double DistanceTo(Rect rect, Point point) => Math.Max(
        Math.Max(rect.Left - point.X, point.X - rect.Right),
        Math.Max(rect.Top - point.Y, point.Y - rect.Bottom));

    private sealed class Dot
    {
        public Dot() => Shape = new Border { Background = Fill, BorderBrush = Outline, BorderThickness = new Thickness(1) };

        public required int First { get; init; }
        public required int Count { get; set; }
        public Rect Place; // In millimeters
        public Rect Bounds; // On the screen
        public SolidColorBrush Fill { get; } = new(Colors.Black);
        public Border Shape { get; }
        public TextBlock? Name { get; init; }
    }
}
