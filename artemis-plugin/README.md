# AttackShark M87 Direct Artemis 2 Plugin

Direct USB Raw HID device provider for **Artemis 2 (`net10.0`)** communicating directly with AttackShark M87 QMK firmware over Usage Page `0xFF60` (`VID 0x0C45`, `PID 0x8006`) — no OpenRGB or Python middleman needed.

## Requirements

- AttackShark M87 flashed with QMK firmware from branch `feat/m87-realtime-rgb`
- Keyboard connected in **Wired USB mode**
- **Artemis 2** (`MinimumVersion: 1.2025.1222.3`, tested against `1.2026.1127.3`)

## Install on Windows

1. Download `Artemis.Plugins.Devices.AttackSharkM87.zip` from the **Build Artemis M87 Plugin** GitHub Actions workflow artifact (or build locally with .NET 10 SDK).
2. In Artemis 2, import/install the plugin `.zip` in **Plugins**, or extract the zip contents into your Artemis plugins folder under `AttackSharkM87/` (so `plugin.json` sits directly inside that subfolder).
3. Restart Artemis 2. Your **AttackShark M87** (all 92 LEDs: 87 keys, mode indicator, logo, and right strip) will appear automatically as a native keyboard device in Surface & Ambilight.

> Note: Disconnecting or exiting Artemis returns the keyboard to its previous built-in QMK RGB effect automatically after 3 seconds.

## Local Build (requires .NET 10 SDK)

```bash
dotnet build artemis-plugin/Artemis.Plugins.Devices.AttackSharkM87.csproj -c Release -o dist/AttackSharkM87
```
