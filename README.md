<p align="center">
  <img src="app/AppSandbox/Assets/Square150x150Logo.scale-200.png" width="112" alt="App Sandbox logo">
</p>

<h1 align="center">App Sandbox</h1>

<p align="center">
  Full Windows 11 virtual machines with GPU acceleration, on Windows 11 Home or Pro, without Hyper-V Manager.<br>
  For gaming and testing, for driver development, and as a sandbox for AI agents.
</p>

<p align="center">
  <a href="https://github.com/Gabrieli2806/appsandbox/actions/workflows/ci.yml"><img src="https://github.com/Gabrieli2806/appsandbox/actions/workflows/ci.yml/badge.svg?branch=main" alt="CI"></a>
  <a href="https://github.com/Gabrieli2806/appsandbox/actions/workflows/codeql.yml"><img src="https://github.com/Gabrieli2806/appsandbox/actions/workflows/codeql.yml/badge.svg?branch=main" alt="CodeQL"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-blue" alt="MIT license"></a>
</p>

![The list of virtual machines](.github/images/virtual-machines.png)

This is a fork of [jamesstringer90/appsandbox](https://github.com/jamesstringer90/appsandbox)
by James Stringer, maintained by [Gabrieli2806](https://github.com/Gabrieli2806). It adds a
native WinUI 3 app, game-oriented video streaming, an MCP server for AI agents and USB
passthrough. It runs Windows guests; Ubuntu guests and the macOS host of the original were removed.

> **Status:** 1.0.0, in testing. There is no public release of this version yet: the
> pre-releases on the Releases page are older test builds. See [Install](#install).

## What it does

**Virtual machines**
- Installs Windows 11 from its ISO with no questions asked: you choose a name, a user and a password.
- Snapshots with branches, templates, import and export.
- Any other x64 system that boots with UEFI can be installed by hand ("Other"), your own OS included.
- Start a VM with or without its window, or from a desktop shortcut.

**Graphics and games**
- Shares your PC's GPU with the VM (GPU-PV): DirectX 12, OpenGL, Vulkan, CUDA and OpenCL.
- **Performance mode**: the VM's GPU encodes the screen as HEVC or H.264 and your GPU decodes it.
  **Quality mode** sends exact, uncompressed pixels.
- Up to 4K at 60, 120 or 144 Hz, with a fixed resolution or one that follows the window.
- Xbox controllers of your PC work in the VM (needs [ViGEmBus](https://github.com/nefarius/ViGEmBus/releases) in it).
- Sound, clipboard, borderless fullscreen, floating toolbar and an optional FPS counter.

**Development and testing**
- **AI agents (MCP)**: Claude Code, Codex and others can create VMs, run commands, install
  drivers, take screenshots and go back to a snapshot.
- **Test mode** loads test-signed drivers in the VM without touching your PC's boot settings.
- Local HTTP/JSON API and a Python SDK with no dependencies.
- SSH that needs no network, and nested virtualization for WSL 2 or Docker inside the VM.
- USB devices of your PC in a VM, through USB/IP (optional; the app guides the setup).

## Screenshots

| Display and streaming | Snapshots and branches |
|---|---|
| ![Display settings of a VM](.github/images/display.png) | ![Snapshot tree of a VM](.github/images/snapshots.png) |
| **New VM** | **Extras: what each feature needs** |
| ![The New VM dialog](.github/images/new-vm.png) | ![The Extras page](.github/images/extras.png) |

The screenshots show the real app with example data. It is in English and Spanish and follows
the language and theme of Windows.

## Requirements

- Windows 11, Home or Pro, on an x64 processor with virtualization turned on.
- The *Virtual Machine Platform* feature of Windows, the one WSL 2 uses. The app offers to turn it on.
- Administrator rights: Windows asks at every start.
- For a Windows VM, its installer ISO, [free from Microsoft](https://www.microsoft.com/software-download/windows11).
- For GPU acceleration, a GPU whose driver supports GPU-PV.

## Install

App Sandbox is an MSIX package. With the output of a build
(`AppSandbox-<version>-x64.msix`, its certificate and `Install-AppSandbox.ps1`) in one folder:

1. Shut down your VMs and quit App Sandbox from its icon in the notification area.
2. In PowerShell as administrator, in that folder:

   ```powershell
   powershell -ExecutionPolicy Bypass -File .\Install-AppSandbox.ps1
   ```

The script trusts the test certificate next to it and installs or updates the app. Your VMs and
settings in `%ProgramData%\AppSandbox` are kept. The drivers inside the VMs are test-signed; none
of them is installed on your PC.

## First VM

1. **New VM**, choose the Windows ISO, and set a user and a password.
2. Choose the CPU, memory and GPU. CPU is counted in threads, and the app shows the cores the VM
   will see: on a processor with two threads per core, 8 threads are 4 cores.
3. **Create VM**. Windows installs by itself and the VM's window opens.

For games, use **Display → Performance** with the refresh rate of your monitor. Take a snapshot
once everything is installed, with the VM stopped.

## AI agents (MCP)

Turn it on in **Settings → AI agents (MCP)**, then connect your agent:

```
claude mcp add --transport http --scope user appsandbox http://127.0.0.1:47841/mcp
codex mcp add appsandbox --url http://127.0.0.1:47841/mcp
```

It is off by default and only answers programs on this PC. It has no password, so any program
running on the PC can use it while it is on; there is a read-only mode, and on a shared PC it is
better left off. The tools are listed in the
[API reference](tools/headless-api/README.md#mcp-server-for-ai-agents).

## API and Python SDK

The app serves a local API on `127.0.0.1`, protected by a token. `AppSandbox.exe --headless`, from
an administrator prompt, runs it without the app's window. [`tools/headless-api`](tools/headless-api/)
has the reference, the SDK (`asb.py`) and examples.

## Problems

**The VM's window freezes.** The window keeps answering when the graphics driver stalls and says
so; close it and connect again. If your whole screen freezes or goes black, press
<kbd>Win</kbd>+<kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>B</kbd> to restart the graphics driver of Windows.

**The VM restarts when Edge, Discord, Steam or a game starts (bugcheck 0x3B).** It is a bug in
Windows, in the updates of September and October 2026 (builds 26100, 26200 and 26300 from revision
9550). Install the November 2026 update or later **inside the VM**. Until then the VM's agent
applies Microsoft's workaround, which takes effect at the next restart of the VM.

**The picture uses H.264 instead of HEVC.** Install *HEVC Video Extensions* from the Microsoft
Store on your PC.

**Logs.** On the PC, the Activity page or `%ProgramData%\AppSandbox\appsandbox.log`. In the VM,
`C:\Windows\AppSandbox\agent.log` and `C:\ProgramData\AppSandboxVDD.log` (display driver).
**Settings → Diagnostic info** copies what a bug report needs, without passwords or account names.

Help and bug reports: [Discord](https://discord.gg/s5w2HEGvdX).

## How it works

App Sandbox talks directly to the Windows Host Compute System and Host Compute Network (HCS and
HCN), the layer below WSL 2 and Windows Sandbox.

| Part | What it is |
|---|---|
| `AppSandbox.exe` | The app: WinUI 3, C# |
| `appsandbox_host.dll`, `appsandbox_core.dll` | Everything that touches VMs: C |
| Display driver | An IddCx virtual display that encodes with NVENC or Media Foundation |
| Guest agent and helpers | Input, sound, clipboard and commands, over Hyper-V sockets |
| `iso-patch.exe` | Turns a Windows ISO into the VM's disk |

[`AGENTS.md`](AGENTS.md) has the repository map, the protocols and the rules that keep existing
VMs working. Read it before changing code.

## Building

1. **Native part and drivers**: Visual Studio 2022 with the Windows SDK and the WDK. From a
   *Developer Command Prompt* (cmd):

   ```
   msbuild AppSandbox.sln /p:Configuration=Release /p:Platform=x64
   ```

2. **App and package**: the .NET 11 SDK.

   ```
   powershell -ExecutionPolicy Bypass -File packaging\msix\make-msix.ps1 -Stage bin\Release -Version 1.0.0.1 -OutDir out
   ```

   This step needs the `G2806.Common` NuGet package, the library shared by the G2806 apps, which is
   **not public yet**. Without it only the native part can be built.

Without the WDK, the *Windows test build* workflow, started by hand, builds the drivers and keeps
them as an artifact for 14 days.

## License and credits

[MIT](LICENSE), Copyright (c) 2026 James Stringer. The third-party components keep their own terms:
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md). [Privacy](PRIVACY.md) · [Changelog](CHANGELOG.md)
· [Contributing](CONTRIBUTING.md)

- Original project: [James Stringer](https://github.com/jamesstringer90/appsandbox), author of
  [Easy-GPU-PV](https://github.com/jamesstringerparsec/Easy-GPU-PV).
- This fork: [Gabrieli2806](https://github.com/Gabrieli2806). [More G2806 apps](https://g2806.net/apps).
- [NanaBox](https://github.com/M2Team/NanaBox) was a helpful reference for HCS.
