# SpellForce CFF Tool

A standalone Qt 6 application for working with SpellForce 1 `GameData.cff` databases on Linux. It includes a desktop interface and a command line interface.

## Desktop

Open a CFF file to see its chunks. Export all chunks or clear **Export all chunks** and select one. Export XML to edit records in a text editor, or export raw bytes. Import into the open database and choose a destination file. To create a mod difference, open the base database and choose **Create diff**, then select the modified database and output path.

## Command line

```sh
./run.sh l /path/to/GameData.cff
./run.sh u /path/to/GameData.cff a
./run.sh u /path/to/GameData.cff t2002
./run.sh u /path/to/GameData.cff a export_raw --dir /path/to/raw
./run.sh p /path/to/edited.cff a --dir /path/to/GameData.cff.data
./run.sh p /path/to/edited.cff a --raw --dir /path/to/raw
./run.sh d /path/to/base.cff /path/to/edited.cff /path/to/data.cff
```

Selectors are `a` for all, `iN` for an index, `tN` for a type ID, and `nName` for a name. The default export and import directory is `FILE.cff.data`. Without an output path, diff writes `MODIFIED.cff.data/output.cff`. Packing replaces matching chunks in an existing destination or creates a new database. Writes to database files use an atomic save.

XML exports include a generated DTD. Raw exports include a manifest containing chunk metadata. Keep it with the raw files when creating a database from them.

## Format support

The XML codecs cover the 49 table types and versions in the supplied SpellForce Platinum database. Other versions and unknown types can be listed, exported raw, and repacked. Text uses Windows code pages, including CP1251 and CP1250 for the corresponding language tables. The tool rejects text that cannot fit or be encoded.

Diffs contain changed records and complete groups for tables that use grouped records. The tool includes count repair for item graphics and item and unit spells. Game behavior with every possible mod combination has not been verified. Keep a backup of your original database and check the resulting mod in the game before distributing it.

## Build

Install Qt 6 Widgets development files, `qmake6`, a C++17 compiler, and make. Linux systems with glibc provide the required iconv functions.

```sh
./build.sh
./run.sh
```

## AppImage

The GitHub Actions workflow builds an x86-64 AppImage on Ubuntu 24.04. Run it manually to download an artifact, or push a `v*` tag to publish a release. To package locally, install linuxdeploy and its Qt plugin and set `LDAI_RUNTIME_FILE` to an AppImage type 2 runtime file, then run `./package-appimage.sh`. Set `LINUXDEPLOY` and `QMAKE` if needed.

No game database or Windows executable is included. This is an independent Linux implementation. The [Tirganach](https://github.com/krateng/tirganach) project helped establish the CFF container layout. See [third party notices](THIRD_PARTY_NOTICES.md).
