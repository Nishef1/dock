# Dock Notifications

The portable Dock executable renders app banners and the bell’s history. **Dock Notifications** supplies the Windows notification data. After you grant permission, it sends up to 128 current toasts over a same-user, session-scoped local pipe. The same Dock renderer and appearance settings now handle preview, drive, and Windows app banners. The companion does not draw a second banner, change Windows settings, remove notifications, write a history file, or send notification text over the network.

## Install and test

1. Use a current LiteDock release and its signed `LiteDock.Notifications.msix`, if present. Windows 10/11 x64 (19041+) and the .NET 8 Desktop Runtime are required. The portable ZIP and the unsigned CI artifact do not provide an installable listener.
2. Open **Dock Notifications** from Start. Select the categories you want and click **Enable with Windows permission**. Approve the Windows prompt and minimize the companion. For Claude, leave **Other Windows app banners** enabled. Message previews are off unless you enable **Show title and message text**.
3. Send a fresh notification from the target app. Check the Dock banner and the bell. Existing notifications populate the list without replaying a banner. Stopping the companion or revoking access clears mirrored data from the Dock.
4. If both banners appear, use **Banner settings** in the bell. For that sender, turn off **Show notification banners** but leave notifications and **Show notifications in notification center** on. This is a reversible Windows setting; LiteDock never changes it for you. Verify the sender still publishes a fresh notification to the center. Some apps draw their own in-app popups; Windows’ notification listener does not receive those.

Details: [Windows notification permissions](https://learn.microsoft.com/en-us/windows/apps/develop/notifications/app-notifications/notification-listener) and [Windows banner settings](https://support.microsoft.com/en-us/windows/experience/notifications-and-do-not-disturb-in-windows).

## Build and publish

- `pwsh -File extras/notification-companion/pack.ps1` makes an unsigned developer package.
- A publisher with a deployment-trusted code signing certificate can use `-CertificateThumbprint` from the current user's Personal store and optionally `-TimestampUri` with a trusted HTTPS timestamp service. The script signs and verifies the package. Use the same publisher identity for upgrades.
- Once the publisher signing credentials are configured, successful main builds publish a matching signed companion next to the portable download. This never publishes an unsigned MSIX. The **Notification companion** workflow can also build a signed artifact when manually dispatched with **Sign package**. Configure the relevant repository secrets `NOTICE_SIGNING_PFX_BASE64`, `NOTICE_SIGNING_PFX_PASSWORD`, and optional variable `NOTICE_TIMESTAMP_URI` through repository settings; do not put signing material in source, support messages or workflow inputs. **Publish to latest** uploads only a verified signed MSIX and only when the current release targets the exact build commit. If the credential is absent, no signed package is issued.
- Windows CI checks a synthetic incoming notification through the local bridge and the native renderer. A real app, a granted listener permission and sender banner settings still need a Windows-device acceptance test.
