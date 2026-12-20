using System.IO;
using System.IO.Pipes;
using System.Diagnostics;
using System.Threading;
using System.Threading.Channels;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using Windows.UI.Notifications;
using Windows.UI.Notifications.Management;

namespace LiteDock.NoticeCompanion;

internal sealed class Program : Application
{
    [STAThread]
    public static void Main() => new Program().Run();

    private readonly TextBlock status = new() { TextWrapping = TextWrapping.Wrap };
    private readonly CheckBox details = new() { Content = "Show title and message text", Margin = new Thickness(0, 12, 0, 16) };
    private readonly CheckBox browsers = new() { Content = "Browser notifications", IsChecked = true, Margin = new Thickness(0, 0, 0, 8) };
    private readonly CheckBox mail = new() { Content = "Email app notifications", IsChecked = true, Margin = new Thickness(0, 0, 0, 8) };
    private readonly CheckBox otherApps = new() { Content = "Other Windows app banners (including Claude)", IsChecked = true };
    private readonly Button enable = new() { Content = "Enable with Windows permission", Padding = new Thickness(12, 6, 12, 6) };
    private readonly Channel<bool> centerChanged = Channel.CreateBounded<bool>(new BoundedChannelOptions(1) {
        FullMode = BoundedChannelFullMode.DropOldest, SingleReader = true, SingleWriter = true
    });
    private readonly CancellationTokenSource centerStop = new();
    private readonly DispatcherTimer permissionWatch = new() { Interval = TimeSpan.FromSeconds(5) };
    private byte[] centerState = EmptyCenter();
    private UserNotificationListener? listener;
    private bool connected, syncing, refreshPending;
    private bool quitting;
    private int connection;
    private long lastSync;

    protected override void OnStartup(StartupEventArgs e)
    {
        base.OnStartup(e);
        ShutdownMode = ShutdownMode.OnMainWindowClose;
        MainWindow = new Window {
            Title = "Dock Notifications", Width = 450, Height = 355, MinHeight = 305, MinWidth = 385,
            WindowStartupLocation = WindowStartupLocation.CenterScreen
        };
        var box = new StackPanel { Margin = new Thickness(22) };
        box.Children.Add(new TextBlock { Text = "Notifications", FontSize = 22, FontWeight = FontWeights.SemiBold });
        box.Children.Add(new TextBlock {
            Text = "LiteDock draws the banners and keeps your Windows history unchanged. Choose which apps can show a Dock banner.",
            TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 8, 0, 16)
        });
        box.Children.Add(browsers);
        box.Children.Add(mail);
        box.Children.Add(otherApps);
        box.Children.Add(details);
        box.Children.Add(enable);
        status.Margin = new Thickness(0, 10, 0, 0);
        status.Text = "Off. Minimize this window to leave the listener running, or close it to stop.";
        box.Children.Add(status);
        enable.Click += async (_, _) => { if (connected) Stop(); else await Start(); };
        MainWindow.Content = new ScrollViewer { Content = box, VerticalScrollBarVisibility = ScrollBarVisibility.Auto };
        MainWindow.Closed += (_, _) => { quitting = true; Stop(); centerStop.Cancel(); };
        foreach (var filter in new[] { details, browsers, mail, otherApps })
        {
            filter.Checked += (_, _) => _ = Pull();
            filter.Unchecked += (_, _) => _ = Pull();
        }
        permissionWatch.Tick += (_, _) => {
            try
            {
                if (listener?.GetAccessStatus() != UserNotificationListenerAccessStatus.Allowed)
                    Stop("Notification access was removed in Windows settings.");
                else if (Environment.TickCount64 - lastSync >= 30000) _ = Pull();
            }
            catch (UnauthorizedAccessException) { Stop("Windows no longer allows notification access."); }
            catch (System.Runtime.InteropServices.COMException) { Stop("Windows notification access was interrupted."); }
        };
        _ = PublishCenter(centerStop.Token);
        MainWindow.Show();
    }

    private async Task Start()
    {
        enable.IsEnabled = false;
        try
        {
            listener = UserNotificationListener.Current;
            var access = await listener.RequestAccessAsync();
            if (quitting) return;
            if (access != UserNotificationListenerAccessStatus.Allowed)
            {
                Stop("Access wasn’t granted. You can change it in Windows notification access settings.");
                return;
            }
            listener.NotificationChanged += OnChanged;
            connection++;
            connected = true;
            lastSync = Environment.TickCount64;
            permissionWatch.Start();
            enable.Content = "Stop listening";
            status.Text = "Listening locally. Windows notifications remain enabled and unchanged.";
            await Pull();
        }
        catch (InvalidOperationException) { Stop("This build needs an installed MSIX companion with notification access."); }
        catch (UnauthorizedAccessException) { Stop("Windows did not grant notification access."); }
        catch (System.Runtime.InteropServices.COMException)
        { Stop("Windows notification access is unavailable. Check package installation and notification settings."); }
        finally { if (!quitting) enable.IsEnabled = true; }
    }

    private void OnChanged(UserNotificationListener sender, UserNotificationChangedEventArgs args)
    {
        if (!Dispatcher.HasShutdownStarted) _ = Dispatcher.InvokeAsync(Pull);
    }

    private async Task Pull()
    {
        if (!connected || listener is null || quitting) return;
        if (syncing) { refreshPending = true; return; }
        syncing = true;
        UserNotificationListener source = listener;
        int current = connection;
        try
        {
            do
            {
                refreshPending = false;
                if (source.GetAccessStatus() != UserNotificationListenerAccessStatus.Allowed)
                {
                    Stop("Notification access was removed in Windows settings.");
                    return;
                }
                var list = await source.GetNotificationsAsync(NotificationKinds.Toast);
                if (!connected || quitting || current != connection) return;
                lastSync = Environment.TickCount64;
                UpdateCenter(EncodeCenter(list));

            }
            while (refreshPending);
        }
        catch (UnauthorizedAccessException)
        { if (current == connection) Stop("Notification access was removed in Windows settings."); }
        catch (System.Runtime.InteropServices.COMException)
        { if (current == connection) Stop("Windows notification access was interrupted."); }
        finally {
            syncing = false;
            if (connected && refreshPending) _ = Dispatcher.InvokeAsync(Pull);
        }
    }

    private (string Title, string Body) MessageText(UserNotification item)
    {
        string title = "New notification", body = "";
        if (details.IsChecked is true)
        {
            var lines = item.Notification.Visual.GetBinding(KnownNotificationBindings.ToastGeneric)?.GetTextElements();
            if (lines is not null && lines.Count > 0) title = Clip(lines[0].Text, 90);
            if (lines is not null && lines.Count > 1) body = Clip(lines[1].Text, 180);
        }
        return (title, body);
    }

    private const uint CenterWireVersion = 0x4c444e02;

    private static byte[] EmptyCenter()
    {
        using var data = new MemoryStream(12);
        using var writer = new BinaryWriter(data);
        writer.Write(CenterWireVersion);
        writer.Write(0u);
        writer.Write(0u);
        return data.ToArray();
    }

    private byte[] EncodeCenter(IReadOnlyList<UserNotification> items)
    {
        const int max = 128;
        using var data = new MemoryStream(12 + Math.Min(max, items.Count) * 712);
        using var writer = new BinaryWriter(data);
        writer.Write(CenterWireVersion);
        writer.Write(1u);
        writer.Write(0u);
        uint count = 0;
        foreach (var item in items.OrderByDescending(n => n.CreationTime).ThenByDescending(n => n.Id))
        {
            try
            {
                string source = item.AppInfo.DisplayInfo.DisplayName;
                var (title, body) = MessageText(item);
                writer.Write(item.Id);
                WriteCenterField(writer, Clip(source, 63), 64);
                WriteCenterField(writer, title, 96);
                WriteCenterField(writer, body, 192);
                writer.Write(Allowed(source) ? 1u : 0u);
                if (++count == max) break;
            }
            catch (System.Runtime.InteropServices.COMException) { }
        }
        data.Position = 8;
        writer.Write(count);
        return data.ToArray();
    }

    private static void WriteCenterField(BinaryWriter writer, string text, int width)
    {
        int size = Math.Min(width - 1, text.Length);
        if (size > 0 && char.IsHighSurrogate(text[size - 1])) size--;
        for (int i = 0; i < width; i++) writer.Write(i < size ? (ushort)text[i] : (ushort)0);
    }

    private void UpdateCenter(byte[] bytes)
    {
        if (bytes.AsSpan().SequenceEqual(Volatile.Read(ref centerState))) return;
        Volatile.Write(ref centerState, bytes);
        centerChanged.Writer.TryWrite(true);
    }

    private async Task PublishCenter(CancellationToken ct)
    {
        using var process = Process.GetCurrentProcess();
        string name = $"LiteDock.NotificationCenter.{process.SessionId}";
        while (!ct.IsCancellationRequested)
        {
            try
            {
                using var pipe = new NamedPipeServerStream(name, PipeDirection.Out, 1, PipeTransmissionMode.Byte,
                    PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
                await pipe.WaitForConnectionAsync(ct).ConfigureAwait(false);
                byte[]? sent = null;
                do
                {
                    byte[] next = Volatile.Read(ref centerState);
                    if (!ReferenceEquals(next, sent))
                    {
                        await pipe.WriteAsync(next.AsMemory(), ct).ConfigureAwait(false);
                        sent = next;
                    }
                }
                while (await centerChanged.Reader.ReadAsync(ct).ConfigureAwait(false));
            }
            catch (OperationCanceledException) when (ct.IsCancellationRequested) { break; }
            catch (IOException) when (!ct.IsCancellationRequested)
            {
                try { await Task.Delay(500, ct).ConfigureAwait(false); }
                catch (OperationCanceledException) { break; }
            }
            catch (UnauthorizedAccessException) { break; }
        }
    }

    private bool Allowed(string name)
    {
        string[] web = ["Chrome", "Microsoft Edge", "Firefox", "Brave", "Vivaldi", "Opera", "Waterfox"];
        string[] email = ["Outlook", "Thunderbird", "Mail and Calendar", "Windows Mail", "eM Client"];
        if (string.IsNullOrWhiteSpace(name)) return false;
        if (web.Any(n => name.Contains(n, StringComparison.OrdinalIgnoreCase))) return browsers.IsChecked == true;
        if (email.Any(n => name.Contains(n, StringComparison.OrdinalIgnoreCase))) return mail.IsChecked == true;
        return otherApps.IsChecked == true;
    }

    private static string Clip(string? text, int max)
    {
        text = (text ?? "").Replace('\r', ' ').Replace('\n', ' ').Replace('\t', ' ').Trim();
        return text.Length > max ? string.Concat(text.AsSpan(0, max - 1), "…") : text;
    }

    private void Stop(string message = "Off. Windows keeps all original notifications.")
    {
        connected = false;
        permissionWatch.Stop();
        connection++;
        refreshPending = false;
        if (listener is not null) listener.NotificationChanged -= OnChanged;
        listener = null;
        UpdateCenter(EmptyCenter());
        status.Text = message;
        enable.Content = "Enable with Windows permission";
    }
}
