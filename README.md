# TAS

A desktop situational awareness client for Windows, Linux and macOS. It works with ATAK, WinTAK, iTAK, TAK Server, OpenTAKServer and FreeTAKServer, on a Cesium Native 3D globe with offline maps. Written in C++20 with Qt 6.

![Mount Rainier in 3D terrain with satellite imagery](images/terrain.jpg)

![Downtown Seattle with 3D buildings, and the TAK Server pane with certificate enrollment](images/tak-server.jpg)

![An area measured over the Grand Canyon with the Range & Bearing tools](images/measure.jpg)

![Download Area, saving an area for offline use, with Rectangle, Free Form, Lasso and Map Select](images/download-area.jpg)

## Install

Linux and macOS:

```sh
curl -fsSL https://raw.githubusercontent.com/TeamAssessmentSoftware/TAS/main/install.sh | sh
```

Windows, in PowerShell:

```powershell
irm https://raw.githubusercontent.com/TeamAssessmentSoftware/TAS/main/install.ps1 | iex
```

On Linux the script installs the `.deb`, `.rpm` or pacman package with your package manager, which also brings in the libraries TAS needs and opens its TAK network ports in ufw or firewalld. It asks for your sudo password to do that. Without sudo, `curl -fsSL .../install.sh | sh -s -- --user` puts TAS in `~/.local` instead, without the firewall rules. On Windows it installs TAS for your user account and asks once for permission to add the firewall rule. On a Mac it puts TAS.app in Applications; on Apple silicon it installs Rosetta 2 first if it is missing.

Running the command again updates TAS to the newest release. Every package and its checksum is on the [releases page](https://github.com/TeamAssessmentSoftware/TAS/releases/latest).

To uninstall, on Linux and macOS:

```sh
curl -fsSL https://raw.githubusercontent.com/TeamAssessmentSoftware/TAS/main/install.sh | sh -s -- --uninstall
```

On Windows:

```powershell
$env:TAS_UNINSTALL = 1; irm https://raw.githubusercontent.com/TeamAssessmentSoftware/TAS/main/install.ps1 | iex
```

Your settings and data are left in place.

## Source

The map engine is not public, so the app cannot be built from this repository. You can build the core libraries and their tests with CMake 3.24 or newer, Ninja, GCC 12 or newer and vcpkg (`VCPKG_ROOT`). On Linux:

```sh
"$VCPKG_ROOT/vcpkg" install --triplet x64-linux-sa --overlay-triplets=triplets --x-install-root=build/vcpkg_installed
cmake --preset core-only -DVCPKG_TARGET_TRIPLET=x64-linux-sa
cmake --build --preset core-only
ctest --preset core-only
```

## Layout

```
src/core/         plain C++20, no Qt, engine or platform headers
src/map/engine/   the interface to the map engine
src/app/          the Qt application, which needs the map engine
sdk/              plugin API, runtime and samples
data/             map styles and drawing data
tests/            test vectors, sample data and fuzzing
cmake/            build settings and third-party notices
triplets/         vcpkg triplets
scripts/          checks and tools
images/           screenshots for this page
licenses/         license texts
```

`python scripts/verify-architecture.py` checks that each part only uses what it may.

## License

[GPL-3.0](LICENSE). The map engine is separate and its source is not published. Qt is used under the [LGPL](licenses/LGPL-3.0.txt) and stays dynamically linked.
