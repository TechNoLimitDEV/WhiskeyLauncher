# Contributing to Whiskey

Use C++20 and CMake. Keep optional SDKs behind replaceable feature boundaries; do not commit proprietary binaries, console/game resources, decrypted protected output or unverified model weights. Document exact dependencies and licenses. No performance claims without reproducible traces from named hardware. Tests for algorithm changes should run on the synthetic fixture and portable CTest path; Windows-specific changes need an MSVC build and real runtime smoke test before being declared working.

Use small pull requests with the rationale, reproduction steps, expected behavior, exact build commands and test evidence. Never hide a disabled feature behind a working-features label.
