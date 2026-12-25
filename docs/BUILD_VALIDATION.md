# Verification report
Build host: Linux, GCC 14.2.0. No CMake, MSVC, Windows SDK, GPU capture device or Windows runtime available.
- Portable build command: `g++ -std=c++20 -Wall -Wextra -Wpedantic -pthread -Isrc tests/core_tests.cpp src/core/cadence.cpp src/core/test_source.cpp -o whiskey_core_tests`
- Unit executable: PASS (7 core scenarios; 30 unique frames per second delivered as 60 input frames per second, cadence counts, scene cut, discontinuity reset, invalid frame, bounded latest-frame mailbox, input validation).
- Windows-specific public MF header parsed as C++20. Windows app build and runtime not validated.
- GitHub Actions build definition supplied, not executed.
- Strict GCC build with `-Werror`: PASS.
- AddressSanitizer and UndefinedBehaviorSanitizer run: PASS with leak detection disabled. LeakSanitizer itself cannot operate in this restricted environment, so leak detection was not verified.
