# Verification report

## GitHub Actions — 2026-12-25
[Run #1](https://github.com/TechNoLimitDEV/WhiskeyLauncher/actions/runs/51849737134), source commit `9d8d38dd72a106a238a38da7851972d953d04936`.

| Check | Result |
|---|---|
| Linux CMake Release configure/build | PASS |
| Linux CTest | PASS |
| Windows x64 CMake/MSVC Release configure/build | PASS; Whiskey.exe produced |
| Windows CTest | PASS (one executable with seven scenarios) |
| Windows test-mode UI smoke test | PASS; both After/Before window captures |
| Physical HDMI device / console / RTX | NOT TESTED |

The synthetic smoke test used Microsoft Basic Render Driver, not NVIDIA silicon. The runner log recorded 59.0 delivery FPS / 30.3 unique-image FPS in After mode and 59.5 / 30.0 in Before mode. Present calls and GPU elapsed varied at separate moments; these measurements are not a controlled quality/latency benchmark and must not be used to predict consumer RTX performance.

- [Windows x64 development executable artifact](https://github.com/TechNoLimitDEV/WhiskeyLauncher/actions/runs/51849737134/artifacts/17872408951)
- [Original screenshots and capture context](https://github.com/TechNoLimitDEV/WhiskeyLauncher/actions/runs/51849737134/artifacts/17872872692)
- README screenshots are crops of actual CI captures, excluding non-application desktop borders. No generated mockup substituted for runtime evidence.

## Initial portable local validation
Linux GCC 14.2.0; Windows toolchain not available on the original development host.
- `g++ -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -Isrc tests/core_tests.cpp src/core/cadence.cpp src/core/test_source.cpp -o whiskey_core_tests`: PASS.
- Seven core scenarios: duplicated 30-to-60 cadence, counts, scene cut, discontinuity reset, invalid frame, bounded latest-frame mailbox, input validation.
- AddressSanitizer and UndefinedBehaviorSanitizer run: PASS with leak detection disabled. LeakSanitizer cannot operate in the restricted host, so leak detection was not verified.
