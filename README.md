# SAVi - Add-on San Andreas

<p align="center">
    <a href="https://github.com/aujiz11/SAVi"><img src="https://i.ibb.co/Swfjzqx0/savi-img.png" alt="savi-img" border="0" /></a>
</p>

> [!WARNING]
> SAVi is still under active development, testing, and validation. There are currently no plans for an official release or production use. Contributions are welcome. If you would like to contribute, please fork the repository, implement your changes, and submit a pull request to the main repository for review.

## Implemented Features

- Unicode Chat Window for player and server messages.
- Unicode Chat Input and UTF-8 chat/server commands.
- Unicode 3D Text Labels.
- Unicode Dialogs across all six styles.
- Independent configuration for each Unicode feature.

## Compatibility

| Client | Status |
| --- | --- |
| SA-MP 0.3.DL-R1 | Working |
| open.mp (omp-client.dll) | Not supported yet |

## Build

Building the project requires Windows, with Git and CMake available on PATH, and Visual Studio or Visual Studio Build Tools with the Desktop development with C++ workload, including Microsoft C++ x64/x86 build tools with C++20 support and a Windows SDK. The full Visual Studio IDE is optional.

### Build Release

```powershell
git clone https://github.com/aujiz11/SAVi.git
```

Run the following commands from the root of the repository. After cloning the repository, initialize the submodules:

```powershell
git submodule update --init --recursive
```

With Visual Studio / Build Tools 2022:

```powershell
cmake --preset vs2022-x86
cmake --build --preset vs2022-release
```

Output: `out/vs2022-x86/Release/SAVi.asi`.

With Visual Studio / Build Tools 2026:

```powershell
cmake --preset vs2026-x86
cmake --build --preset vs2026-release
```

Output: `out/vs2026-x86/Release/SAVi.asi`.
