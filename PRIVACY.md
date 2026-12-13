# App Sandbox privacy policy

Last updated: 2026-12-13

App Sandbox is a virtual machine manager that runs on your PC. It has no
account, no telemetry and no advertising, and its developer receives no data
about you or your PC.

## What the app sends over the network

App Sandbox only contacts the internet to download components that a feature
you use needs:

- **Creating a Windows VM with SSH:** the Win32-OpenSSH installer from
  github.com (a plain download; the file's fingerprint is checked).
- **Starting or creating a Windows VM with a GPU:** Microsoft's "OpenCL and
  OpenGL Compatibility Pack" from Microsoft's Store delivery servers. The
  request uses a fixed, generic device description, not data about your PC.
- **USB passthrough, only when you choose to set it up:** usbipd-win (for
  this PC) and USBip (for the VM) from their GitHub releases (fingerprint and
  signature checked).

A download request carries what any web request carries: your IP address
and the program's user agent. Links on the Extras page open the Microsoft
Store or your browser; App Sandbox itself sends nothing with them.

The network traffic of the virtual machines (for example Windows Update or
browsing inside a VM) belongs to the operating system in the VM, not to
App Sandbox.

## Local servers

- **Automation API:** while the headless service runs, on 127.0.0.1 (ports
  8787 to 8806), protected by a token stored on your PC.
- **AI agents (MCP):** off by default. When you turn it on in Settings, on
  127.0.0.1:47841. Only programs on this PC can reach either server; other
  computers and web pages are refused.

## What is stored on your PC

- `%ProgramData%\AppSandbox`: the list of VMs and settings (`vms.cfg`), the
  local API token (`host.json`), the SSH key used to sign in to VMs, download
  caches and the activity log.
- `%LOCALAPPDATA%\AppSandbox`: how the app's window looks (`shell.json`) and
  the window's log.
- Each VM's folder: its disks, display settings and the setup answer file,
  which contains the VM account password you entered (encoded, not
  encrypted).

Nothing of this leaves your PC. Uninstalling App Sandbox does not delete VM
disks or these folders; delete them yourself if you no longer need them.

## Contact

Questions and reports: https://discord.gg/s5w2HEGvdX
