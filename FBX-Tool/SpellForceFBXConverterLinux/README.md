# SpellForce FBX Tool for Linux

Separate Linux desktop and command-line tool for SpellForce 1 mesh and animation conversion.

The initial implementation targets the six workflows documented by the supplied converter: `.msb` mesh export, `.msb` + matching `.bor` rigged mesh export, `.bor` + `.bob` animation export, and FBX import as a static mesh, rigged mesh, or animation.

## Build

Requirements: Qt 6 Widgets development files, qmake6, a C++17 compiler, and make.

```sh
./build.sh
./run.sh
```

## AppImage release

The included GitHub Actions workflow builds the AppImage on Ubuntu 22.04. Run the workflow manually to download an artifact, or push a `v*` tag to create or update a GitHub release with the AppImage.

## Use

Drop files into the window, or choose them with **Add files…**. Select matching `.msb` and `.bor` files together for a rigged mesh export. Select one `.bor` with one or more matching `.bob` files to export animations.

The command-line interface accepts the same file groups:

```sh
./run.sh mesh.msb
./run.sh --invert-uv mesh.msb
./run.sh creature.msb creature.bor
./run.sh creature.bor idle.bob
./run.sh model.fbx
```

Outputs are written beside their input files. Importing a rigged FBX writes `.msb`, `.bor`, `.msb2`, and `.bsi`; rename `.msb2` to `.msb` when placing it in `skinning/b20`, as the game expects.

## FBX reader

FBX input is handled by [ufbx](https://github.com/ufbx/ufbx), included under `third_party/ufbx` with its MIT license. The output writer creates FBX 7.4 ASCII files.

This is an early independent port. Complex materials, uncommon FBX animation features, and rigs that exceed SpellForce's per-batch bone limit may need adjustment in a later revision.
