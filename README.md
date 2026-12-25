<div align="center">

<img src="docs/images/whiskey-banner.svg" alt="Whiskey — Console Graphics Enhancement Engine" width="100%">

[![Build and test](https://github.com/TechNoLimitDEV/WhiskeyLauncher/actions/workflows/ci.yml/badge.svg)](https://github.com/TechNoLimitDEV/WhiskeyLauncher/actions/workflows/ci.yml)
![Windows 11 x64](https://img.shields.io/badge/Windows-11%20x64-0078D4)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C)
![License](https://img.shields.io/badge/license-MIT-FFB85C)
![Status](https://img.shields.io/badge/status-0.1.0--dev-orange)

**Your console. Your GPU. Beyond native graphics.**

[Build](#build-on-windows-11-x64) · [Interface](#interface-preview) · [Research](docs/RESEARCH.md) · [Known issues](docs/KNOWN_ISSUES.md)

</div>

# Whiskey — GTA VI Console Graphics Enhancement Engine

Whiskey is an independent open-source project for real-time enhancement of the video output of physical consoles. It is not an emulator, mod, streaming service, or a Rockstar Games product.

**Development snapshot: 0.1.0-dev.** The first MVP builds on Windows x64 and Linux (portable core). The Windows application has run in synthetic test mode on the Microsoft Basic Render Driver. Physical HDMI capture, RTX hardware and GTA VI optimization remain unverified.

[Download the Windows x64 development build (GitHub Actions artifact)](https://github.com/TechNoLimitDEV/WhiskeyLauncher/actions/runs/51849737134/artifacts/17872408951) · [Verified build logs](https://github.com/TechNoLimitDEV/WhiskeyLauncher/actions/runs/51849737134) · [Validation report](docs/BUILD_VALIDATION.md)

*GitHub sign-in may be needed for artifact download. CI artifacts expire; this is a development build, not a production release.*

## Interface preview

| After — spatial processing enabled | Before — processing bypassed |
|:---:|:---:|
| ![Running Whiskey DX12 application: After](docs/images/whiskey-after.png) | ![Running Whiskey DX12 application: Before](docs/images/whiskey-before.png) |

*Actual application screenshots from [Windows CI run #1](https://github.com/TechNoLimitDEV/WhiskeyLauncher/actions/runs/51849737134), cropped to the visible application window only. Synthetic source, Microsoft Basic Render Driver. These are separate moments of a moving test sequence, not a controlled identical-frame quality comparison; no console, GTA VI footage or NVIDIA hardware test is implied.*

[Original UI screenshot artifact](https://github.com/TechNoLimitDEV/WhiskeyLauncher/actions/runs/51849737134/artifacts/17872872692) · [Capture script](tools/capture-ui.ps1) · [Illustrated layout](docs/images/launcher-layout.svg)

## Pipeline

```
Physical console -> HDMI capture card -> Windows Media Foundation
  -> bounded latest-frame mailbox -> D3D12 upload texture
  -> fullscreen GPU spatial scaler / sharpening / color
  -> DXGI swap chain -> monitor
```

A built-in synthetic source generates a moving panel, checker detail, a fixed HUD-like region, hard cuts, and 30 distinct images carried in a 60 Hz signal. No console or copyrighted game assets are required.

### Implemented in this snapshot

- Windows Media Foundation device enumeration and capture to SDR BGRA8, asynchronous reader and bounded callback wait.
- Native D3D12 fullscreen spatial renderer, adjustable sharpening, contrast, saturation, and before/after mode.
- Windows launcher window, profile menu and fullscreen toggle.
- Test source; separately tracked estimated unique-image and capture delivery rates; latest-frame drop counter; GPU timing where supported.
- Capture reconnect attempts, frame layout validation, reproducible portable unit tests, Windows/Linux CI definitions.

### Not implemented or hardware validated

HDR/P010 preservation, audio capture/sync, zero-copy and vendor SDKs, AI inference, DLSS/NGX/Streamline, RTX Video, NIS/FSR, optical flow interpolation, MFG and HUD segmentation are separate future modules. No proprietary libraries, game files, drivers or model weights are bundled. Do not select this build expecting 120 generated FPS. 'Performance' is a lightweight filter profile only.

## Build on Windows 11 x64

Prerequisites: Visual Studio 2022 Desktop Development with C++, Windows 10/11 SDK, CMake 3.20+ and a DX12-capable graphics adapter. Install your capture card's official driver if necessary.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
.\build\Release\Whiskey.exe --test
```

Run `Whiskey.exe --list` to see capture devices and their indexes; start with `Whiskey.exe --capture 0` using the index you actually want. Devices are enumerated again on reconnect; if the physical device order changes, stop and reselect the device.

- **F2**: compare bypass / processed (both use spatial output scaling).
- **F3**: cycle currently implemented profiles.
- **F11**: borderless fullscreen.
- **Esc**: exit borderless fullscreen.

The status title displays source delivery FPS, estimated distinct-image FPS (not game simulation FPS), present-path FPS (including repeated renders; no generated frames), processing GPU time and overwritten mailbox count.

## Connect a physical PS5 / PS5 Pro / Xbox

1. Connect the console's HDMI output to your capture card's HDMI input and connect the capture card to your PC. Use the vendor-supported interface and cable for the desired mode.
2. Connect your display to the PC GPU. Optional HDMI passthrough can be useful for comparing delay.
3. For PS5 gameplay capture use the console's supported HDCP setting only. Protected video content is not supported; Whiskey does not strip HDCP.
4. Begin with 1080p60 SDR, confirm the vendor preview works, close that preview, then enumerate the card in Whiskey. Some devices expose only a subset of advertised passthrough modes.
5. On the console select a supported video mode. Whiskey currently requests RGB32 output and relies on the OS source reader's SDR conversion. Do not use HDR as the MVP's input.

## Portable tests

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
# Compiler-only alternative:
g++ -std=c++20 -Wall -Wextra -Wpedantic -pthread -Isrc tests/core_tests.cpp src/core/cadence.cpp src/core/test_source.cpp -o whiskey_core_tests
./whiskey_core_tests
```

See [research](docs/RESEARCH.md), [architecture](docs/ARCHITECTURE.md),
[validation and benchmark plan](benchmarks/METHODOLOGY.md), [known issues](docs/KNOWN_ISSUES.md) and [third-party notices](THIRD_PARTY_NOTICES.md).

Whiskey is not affiliated with Rockstar Games, Sony, Microsoft, NVIDIA or AMD. GTA VI and the other referenced names are trademarks of their respective owners.
