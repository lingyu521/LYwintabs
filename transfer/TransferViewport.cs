namespace LYwintabs.Transfer;

// Give the nested auto-sized rows their minimum drawing area even when the
// monitor cannot fit the whole window at the selected display scale.
internal sealed class TransferViewport : Panel
{
    private readonly Size logicalMinimum;

    public TransferViewport(Control content, Size logicalMinimum)
    {
        this.logicalMinimum = logicalMinimum;
        Dock = DockStyle.Fill;
        AutoScroll = true;
        Margin = Padding.Empty;
        content.Dock = DockStyle.Fill;
        AutoScrollMinSize = LogicalToDeviceUnits(logicalMinimum);
        Controls.Add(content);
    }

    protected override void OnHandleCreated(EventArgs e)
    {
        base.OnHandleCreated(e);
        AutoScrollMinSize = LogicalToDeviceUnits(logicalMinimum);
    }

    protected override void OnDpiChangedAfterParent(EventArgs e)
    {
        base.OnDpiChangedAfterParent(e);
        AutoScrollMinSize = LogicalToDeviceUnits(logicalMinimum);
        AutoScrollPosition = Point.Empty;
    }

    internal static void FitWindow(Form window, Rectangle workArea, Size minimum, bool alignBottomRight = false)
    {
        if (window.WindowState != FormWindowState.Normal) return;
        window.MinimumSize = new Size(Math.Min(minimum.Width, workArea.Width), Math.Min(minimum.Height, workArea.Height));
        int width = Math.Min(window.Width, workArea.Width);
        int height = Math.Min(window.Height, workArea.Height);
        int inset = window.LogicalToDeviceUnits(16);
        int x = alignBottomRight ? workArea.Right - width - inset : window.Left;
        int y = alignBottomRight ? workArea.Bottom - height - inset : window.Top;
        window.Bounds = new Rectangle(Math.Clamp(x, workArea.Left, workArea.Right - width),
            Math.Clamp(y, workArea.Top, workArea.Bottom - height), width, height);
    }
}
