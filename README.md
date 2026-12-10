# TrueShield Guardian

### Free Windows Security & System Maintenance Suite

TrueShield Guardian is an independently developed Windows security and maintenance application built with **Qt 6 and C++17**, powered by the **ClamAV antivirus engine**.

It combines malware detection, background protection, system optimization, file recovery, hardware diagnostics, and driver management into a unified desktop application.

TrueShield is built around a simple philosophy:

**Security should be accessible to everyone, not locked behind a paywall.**

Free to download. Free to use. No subscriptions, activation keys, or expiration dates.

[![Download TrueShield](https://img.shields.io/badge/Download-Free-brightgreen)](https://vyixor.gumroad.com/l/trueshield)
[![Website](https://img.shields.io/badge/Website-TrueShield-blue)](https://screenbot.cu.ma/trueshield/)
[![Language](https://img.shields.io/badge/Language-English%20%7C%20French-informational)](#features)

---

## 📸 Application Screenshots

See TrueShield in action.

### Protection Dashboard

[![TrueShield Protection Dashboard](images/TrueShied-resized.png)](images/TrueShield.png)

### Junk Cleaner

![TrueShield Junk Cleaner](images/junkcleaner-screenshot.png)

### Driver Management Center

![TrueShield Driver Management](images/trueshield%20diver-management.png)

### Scan Settings

![TrueShield Scan Settings](images/trueshield-settings.png)

*Screenshots from the TrueShield application interface.*

---

## 🛡️ Features

### Security & Malware Protection

- **ClamAV Integration:** Uses the established ClamAV antivirus engine for malware detection.
- **Quick & On-Demand Scanning:** Scan files, folders, and other selected locations.
- **Quarantine:** Isolate detected threats to prevent their normal use.
- **Background Protection Service:** Monitors file activity, temporary folders, registry activity, and USB drives.
- **Automatic Engine Updates:** TrueShield automatically keeps its antivirus engine up to date, helping maintain current security components.

### System Maintenance & Optimization

- **Startup Manager:** Manage applications that launch when Windows starts.
- **Junk Cleaner:** Remove unnecessary files and reclaim storage space.
- **System Repair:** Access Windows troubleshooting and repair utilities.
- **CHKDSK Integration:** Perform disk checking and filesystem diagnostics.
- **Drive Diagnostics:** Inspect storage devices and access drive health information.

### File Recovery

- **NTFS Undelete:** Attempt to recover accidentally deleted files from NTFS volumes.
- **PhotoRec Integration:** Recover files using PhotoRec, supporting a range of storage devices and filesystem types.

### Driver Management

- **Driver Backup:** Back up installed device drivers.
- **Driver Installation:** Install drivers from available backup or driver packages.

### Additional Features

- English and French user interfaces.
- Command-line scanning support.
- Optional minimized startup through the launcher.
- Windows background service for protection tasks.

---

## 🔍 Transparency & Trust

Security software requires trust. TrueShield aims to make its implementation and underlying technology understandable.

- **Established Antivirus Technology:** Malware detection is powered by ClamAV. TrueShield does not claim to have independently developed the underlying antivirus engine.
- **Independent Development:** Created and maintained by Vyixor.
- **Automatic Engine Maintenance:** TrueShield keeps its antivirus engine up to date.
- **No Subscription Dependency:** There are no recurring payments, machine-bound activation keys, or usage restrictions based on payment.
- **Public Development:** Explore the project source code and development materials through this GitHub repository.

No antivirus can guarantee detection of every malicious file or protection against every threat. Detection quality depends on the antivirus engine, available databases, configuration, and the nature of the threat.

TrueShield is intended to provide an additional layer of security, not replace good security practices, regular backups, or other necessary protection measures.

---

## 📥 Download

TrueShield is completely free.

There are no subscriptions, activation keys, or expiration dates. You can download and use it indefinitely.

**[Download TrueShield on Gumroad](https://vyixor.gumroad.com/l/trueshield)**

You can also visit the official website:

**[TrueShield Official Website](https://screenbot.cu.ma/trueshield/)**

### Support Development

TrueShield is independently developed and maintained.

Users who appreciate the project can voluntarily contribute through Gumroad to support development, maintenance, and future improvements.

Contributions are entirely optional and do not unlock additional features.

---

## 🖥️ Requirements

### Development Environment

| Requirement | Version / Configuration |
|---|---|
| Operating System | Windows 10 or Windows 11, 64-bit |
| Compiler | Visual Studio 2022 |
| Workload | Desktop development with C++ |
| Framework | Qt 6 for MSVC 2022 64-bit |
| Build System | CMake 3.16+ |
| Build Generator | Ninja |
| Language | C++17 |

Qt Linguist tools are also required for working with application translations.

---

## 🔨 Build from Source

### 1. Prepare the environment

Install the following:

- Visual Studio 2022 with Desktop development with C++.
- Qt 6 for MSVC 2022 64-bit.
- CMake 3.16 or later.
- Ninja build system.

Open **x64 Native Tools Command Prompt for VS 2022** in the repository directory.

### 2. Configure the project

Change the Qt installation path to match your environment.

```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:/Qt/6.x.x/msvc2022_64
```

### 3. Compile

```bat
cmake --build build
```

The compiled application and service executables will be generated in their respective build output directories.

### 4. Optional startup launcher

The optional launcher waits for the Windows desktop shell before starting the main application.

Compile it using:

```bat
cd launcher
cl /EHsc /O2 /DUNICODE launcher.cpp /link user32.lib shlwapi.lib /SUBSYSTEM:WINDOWS
```

---

## 📦 Assembling the Application

Third-party tools and runtime dependencies are not included directly in this repository.

The assembled distribution directory should have the following structure:

```text
TrueShield/
│
├── trueshield.exe
├── tssvc.exe
├── launcher.exe                 (optional)
├── trueshield_fr.qm
├── TrueShield.ico
│
├── icons/
│   └── TrueShield.ico
│
├── cav/
│   ├── clamscan.exe
│   ├── freshclam.exe
│   ├── required DLLs
│   └── virus definition database
│
└── tools/
    └── testdisk/
        ├── photorec_win.exe
        └── required files
```

### Deploy Qt Runtime Dependencies

Use Qt's `windeployqt` utility to deploy the required Qt runtime libraries.

```bat
windeployqt C:\TrueShield\trueshield.exe
windeployqt C:\TrueShield\tssvc.exe
```

Make sure the resulting distribution contains all required runtime dependencies.

---

## 🦠 ClamAV Setup

TrueShield uses ClamAV for malware detection.

Obtain ClamAV for Windows from its official website:

**https://www.clamav.net**

### Configure the database updater

1. Place the ClamAV Windows binaries and required DLLs in the `cav` directory.
2. Create `freshclam.conf` using the supplied sample configuration.
3. Remove the `Example` line from the configuration.
4. Run `freshclam.exe` once to download the initial malware signature database.

Alternatively, the ClamAV components and NSSM files used for TrueShield v4.0.0 are available here:

**[Download CAV & NSSM Files](https://github.com/vyixor/trueshield/releases/download/v4.0.0/cav_nssm_for_trueshield.zip)**

Keep the ClamAV engine and malware databases appropriately maintained for effective detection.

---

## ⚙️ Installing the Background Protection Service

TrueShield uses `tssvc.exe` as its background protection service.

The executable is a console-style program and is installed as a Windows service using **NSSM (Non-Sucking Service Manager)**.

Download NSSM:

**https://nssm.cc**

### Install the service

Open an Administrator Command Prompt and execute:

```bat
nssm install TrueShieldService C:\TrueShield\tssvc.exe
```

Configure automatic startup:

```bat
nssm set TrueShieldService Start SERVICE_AUTO_START
```

Start the service:

```bat
nssm start TrueShieldService
```

### Important Security Considerations

The background service runs under the Windows `SYSTEM` account.

Because SYSTEM has extensive privileges, the application must be installed in a directory that ordinary users cannot modify.

Recommended installation location:

```text
C:\Program Files\TrueShield\
```

Verify directory permissions and ensure that only administrators and trusted installation processes can modify the application binaries, service executable, and related configuration files.

This is important for preventing unauthorized replacement or modification of privileged service components.

---

## 🚀 Usage

### Launch the application

Run:

```bat
trueshield.exe
```

The application requests Administrator privileges when required.

### Start minimized

To launch TrueShield in the system tray:

```bat
trueshield.exe --start-minimized
```

### Scan a file or directory

Pass a file or folder path as an argument:

```bat
trueshield.exe "C:\path\to\scan"
```

### Language configuration

The application stores its language configuration in:

```text
lang.json
```

This file should be located next to the main executable.

Supported language values:

- `en` — English
- `fr` — French

---

## 🐛 Bug Reports & Contributions

Found a bug, encountered unexpected behavior, or have an idea for improving TrueShield?

Contributions and constructive feedback are welcome.

Please use the GitHub Issues section to report problems or suggest improvements.

**[Report an Issue](https://github.com/vyixor/trueshield/issues)**

When reporting bugs, include relevant details such as:

- Windows version.
- TrueShield version.
- Steps to reproduce the problem.
- Relevant error messages or logs.
- Expected versus actual behavior.

For security vulnerabilities, avoid publicly sharing exploitable details before the issue can be addressed responsibly.

---

## ⚠️ Disclaimer

TrueShield is provided **AS IS**, without warranties of any kind.

Antivirus detection is not guaranteed to identify every threat. Keep the antivirus engine and malware databases maintained and follow appropriate security practices.

File recovery, system repair, disk operations, and driver management can modify your system or storage devices.

**Back up important data before performing recovery, repair, or driver operations.**

Use the application and its administrative components responsibly.

---

## 🧑‍💻 Developer

**TrueShield Guardian is independently developed and maintained by Vyixor.**

- Website: https://screenbot.cu.ma/trueshield/
- GitHub: https://github.com/vyixor/trueshield
- Gumroad: https://vyixor.gumroad.com/l/trueshield

---

### Security Should Be Accessible to Everyone.

**Built independently. Powered by ClamAV. Made accessible to everyone.**

Download it. Use it. Share your experience.

*Thank you for supporting independent software development.*
