# Dolphin Extra

Dolphin Extra is a community-maintained fork of [Dolphin](https://github.com/dolphin-emu/dolphin), the GameCube and Wii emulator. It brings together downstream work from several Dolphin forks and carries the changes maintained in this repository.

## Features

- Game library forwarding to the Wii Menu, with support for common disc image formats.
- Cloud save synchronization.
- Android builds with Wii Menu forwarding and Cloud Sync support.
- Desktop builds for Linux, macOS, and Windows.
- Optional Android package identity spoofing as Game for Peace (`com.tencent.tmgp.pubgmhd`) for performance.

## Releases

Find current builds on the [Dolphin Extra releases page](https://github.com/sharath-5br2r/Dolphin-Extra/releases). Builds are produced when this fork merges upstream changes. This repository follows upstream pull requests using virtual tags. Android builds are also listed in the [project catalog](https://sharath-5br2r.github.io/apps), which includes Obtainium setup information.

## Building

Initialize the downstream submodules before building:

```sh
git submodule update --init --recursive
```

Dolphin Extra uses CMake for Linux and macOS builds, Visual Studio for Windows, and Gradle with CMake for Android. See the matching build instructions in the collapsible upstream and Project+ guide below, or the [upstream Linux build guide](https://github.com/dolphin-emu/dolphin/wiki/Building-for-Linux).

### CMake (Linux / macOS)

```sh
cmake -B build -GNinja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
```

To install system-wide:

```sh
sudo cmake --install build
```

### CMake (Windows)

From a **Developer Command Prompt for VS** (or with Visual Studio / Clang-CL + Ninja configured):

```bat
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

For Ninja preset builds (as used in [windows.yml](.github/workflows/windows.yml)), run:

```bat
cmake --preset ninja-release-x64
cmake --build --preset ninja-build-release-x64 --target dolphin-emu
```

### Arch Linux (`PKGBUILD`)

A [`PKGBUILD`](PKGBUILD) is included at the repository root for building and installing `dolphin-extra-git` and `dolphin-extra-tool-git` with `makepkg`:

```sh
makepkg -si
```

Set `OPTIMIZE=on` to enable the Clang-based optimized build:

```sh
OPTIMIZE=on makepkg -si
```

### Flatpak

Dolphin Extra publishes an OSTree Flatpak repository to GitHub Pages via [Flatter](docs/flatter.md), as well as `.flatpak` bundles on the [releases page](https://github.com/sharath-5br2r/Dolphin-Extra/releases).

To install from the Flatpak repository:

```sh
flatpak remote-add --if-not-exists dolphin-extra https://sharath-5br2r.github.io/Dolphin-Extra/index.flatpakrepo
flatpak install dolphin-extra org.DolphinEmu.dolphin-emu
```

## Fork attributions

Dolphin Extra tracks and incorporates work from these downstream repositories:

- [DolphinCS](https://github.com/JoeysRetroHandhelds/DolphinCS)
- [Better Wii Menu DE](https://github.com/Gavin-S-Dev/Better-Wii-Menu-DE)
- [Dolphin CloudSync](https://github.com/gdiazbanuelos/dolphin-cloudsync)
- [Project+ Dolphin](https://github.com/Project-Plus-Development-Team/Project-Plus-Dolphin)
- [PrimeHack](https://github.com/shiiion/dolphin)
- [ilyalissoboi/dolphin](https://github.com/ilyalissoboi/dolphin)

Dolphin Extra is unofficial and is not affiliated with the Dolphin Emulator project. Dolphin and the included fork contributions retain their respective licenses and notices. The entire merging of these patches and CI enhancements is performed with AI assistance.

## Source fork readmes and guides

The sections below preserve source project descriptions and guides for attribution. Each is collapsed so the Dolphin Extra overview stays at the top.

<details>
<summary>ilyalissoboi/dolphin source fork</summary>

Dolphin Extra also tracks the [ilyalissoboi/dolphin](https://github.com/ilyalissoboi/dolphin) downstream repository as a source fork.

</details>

<details>
<summary>Dolphin CloudSync source README</summary>

# Dolphin CloudSync - GameCube and Wii Cloud Saves

This fork adds automatic cloud save syncing via [rclone](https://rclone.org/). Saves are automatically pushed to the cloud after each in-game save and pulled down before each game launch.

| Cloud Saves Menu Icon | Cloud Saves settings pane |
|:---:|:---:|
| ![](docs/cloudsaves.png) | ![](docs/cloudsavessettings.png) |

### How it works

- **On game launch** — Dolphin checks your configured cloud remote for any save newer than your local copy and downloads it before the game loads
- **On in-game save** — Dolphin silently pushes the updated save file to the cloud in the background
- Saves are organized as: `{Remote}/Dolphin Cloud Saves/{Game Title} ({Game ID})/`

</details>

<details>
<summary>Project+ Dolphin source README and build guide</summary>

Dolphin is an emulator for running GameCube and Wii games on Windows,
Linux, macOS, and recent Android devices. It's licensed under the terms
of the GNU General Public License, version 2 or later (GPLv2+).

Please read the [FAQ](https://dolphin-emu.org/docs/faq/) before using Dolphin.

## System Requirements

### Desktop

* OS
    * Windows (10 1903 or higher).
    * Linux.
    * macOS (11.0 Big Sur or higher).
    * Unix-like systems other than Linux are not officially supported but might work.
* Processor
    * A CPU with SSE2 support.
    * A modern CPU (3 GHz and Dual Core, not older than 2008) is highly recommended.
* Graphics
    * A reasonably modern graphics card (Direct3D 11.1 / OpenGL 3.3).
    * A graphics card that supports Direct3D 11.1 / OpenGL 4.4 is recommended.

### Android

* OS
    * Android (7.0 Nougat or higher).
* Processor
    * A processor with support for 64-bit applications (either ARMv8 or x86-64).
* Graphics
    * A graphics processor that supports OpenGL ES 3.0 or higher. Performance varies heavily with [driver quality](https://dolphin-emu.org/blog/2013/09/26/dolphin-emulator-and-opengl-drivers-hall-fameshame/).
    * A graphics processor that supports standard desktop OpenGL features is recommended for best performance.

Dolphin can only be installed on devices that satisfy the above requirements. Attempting to install on an unsupported device will fail and display an error message.

## Building for Windows

Use the solution file `Source/dolphin-emu.sln` to build Dolphin on Windows.
Dolphin targets the latest MSVC shipped with Visual Studio or Build Tools.
Other compilers might be able to build Dolphin on Windows but have not been
tested and are not recommended to be used. Git and latest Windows SDK must be
installed when building.

Make sure to pull submodules before building:
```sh
git submodule update --init --recursive
```

The "Release" solution configuration includes performance optimizations for the best user experience but complicates debugging Dolphin.
The "Debug" solution configuration is significantly slower, more verbose and less permissive but makes debugging Dolphin easier.

## Building for Linux and macOS

Dolphin requires [CMake](https://cmake.org/) for systems other than Windows.
You need a recent version of GCC or Clang with decent c++20 support. CMake will
inform you if your compiler is too old.
Many libraries are bundled with Dolphin and used if they're not installed on
your system. CMake will inform you if a bundled library is used or if you need
to install any missing packages yourself. You may refer to the [wiki](https://github.com/dolphin-emu/dolphin/wiki/Building-for-Linux) for more information.

Make sure to pull submodules before building:
```sh
git submodule update --init --recursive
```

### macOS Build Steps:

A binary supporting a single architecture can be built using the following steps:

1. `mkdir build`
2. `cd build`
3. `cmake ..`
4. `make -j $(sysctl -n hw.logicalcpu)`

An application bundle will be created in `./Binaries`.

A script is also provided to build universal binaries supporting both x64 and ARM in the same
application bundle using the following steps:

1. `mkdir build`
2. `cd build`
3. `python ../BuildMacOSUniversalBinary.py`
4. Universal binaries will be available in the `universal` folder

Doing this is more complex as it requires installation of library dependencies for both x64 and ARM (or universal library
equivalents) and may require specifying additional arguments to point to relevant library locations.
Execute BuildMacOSUniversalBinary.py --help for more details.

### Linux Global Build Steps:

To install to your system.

1. `mkdir build`
2. `cd build`
3. `cmake ..`
4. `make -j $(nproc)`
5. `sudo make install`

### Linux Local Build Steps:

Useful for development as root access is not required.

1. `mkdir Build`
2. `cd Build`
3. `cmake .. -DLINUX_LOCAL_DEV=true`
4. `make -j $(nproc)`
5. `ln -s ../../Data/Sys Binaries/`

### Linux Portable Build Steps:

Can be stored on external storage and used on different Linux systems.
Or useful for having multiple distinct Dolphin setups for testing/development/TAS.

1. `mkdir Build`
2. `cd Build`
3. `cmake .. -DLINUX_LOCAL_DEV=true`
4. `make -j $(nproc)`
5. `cp -r ../Data/Sys/ ../Data/user/ ../Data/portable.txt Binaries/`


### Linux AppImage Build Steps:

Used for distribution of Project+ builds.

1. `mkdir Build`
2. `cd Build`
3. `cmake .. -DLINUX_LOCAL_DEV=true -DCMAKE_INSTALL_PREFIX=/usr -GNinja`
4. `../BuildLinuxAppImage.sh`

## Building for Android

These instructions assume familiarity with Android development. If you do not have an
Android dev environment set up, see [AndroidSetup.md](AndroidSetup.md).

Make sure to pull submodules before building:
```sh
git submodule update --init --recursive
```

If using Android Studio, import the Gradle project located in `./Source/Android`.

Android apps are compiled using a build system called Gradle. Dolphin's native component,
however, is compiled using CMake. The Gradle script will attempt to run a CMake build
automatically while building the Java code.

## Uninstalling

On Windows, simply remove the extracted directory, unless it was installed with the NSIS installer,
in which case you can uninstall Dolphin like any other Windows application.

Linux users can run `cat install_manifest.txt | xargs -d '\n' rm` as root from the build directory
to uninstall Dolphin from their system.

macOS users can simply delete Dolphin.app to uninstall it.

Additionally, you'll want to remove the global user directory if you don't plan on reinstalling Dolphin.

## Command Line Usage

```
Usage: Dolphin.exe [options]... [FILE]...

Options:
  --version             show program's version number and exit
  -h, --help            show this help message and exit
  -u USER, --user=USER  User folder path
  -m MOVIE, --movie=MOVIE
                        Play a movie file
  -e <file>, --exec=<file>
                        Load the specified file
  -n <16-character ASCII title ID>, --nand_title=<16-character ASCII title ID>
                        Launch a NAND title
  -C <System>.<Section>.<Key>=<Value>, --config=<System>.<Section>.<Key>=<Value>
                        Set a configuration option
  -s <file>, --save_state=<file>
                        Load the initial save state
  -d, --debugger        Show the debugger pane and additional View menu options
  -l, --logger          Open the logger
  -b, --batch           Run Dolphin without the user interface (Requires
                        --exec or --nand-title)
  -c, --confirm         Set Confirm on Stop
  -v VIDEO_BACKEND, --video_backend=VIDEO_BACKEND
                        Specify a video backend
  -a AUDIO_EMULATION, --audio_emulation=AUDIO_EMULATION
                        Choose audio emulation from [HLE|LLE]
```

Available DSP emulation engines are HLE (High Level Emulation) and
LLE (Low Level Emulation). HLE is faster but less accurate whereas
LLE is slower but close to perfect. Note that LLE has two submodes (Interpreter and Recompiler)
but they cannot be selected from the command line.

Available video backends are "D3D" and "D3D12" (they are only available on Windows), "OGL", and "Vulkan".
There's also "Null", which will not render anything, and
"Software Renderer", which uses the CPU for rendering and
is intended for debugging purposes only.

## DolphinTool Usage
```
usage: dolphin-tool COMMAND -h

commands supported: [convert, verify, header, extract]
```

```
Usage: convert [options]... [FILE]...

Options:
  -h, --help            show this help message and exit
  -u USER, --user=USER  User folder path, required for temporary processing
                        files. Will be automatically created if this option is
                        not set.
  -i FILE, --input=FILE
                        Path to disc image FILE.
  -o FILE, --output=FILE
                        Path to the destination FILE.
  -f rvz|iso|gcz|wia, --format=rvz|iso|gcz|wia
                        Container format to use. Default is RVZ.
  -s, --scrub           Scrub junk data as part of conversion.
  -b BLOCK_SIZE, --block_size=BLOCK_SIZE
                        Block size for GCZ/WIA/RVZ formats, as an integer.
                        Suggested value for RVZ: 131072 (128 KiB)
  -c none|zstd|bzip2|lzma|lzma2, --compression=none|zstd|bzip2|lzma|lzma2
                        Compression method to use when converting to WIA/RVZ.
                        Suggested value for RVZ: zstd
  -l COMPRESSION_LEVEL, --compression_level=COMPRESSION_LEVEL
                        Level of compression for the selected method. Ignored
                        if 'none'. Suggested value for zstd: 5
```

```
Usage: verify [options]...

Options:
  -h, --help            show this help message and exit
  -u USER, --user=USER  User folder path, required for temporary processing
                        files. Will be automatically created if this option is
                        not set.
  -i FILE, --input=FILE
                        Path to input file.
  -a crc32|md5|sha1|rchash, --algorithm=crc32|md5|sha1|rchash
                        Optional. Compute and print the digest using the
                        selected algorithm, then exit.
```

```
Usage: header [options]...

Options:
  -h, --help            show this help message and exit
  -i FILE, --input=FILE
                        Path to disc image FILE.
  -b, --block_size      Optional. Print the block size of GCZ/WIA/RVZ formats,
then exit.
  -c, --compression     Optional. Print the compression method of GCZ/WIA/RVZ
                        formats, then exit.
  -l, --compression_level
                        Optional. Print the level of compression for WIA/RVZ
                        formats, then exit.
```

1. [Download the latest Windows build](https://github.com/sharath-5br2r/Dolphin-Extra/releases/latest).
2. Extract the entire ZIP into a writable folder. Keep the included files together.
3. Run `dolphin-emu.exe`.
4. Open the Wii Menu from your library. If it is missing, follow the region setup prompt.
5. Add your game folder and configure your Wii Remote in Dolphin's settings.

Options:
  -h, --help            show this help message and exit
  -i FILE, --input=FILE
                        Path to disc image FILE.
  -o FOLDER, --output=FOLDER
                        Path to the destination FOLDER.
  -p PARTITION, --partition=PARTITION
                        Which specific partition you want to extract.
  -s SINGLE, --single=SINGLE
                        Which specific file/directory you want to extract.
  -l, --list            List all files in volume/partition. Will print the
                        directory/file specified with --single if defined.
  -q, --quiet           Mute all messages except for errors.
  -g, --gameonly        Only extracts the DATA partition.
```

</details>

<details>
<summary>DolphinCS source README</summary>
DolphinCS is an unofficial fork of [Dolphin](https://github.com/dolphin-emu/dolphin), the
GameCube/Wii emulator. It is **not affiliated with the Dolphin Emulator project**.

The only thing this fork changes is **where Dolphin stores its user data on Android**. Everything
else is identical to upstream Dolphin.

AI was used for the entire project.

## What's different

A settings toggle lets you choose where Dolphin's user data (settings, saves, game paths, etc.)
lives:

- **Scoped Storage** (default, same as official Dolphin)
- **Internal Storage** (`/sdcard/dolphin-emu`)
- **SD Card**, if a removable card is detected

Switching locations offers to migrate your existing data to the new location automatically.

Nothing else is added, removed, or changed.

## Releases

Releases here are built automatically whenever Dolphin publishes a new stable release. This fork
tracks upstream Dolphin's release tags, not individual commits or dev builds. See the
[Releases page](https://github.com/JoeysRetroHandhelds/DolphinCS/releases) for builds.

## License

DolphinCS is licensed under the GNU GPL version 2 (or any later version), same as upstream
Dolphin. See [COPYING](COPYING) for the full license text.

</details>

<details>
<summary>Better Wii Menu DE source README</summary>

A custom Dolphin build that lets disc image files (.rvz, .iso, .wbfs, .gcz, .ciso, .wia) work as channels on the Wii System Menu.

Switching between games has never been easier!
### Features

- Automatically syncs users' Dolphin game library with the Wii Menu

- Switching between games is now possible with only the Wii Remote

- Right-click or Hold(Android) any game in the Dolphin menu to manually add/remove games from the Wii Menu

- Visually replicates the same experiences as if game files are .wad in Wii Menu

### How to use

#### Desktop

1. Extract the zip
2. Run `BetterWiiMenuDE.exe`
3. Load up the Wii Menu or head straight into a game and enjoy easier game switching!

#### Android

1. Install the APK
2. Open Dolphin
3. Load up the Wii Menu or head straight into a game and enjoy easier game switching!

</details>
