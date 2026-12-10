# TrueShield Guardian

A Windows security and maintenance suite built with Qt 6 / C++17 on top of ClamAV.

## Features
- Quick and on-demand scanning, with quarantine
- Background protection service: file, temp folder, registry and USB drive monitoring
- Startup manager, junk cleaner, system repair, CHKDSK and drive diagnostics
- File recovery (NTFS undelete and PhotoRec)
- Driver backup and install
- English and French UI

## Requirements
- Windows 10 or 11, 64-bit
- Visual Studio 2022 (Desktop development with C++)
- Qt 6 for MSVC 2022 64-bit, including Qt Linguist tools
- CMake 3.16+ (and Ninja, included with Visual Studio)

## Build
Open **x64 Native Tools Command Prompt for VS 2022** in the repo folder. Change the Qt path to match yours.

```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:\Qt\6.x.x\msvc2022_64
cmake --build build
```

Optional startup launcher (waits for the desktop shell before starting the UI):

```bat
cd launcher
cl /EHsc /O2 /DUNICODE launcher.cpp /link user32.lib shlwapi.lib /SUBSYSTEM:WINDOWS
```

## Assemble the app folder
Third-party tools are not included in this repo.

```
TrueShield\
  trueshield.exe          from build\
  tssvc.exe               from build\TrueShield_Service\
  launcher.exe            optional
  trueshield_fr.qm        from build\
  icons\TrueShield.ico
  TrueShield.ico
  cav\                    ClamAV for Windows (clamscan.exe, freshclam.exe, DLLs, database)
  tools\testdisk\         TestDisk/PhotoRec (photorec_win.exe and its files)
```

Add the Qt runtime:

```bat
windeployqt C:\TrueShield\trueshield.exe
windeployqt C:\TrueShield\tssvc.exe
```

Get ClamAV from https://www.clamav.net, create `freshclam.conf` from the bundled sample (delete the `Example` line), then run `freshclam.exe` once to download the database.

## Install the background service
`tssvc.exe` is a console-style program, so it is run as a service with [NSSM](https://nssm.cc). From an Administrator prompt:

```bat
nssm install TrueShieldService C:\TrueShield\tssvc.exe
nssm set TrueShieldService Start SERVICE_AUTO_START
nssm start TrueShieldService
```

The service runs as SYSTEM. Install to a folder that only administrators can write to (check the permissions, or use `C:\Program Files\TrueShield`).

## Use
- Run `trueshield.exe` (it asks for Administrator rights).
- `trueshield.exe --start-minimized` starts in the tray.
- `trueshield.exe "C:\path\to\scan"` scans a file or folder.
- Language is stored in `lang.json` next to the executable (`en` or `fr`).

## Disclaimer
Provided as is. Recovery, repair and driver tools change your system: back up important data first.
