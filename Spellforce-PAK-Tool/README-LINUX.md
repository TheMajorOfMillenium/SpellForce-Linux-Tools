# SpellForce PAK Tool

This is a native Qt 6 desktop app for Linux, based on the archive reader from
Dragon UnPACKer. It browses archive contents, filters by path, extracts all or
selected entries, and can open an extracted file with the desktop application's
default handler. SpellForce 1 MPF4 PAK files are read directly.

## Requirements

- Linux with Qt 6 Widgets development files
- `qmake6`, a C++17 compiler, and `make`
- A `7z`, `7zz`, or `7za` command for archive formats other than SpellForce MPF4

The frontend does not need Wine, Python, or GTK. It uses its native SpellForce
reader for MPF4 PAKs and delegates other archive formats to the installed
7-Zip command. The Windows edition's other proprietary game format drivers,
conversion plugins, and HyperRipper scanner are not implemented in this Linux
edition.

## Build and run

```sh
./run.sh
```

The launcher builds the Qt application on first run. Pass an archive path to
open it immediately:

```sh
./run.sh /path/to/SpellForce.pak
```

Use the terminal mode to list or extract without opening a window:

```sh
./run.sh --list /path/to/SpellForce.pak
./run.sh /path/to/SpellForce.pak --extract-to ./extracted
./run.sh /path/to/SpellForce.pak --extract-to ./extracted "data/file.bin"
```

## Pack a SpellForce mod folder

Choose **Archive → Pack folder…** in the Qt window, or run:

```sh
./run.sh --pack /path/to/MyMod
./run.sh --pack /path/to/MyMod --notable
# The original Filepacker spelling is accepted too:
./run.sh /path/to/MyMod -notable
```

The packer writes `MyMod.pak` next to the selected folder. By default it also
writes `assets.lua` inside the folder. `--notable` suppresses that script. A
folder should contain the mod's asset directories, such as `animation`, `mesh`,
and `sound/speech/battle`. The PAK is padded to the format's 4 KiB boundary.

Terminal extraction skips files that already exist in the destination. The GUI
does the same. Absolute paths, parent-directory traversal, and symbolic or hard
links from an archive are rejected before extraction.

## Install for the current user

```sh
./install-user.sh
```

This builds the Qt application, installs it under `~/.local/bin`, and adds a
desktop application entry. Add `~/.local/bin` to `PATH` if your desktop session
does not already include it.

## AppImage and GitHub releases

An AppImage can be built with `./package-appimage.sh` when `linuxdeploy`,
`linuxdeploy-plugin-qt`, and the AppImage type 2 runtime are available. Set
`LINUXDEPLOY` to the deploy tool path and `LDAI_RUNTIME_FILE` to the runtime
path. The script writes
`dist/SpellForce-PAK-Tool-Linux-x86_64.AppImage`. The GitHub Actions workflow builds
the same artifact on Ubuntu 22.04 and attaches it to releases created from
`v*` tags. To publish a release, push a tag such as `v0.4.0`; Actions creates
the GitHub release and uploads the AppImage. AppImage users still need a `7z`,
`7zz`, or `7za` command for archive formats other than SpellForce MPF4. Local
builds inherit the minimum glibc requirement of the machine's Qt dependencies;
use the Ubuntu 22.04 workflow build for wider compatibility.

## Notes about the port

The upstream archive includes an unfinished Lazarus v6 proof of concept. Its
project still targeted Win32 and its driver only returned a test interface, so
it was not a working Linux build. SpellForce PAK Tool provides a native Linux
archive browser and a folder-to-MPF4 packer ported from the supplied SpellForce
Filepacker executable. The packer uses the MPF4 layout documented by the
original Dragon UnPACKer source; other proprietary game formats remain outside
the current Linux edition.

The source project is distributed under the Mozilla Public License 2.0; see
`LICENSE`.
