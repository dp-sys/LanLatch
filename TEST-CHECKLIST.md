# Manual test checklist

- [ ] Install and uninstall each architecture on applicable Windows 10/11 hardware. Verify EXE and MSI sizes below 1,000,000 bytes, Start menu, optional desktop shortcut, and Private-only TCP local-subnet firewall rule removal.
- [ ] At 100%, 150%, and 200% scaling, verify the dark interface and LanLatch taskbar, tray, Start menu, and desktop icons. Browse a folder, select Wi-Fi/Ethernet, start, copy the URL, scan the QR, minimize/restore from tray, and stop or exit.
- [ ] Connect with FileZilla, Explorer, and a mobile FTP client in passive mode. Test both anonymous and password login, UTF-8 names, MLSD/LIST, parallel sessions, a file over 4 GB, and REST resume.
- [ ] In Read-only mode, confirm STOR, APPE, DELE, RNFR/RNTO, MKD and RMD fail. Enable Write, confirm anonymous warning, and verify create/upload/delete/rename.
- [ ] Try absolute and relative traversal, backslashes, NTFS alternate data streams, reparse points/junctions, and hard links. Confirm they cannot access a file outside the share.
- [ ] Try a client outside the selected subnet, passive connection from another peer, and five failed password attempts followed by a correct password within a minute.
- [ ] Restart the app and verify settings persist, password is encrypted in the INI, and missing folder/interface requires correction before starting. Disconnect or change the selected interface while running and verify sharing stops.
