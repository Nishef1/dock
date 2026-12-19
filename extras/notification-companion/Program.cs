using System.Media;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Effects;
using System.Windows.Threading;
using Windows.UI.Notifications;
using Windows.UI.Notifications.Management;

namespace LiteDock.NoticeCompanion;

internal sealed class Program : Application
{
    [STAThread]
    public static void Main() => new Program().Run();

    private readonly TextBlock status = new() { TextWrapping = TextWrapping.Wrap };
    private readonly CheckBox sound = new() { Content = "Play Dock chime", Margin = new Thickness(0, 8, 0, 0) };
    private readonly CheckBox details = new() { Content = "Show title and message text", Margin = new Thickness(0, 12, 0, 16) };
    private readonly CheckBox browsers = new() { Content = "Browser notifications", IsChecked = true, Margin = new Thickness(0, 0, 0, 8) };
    private readonly CheckBox mail = new() { Content = "Email app notifications", IsChecked = true, Margin = new Thickness(0, 0, 0, 8) };
    private readonly CheckBox otherApps = new() { Content = "Other Windows app notifications (including Claude)" };
    private readonly Button enable = new() { Content = "Enable with Windows permission", Padding = new Thickness(12, 6, 12, 6) };
    private readonly HashSet<uint> seen = [];
    private readonly Queue<(string App, string Title, string Body)> pending = new();
    private UserNotificationListener? listener;
    private bool connected, syncing, refreshPending;
    private bool quitting;
    private Window? banner;
    private DispatcherTimer? timer;
    private SoundPlayer? chime;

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
            Text = "Mirror new Windows app notifications in local banners. Windows keeps the original notifications.",
            TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 8, 0, 16)
        });
        box.Children.Add(browsers);
        box.Children.Add(mail);
        box.Children.Add(otherApps);
        box.Children.Add(sound);
        box.Children.Add(details);
        box.Children.Add(enable);
        status.Margin = new Thickness(0, 10, 0, 0);
        status.Text = "Off. Minimize this window to leave the listener running, or close it to stop.";
        box.Children.Add(status);
        enable.Click += async (_, _) => { if (connected) Stop(); else await Start(); };
        MainWindow.Content = new ScrollViewer { Content = box, VerticalScrollBarVisibility = ScrollBarVisibility.Auto };
        MainWindow.Closed += (_, _) => { quitting = true; Stop(); };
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
            seen.Clear();
            foreach (var item in await listener.GetNotificationsAsync(NotificationKinds.Toast)) seen.Add(item.Id);
            if (quitting || listener is null) return;
            listener.NotificationChanged += OnChanged;
            connected = true;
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
                if (!connected || quitting || !ReferenceEquals(source, listener)) return;
                var active = new HashSet<uint>();
                foreach (var item in list)
                {
                    active.Add(item.Id);
                    if (!seen.Add(item.Id)) continue;
                    try
                    {
                        string name = item.AppInfo.DisplayInfo.DisplayName;
                        if (!Allowed(name)) continue;
                        string title = "New notification", body = "Open Windows Notification Center to read it.";
                        if (details.IsChecked is true)
                        {
                            var binding = item.Notification.Visual.GetBinding(KnownNotificationBindings.ToastGeneric);
                            var lines = binding?.GetTextElements();
                            if (lines is not null && lines.Count > 0) title = Clip(lines[0].Text, 90);
                            if (lines is not null && lines.Count > 1) body = Clip(lines[1].Text, 180);
                        }
                        if (pending.Count == 8) pending.Dequeue();
                        pending.Enqueue((Clip(name, 72), title, body));
                    }
                    catch (System.Runtime.InteropServices.COMException) { }
                }
                seen.IntersectWith(active);
                ShowNext();
            }
            while (refreshPending);
        }
        catch (UnauthorizedAccessException) { Stop("Notification access was removed in Windows settings."); }
        catch (System.Runtime.InteropServices.COMException) { Stop("Windows notification access was interrupted."); }
        finally { syncing = false; }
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

    private void ShowNext()
    {
        if (banner is not null || !connected || quitting || !pending.TryDequeue(out var item)) return;
        var reach = SystemParameters.WorkArea;
        var win = new Window {
            Title = "Dock banner", Width = 354, SizeToContent = SizeToContent.Height,
            Left = Math.Max(reach.Left + 8, reach.Right - 370), Top = reach.Top + 16,
            WindowStyle = WindowStyle.None, ResizeMode = ResizeMode.NoResize, AllowsTransparency = true,
            Background = Brushes.Transparent, ShowActivated = false, ShowInTaskbar = false, Topmost = true, Focusable = false
        };
        var card = new Border {
            CornerRadius = new CornerRadius(16), BorderThickness = new Thickness(1),
            BorderBrush = new SolidColorBrush(Color.FromArgb(130, 181, 200, 235)),
            Background = new SolidColorBrush(Color.FromArgb(246, 30, 38, 55)),
            Padding = new Thickness(14), Margin = new Thickness(9),
            Effect = new DropShadowEffect { BlurRadius = 18, ShadowDepth = 2, Opacity = .32 }
        };
        var layout = new DockPanel();
        var close = new Button {
            Content = "×", Width = 24, Height = 23, Padding = new Thickness(0), Margin = new Thickness(8, 0, 0, 0),
            VerticalAlignment = VerticalAlignment.Top, Foreground = Brushes.White,
            Background = new SolidColorBrush(Color.FromRgb(57, 66, 87)), Focusable = false
        };
        System.Windows.Automation.AutomationProperties.SetName(close, "Dismiss banner");
        close.Click += (_, _) => win.Close();
        DockPanel.SetDock(close, Dock.Right);
        layout.Children.Add(close);
        var content = new StackPanel();
        content.Children.Add(new TextBlock { Text = item.App, FontSize = 11, Foreground = Brushes.LightSteelBlue, TextTrimming = TextTrimming.CharacterEllipsis });
        content.Children.Add(new TextBlock { Text = item.Title, FontSize = 15, FontWeight = FontWeights.SemiBold, Foreground = Brushes.White, TextTrimming = TextTrimming.CharacterEllipsis, Margin = new Thickness(0, 3, 0, 4) });
        content.Children.Add(new TextBlock { Text = item.Body, MaxHeight = 52, TextWrapping = TextWrapping.Wrap, TextTrimming = TextTrimming.CharacterEllipsis, Foreground = Brushes.WhiteSmoke });
        layout.Children.Add(content);
        card.Child = layout;
        win.Content = card;
        var expiry = new DispatcherTimer { Interval = TimeSpan.FromSeconds(5) };
        expiry.Tick += (_, _) => win.Close();
        win.MouseEnter += (_, _) => expiry.Stop();
        win.MouseLeave += (_, _) => expiry.Start();
        win.Closed += (_, _) => {
            expiry.Stop();
            if (ReferenceEquals(banner, win)) { banner = null; timer = null; }
            if (connected && !quitting) _ = Dispatcher.InvokeAsync(ShowNext);
        };
        banner = win;
        timer = expiry;
        win.Show();
        if (sound.IsChecked is true) PlayChime();
        expiry.Start();
    }

    private void PlayChime()
    {
        try
        {
            if (chime is null)
            {
                var resource = typeof(Program).Assembly.GetManifestResourceStream("Dock.NotificationChime.wav");
                if (resource is null) return;
                chime = new SoundPlayer(resource);
            }
            chime.Play();
        }
        catch (InvalidOperationException) { }
        catch (TimeoutException) { }
    }

    private void Stop(string message = "Off. Windows keeps all original notifications.")
    {
        connected = false;
        refreshPending = false;
        if (listener is not null) listener.NotificationChanged -= OnChanged;
        listener = null;
        seen.Clear();
        pending.Clear();
        timer?.Stop();
        chime?.Stop();
        if (quitting) chime?.Dispose();
        banner?.Close();
        status.Text = message;
        enable.Content = "Enable with Windows permission";
    }
}
