<h1 align="center">
  <img src="assets/readme-icon.png" alt="" width="72" align="middle">
  &nbsp; LanLatch
</h1>

<p align="center">Share folders across your local network with FTP.</p>

<p align="center">
  <a href="https://github.com/dp-sys/LanLatch/releases/latest">
    <img src="https://img.shields.io/badge/Download%20for%20Windows-238636?style=for-the-badge&amp;logo=windows&amp;logoColor=white" alt="Download latest release">
  </a>
</p>

<p align="center">Windows 10/11 · x86, x64 and ARM64 · Under 1 MB</p>

<table align="center">
  <tr>
    <td align="center">
      <br>
      &nbsp;&nbsp;<img src="assets/screenshots/ready.png" width="310" alt="LanLatch ready to share folders">&nbsp;&nbsp;
      <br><br>
      <b>Ready to share</b>
      <br><br>
    </td>
    <td align="center">
      <br>
      &nbsp;&nbsp;<img src="assets/screenshots/sharing.png" width="310" alt="LanLatch sharing folders with a connection QR code">&nbsp;&nbsp;
      <br><br>
      <b>Sharing over FTP</b>
      <br><br>
    </td>
  </tr>
</table>

## Get started

1. Download and install the MSI for your PC. Choose **x64** for most Windows PCs, **ARM64** for Arm devices, or **x86** for 32-bit Windows.
2. Open LanLatch and choose the folders you want to share. Enable **Write** for folders that others can modify.
3. Select your network interface and login mode, then click **Start**.
4. Scan the QR code or copy the FTP address into your FTP client.
5. Click **Stop** when you finish sharing.

LanLatch is lightweight, runs in the system tray, and remembers your settings. No extra runtime is required.

Unlocked Cryptomator vaults mounted as WinFsp network drives can also be shared. Stop sharing before locking the vault.

Use a trusted Private network. FTP traffic is unencrypted, and saved passwords are protected by Windows.

<details>
<summary>Build from source</summary>

Install Visual Studio 2022 with the C++ desktop workload, x86/x64 and ARM64 tools, a Windows SDK, and a .NET SDK for WiX.

```powershell
.\build.ps1
```

The build installs WiX if needed and places all EXEs and MSIs in `dist\`. Every package must be under 1 MB. To build only x64, use `-Architectures x64`.

See the [manual test checklist](TEST-CHECKLIST.md). QR encoding uses [Nayuki QR Code generator](https://github.com/nayuki/QR-Code-generator) under the MIT license.

</details>
