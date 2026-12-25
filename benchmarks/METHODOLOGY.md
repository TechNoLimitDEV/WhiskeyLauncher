# Reproducible validation and benchmark plan

The first verified tests are portable core logic only. Report driver, GPU and VRAM, OS build, capture card/firmware, source format and rate, output mode and refresh rate, shader/backend, HDR/color state and latency budget for every hardware run.

## Windows smoke sequence
1. Clean configure/build and CTest with MSVC Release; repeat Debug and D3D12 debug layer where available.
2. Start test source; verify moving panel, fixed checker HUD and no channel swap / upside-down image. F2 bypass, F3 profile, resize and F11 borderless. Check output matches expected aspect ratio.
3. Compare 60 input deliveries vs 30 distinct images (subject to dropped samples and detector error). No generated frames. Verify cut resets/history, stable response after minutes and no increasing queue depth.
4. Test supported 1080p60 SDR physical source with vendor application closed. Repeat 1440p/4K and 30/60/120 only if that card reports the actual capture mode. Unplug/reconnect HDMI and capture device; run 30-minute soak.
5. Collect median/p95/p99 GPU timestamps and QPC arrival-to-Present, dropped frames, repeated frames, memory, failures; optics/high-speed camera input-to-photon test separate. Compare passthrough (baseline), Whiskey bypass and each enhancement. Do not equate Present with scanout or source arrival with controller input.
6. Profile CPU conversion and upload in PIX/ETW; validate GPU synchronization with debug layer and detect device removal. Check VRAM pressure and thermal/power behavior.

## Follow-on quality corpus
Use self-generated/supplied lawful clips: static scene, pan, moving rectangle/cars, night/low-light, rain, reflections, foliage, small details, subtitles, minimap, menus, abrupt cuts, occlusions, duplicate frames, variable cadence and signal loss. Benchmark original-vs-processing plus ground-truth middle images where available. Compute PSNR/SSIM with documented color domain and matching timestamps; LPIPS only with a pinned licensed model. Compare temporal warping error/HUD region differences and percentage of confidence fallback. Keep results separate for RTX 2060, 2070, 2080 Ti, 3060, 3070, 3080, 3090, 4060, 4090, 5070 and 5090; all currently UNTESTED.
