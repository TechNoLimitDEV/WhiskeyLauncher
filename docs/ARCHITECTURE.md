# Architecture and staged implementation

## Current source organization
- `src/core/frame.hpp`: validated packed top-down BGRA8 and source PTS in 100 ns units.
- `src/core/latest_frame.hpp`: one-slot mailbox, explicit overwrite count, no unbounded video queue.
- `src/core/cadence.*`: sampled RGB signature, duplicate/cut heuristic, independently measured delivery and unique-image rates; reset on geometry or timestamp discontinuity. A stationary image can legitimately resemble a repeated frame, so the estimate is not authoritative engine FPS.
- `src/core/test_source.*`: synthetic moving image, HUD-like pattern, hard cuts, generated timestamps.
- `src/capture/mf_capture.*`: real Media Foundation backend; worker thread owns COM and MF; asynchronous callback delivers at most one sample at a time.
- `src/renderer/dx12/dx12_renderer.*`: device and high-performance adapter selection, WARP fallback, swap chain, root signature and fullscreen graphics PSO, descriptor heaps, CPU upload footprints, resource states, fences and timestamp queries.
- `src/ui/main.cpp`: Win32 application, source selection, capture reconnect, presentation loop, profile toggle, status title.
- `tests/core_tests.cpp`: executable portable tests. `CMakeLists.txt` separates platform-independent library and Windows renderer.

## Ownership and frame lifetime

Capture worker produces immutable owned frame bytes, which it moves into the mailbox. UI/render thread takes the latest frame and owns it through GPU upload. Renderer binds a default-heap SRV and reads it in a draw to the current swap-chain render target. Upload staging and command allocator reuse waits for a fence. This first design favors correctness/simplicity over maximum GPU overlap. Flip-discard with frame latency waitable object is requested where available. No software video re-encode.

The code's D3D12 backend is a native graphics pass using runtime D3DCompile, not yet a DXC compute render graph. GPU time measures copy + draw, excluding CPU capture/queueing and monitor latency.

## Extension contract (planned, not implemented)

Use a typed `VideoFrame` describing texture ownership, DXGI format/color metadata, capture/arrival timestamps; support CPU and GPU storage with release fence. Define a per-adapter graphics context, render graph tracking read/write usage and transient lifetimes, plus backend capabilities and failure codes. Backends may refuse unsupported input. No feature is exposed as working by a dummy implementation.

Stages: Capture -> Import -> Color conversion -> Cadence -> Motion estimation -> Depth estimation -> HUD detection -> Reconstruction -> Upscale -> PostFX -> Frame generation -> HDR -> Pacing -> Present.

Keep original/synthetic/repeated identity, source time and generation metadata through every stage. An error in optional reconstruction must return original image, not bogus game-engine data. Device removed is terminal in the initial renderer, and will become a controlled recreation path in later phases.

## Milestones

1. **MVP source snapshot:** actual MF capture, BGRA upload, DX12 draw, test source, basic UI, CPU heuristic cadence. Windows CI and synthetic UI smoke test passed; physical capture at 1080p60 and hardware benchmarks remain.
2. **Graphics enhancement:** explicit color metadata and HDR, pluggable spatial backends (NIS/FSR1 license review), RTX Video support probe, GPU upload optimization, editable presets and benchmark UI. Add GPU-resident shared textures as a separately validated path.
3. **Independent FG:** cadence and cut fixtures, NVOFA backend and NvFRUC experiment; confidence-aware optical flow, 2x then 3x/4x arbitrary-time interpolator, HUD masks and pacing. Benchmark 30/40/60 distinct inputs. No generated-FPS claims until verified.
4. **DLSS experiment:** controlled 3D sandbox with genuine depth/vectors; evaluate reconstructed buffers, explicit SDK opt-in and license review. No patched proprietary restrictions.
5. **Release:** CI green; actual signed/source-verified Windows build, card and GPU matrix, license/weight audits, performance traces and user docs; no claim to complete GTA VI optimization without footage provided lawfully or live physical testing.

Empty module directories mark future architectural boundaries only and contain no fake implementation.
