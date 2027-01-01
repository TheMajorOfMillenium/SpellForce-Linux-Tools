# SpellForce 1 Mod Launcher for Linux

This is a separate native Qt 6 application for selecting and launching mods for
SpellForce Platinum Edition. It does not modify or depend on Dragon UnPACKer.

The Mod Loader scans valid mod folders under the game's `mod/` directory and
the Steam Workshop content directory for app 39540. A valid mod contains
`assets.pak`, with optional `data.cff` and `script/assets.lua`. Select mods,
order the active list from first to last, and press **Apply**. **Launch game**
applies the list and starts `SpellForce.exe` through the installed Proton tool.

Workshop subscriptions are managed through Steam. The Steam Workshop tab opens
the Workshop page and the installed content folder; press **Refresh** in the
Mod Loader after Steam downloads a mod. Item titles are not present in the
downloaded folders, so Workshop entries appear by numeric item ID. Uploading,
editing, and deleting Workshop items are not implemented in this Linux port.

## Requirements

- Linux with Qt 6 Widgets development files
- `qmake6`, a C++17 compiler, and `make`
- SpellForce Platinum Edition installed in a Steam library
- Proton installed and selected for SpellForce in Steam to use **Launch game**

## Run

```sh
./run.sh
```

The launcher finds the standard Steam library automatically. Use **Choose…**
if the game is installed in another location. It writes the selected mod list
to `mod/config.des` in the game folder, which is the format used by the
original launcher.

## Build and install

```sh
./build.sh
./install-user.sh
```

The installation places the executable in `~/.local/bin`, adds a desktop
entry, and installs the launcher icon in the hicolor icon theme.

## AppImage and GitHub releases

With `linuxdeploy` and `linuxdeploy-plugin-qt` on `PATH`, and
`LDAI_RUNTIME_FILE` set to the AppImage type 2 runtime file, run
`./package-appimage.sh` to create
`dist/SpellForceModLauncher-Linux-x86_64.AppImage`. GitHub Actions builds the
same file on Ubuntu 22.04 and attaches it to releases created from `v*` tags.
Push a tag such as `v0.1.0` to have GitHub Actions create the release and
upload the AppImage.
The AppImage still uses the host Steam installation, game files, and Proton
installation to find mods and launch SpellForce. Local builds inherit the
minimum glibc requirement of the machine's Qt dependencies; use the Ubuntu
22.04 workflow build for wider compatibility.

## Notes

The mod folder structure and load order follow the included Mod Launcher
ReadMe. The native app reads local Linux paths and records Proton-compatible
`Z:\...` paths in `mod/config.des`, so it can discover Steam Workshop files in
the Linux Steam library without asking Wine to browse them. Installed mod
entries reference their matching available mod by its numeric `ID`, as
expected by the original launcher.
