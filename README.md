# LanLatch

Tiny native Windows 10/11 FTP folder sharing for a trusted local network. The app has an always-dark interface and the LanLatch icon is embedded in the executable and installer.

## Use

Install the MSI matching your PC (x86, x64, or ARM64). Launch LanLatch from Start, choose one or more local folders, tick Write for each folder that should allow file changes, select the network interface and login mode, and click Start. All selected folders are readable. The folder list scrolls after four rows. Remove folders with the × button. Stop sharing before changing the selection or permissions.

Connect with a passive-mode FTP client using the displayed address and the configured credentials. The FTP root lists the individual shared folders by name. Equal folder names receive numeric suffixes. Duplicate or overlapping physical folders are refused so the Write permissions cannot be bypassed through another share. The QR code contains the FTP address only. The default control port is 2121. Passive ports are TCP 50000–50009. Up to 16 control sessions and 10 simultaneous passive negotiations are supported. Minimize to the notification area, or exit to stop sharing.

Use a Private network profile for the MSI's inbound firewall rule. The standalone EXE uses the host's existing firewall configuration. FTP sends credentials and data in cleartext. Use a trusted subnet and grant Write only when needed.

Settings are saved in `%APPDATA%\LanLatch\settings.ini`. The password is protected by Windows DPAPI for the current user. Uninstall removes the application, shortcuts and firewall rule. User settings are retained for future installations and can be removed by deleting that settings directory.

## Build

Install Visual Studio 2022 with Desktop development with C++, including MSVC x86/x64 and ARM64 build tools and Windows SDK 10.0.26100 or a compatible Windows 10/11 SDK. Install a .NET SDK for running WiX. LanLatch links the native CRT statically and requires no external runtime.

From PowerShell:

```powershell
.\build.ps1
```

The script installs WiX 5.0.2 and its UI and Firewall extensions if needed. All six distributables go to `dist\`. Each EXE and MSI must be strictly smaller than 1,000,000 bytes. The script fails when any package exceeds that limit. To build one architecture, pass `-Architectures x64`. GitHub Actions builds and publishes tagged releases.

## Architecture

- Win32 window, system tray, DPI awareness, IP Helper interface discovery and address-change notifications.
- Winsock control and passive listeners bound to the selected IPv4 address. Incoming connections are restricted to the interface subnet, with passive peers required to match the control connection IP. The selected address and prefix are checked when the network changes.
- One worker per session, bounded passive listeners, UTF-8 filenames, 64-bit file positions, resume, MLSD/LIST, a virtual root and per-folder write checks. Paths are validated relative to the selected share. Reparse points, hard-linked files, unsafe names, and renames between shares are blocked.
- Windows DPAPI protects the saved password. Failed logins are limited per client address.
- QR encoding uses [Nayuki QR Code generator v1.8.0](https://github.com/nayuki/QR-Code-generator/tree/v1.8.0/c) under its MIT license included in the source.

There are no outbound network services, active FTP connections, internet calls or port-forwarding features.

See [TEST-CHECKLIST.md](TEST-CHECKLIST.md) for manual verification.
