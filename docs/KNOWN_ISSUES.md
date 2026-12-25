# Known issues and verification status

- Build host was Linux with GCC 14.2.0, no Visual Studio, Windows SDK or CMake executable. The portable core was compiled and tests run via g++; Windows sources were reviewed, **not compiled or executed**. CI workflow is provided but has not been run on GitHub.
- Capture format is driver-default native mode converted to SDR RGB32. No native mode picker, native P010/HDR, audio, zero-copy, DirectShow or vendor SDK backend yet. Driver conversion can fail; capture retries and reports status.
- Reader sample wait is bounded to one second; driver activation/shutdown can still block. Device index may change across reconnect.
- A capture stall holds last visible image with disconnection status in title. Fullscreen hides that title; prominent in-image status and overlay are future work.
- Source/unique FPS are timestamp and pixel-signature estimates. Small motion can escape the sampled grid, capture noise may inflate distinct frames; still game scenes are not reliably distinguishable from HDMI duplicates.
- Presented FPS means successful renderer Present path calls, including repeated frames; not a physical monitor measurement. No generated frames in this build. GPU timing may be unavailable (n/a displayed), and includes GPU upload/draw only. No <5ms claim.
- D3D12 renderer uses a CPU upload and serial per-frame fence. WARP fallback is not appropriate for low-latency gaming. Waitable swapchain occlusion and driver/GPU errors can stop the prototype. Runtime shaders use D3DCompile/SM5 rather than DXC/SM6.
- SDR-space sharpening/color controls are conservative, not AI processing or full HDR color management.
- No real GTA VI footage, physical capture cards or NVIDIA RTX generations tested. Profiles are preliminary names/settings, not validated game-specific calibration.
- No NVIDIA SDK feature, MFG-Unlocker, NIS, FSR, model or proprietary binary included. No promised generated FPS or real DLSS.
