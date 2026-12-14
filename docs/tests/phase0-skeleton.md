# Phase 0: skeleton app builds and opens (Windows)

**Covers:** the native project builds on your machine and the app starts. No audio yet.

## Setup
- Windows 10 or 11 with Visual Studio 2022 (C++ workload), CMake 3.22+ and Git.
- A clone of this repository.

## Steps
1. In a "Developer PowerShell for VS 2022", from the repository root:
   ```
   cmake -S . -B build
   cmake --build build --config Release --parallel
   ctest --test-dir build --build-config Release
   ```
   **Expect:** the build finishes without errors and every test passes.
2. Run `build\src\LiveDAW_artefacts\Release\Live DAW.exe`.
   **Expect:** a dark window titled "Live DAW" showing "Version 0.1.0" and the latest phase ("phase 15: find sounds online (all phases built)").
3. Resize the window, then close it with the window's close button.
   **Expect:** it redraws while resizing and closes cleanly, with no error dialog and no process left running in Task Manager.
4. Start the app twice.
   **Expect:** only one window opens; the second start brings the first one forward or does nothing.

## Results
| Date | Machine | Build (commit) | Result | Notes |
| --- | --- | --- | --- | --- |
| | | | | |
