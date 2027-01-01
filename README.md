# SpellForce-Linux-Tools
Native Linux modding utilities for SpellForce 1.61.

# SpellForce Linux Tools

![Platform](https://img.shields.io/badge/Platform-Linux-blue)
![Architecture](https://img.shields.io/badge/Architecture-x86__64-orange)
![Distribution](https://img.shields.io/badge/Distribution-AppImage-green)
![SpellForce](https://img.shields.io/badge/SpellForce-1.61-red)
![Status](https://img.shields.io/badge/Status-Experimental-yellow)

## About

SpellForce Linux Tools is an unofficial collection of native Linux modding utilities for SpellForce: Platinum Edition (version 1.61).

The project aims to make the existing SpellForce modding ecosystem accessible to Linux users without requiring Windows or Wine to operate the modding utilities themselves.

The tools have been reimplemented using format research, reverse engineering and existing open-source resources where applicable. They also feature graphical user interfaces, providing an alternative to the original command-line utilities.

## Available tools

| Application | Description |
|---|---|
| SpellForce CFF Tool | CFF data management, XML and raw data import/export, and difference generation. |
| SpellForce FBX Tool | Conversion between supported SpellForce model formats and FBX. |
| SpellForce PAK Tool | Browsing, packing and unpacking SpellForce PAK archives. |
| SpellForce Mod Launcher | Mod management, load order configuration and launching modifications for SpellForce 1.61. |

All four applications are distributed as individual AppImages.

## Downloads

Precompiled binaries are available on the [Releases page](https://github.com/TheMajorOfMillenium/SpellForce-Linux-Tools/releases).

Download only the applications you need. Each tool can be used independently.

## Installation

1. Download the desired AppImage from the Releases page.
2. Open the file properties in your Linux file manager.
3. Enable executable permissions.
4. Launch the application.

Alternatively, executable permissions can be granted through the terminal:

```bash
chmod +x *.AppImage
```

Some distributions may require additional FUSE compatibility libraries to run AppImages.

## System requirements

- Linux x86-64
- Ubuntu 22.04 LTS or a compatible Linux distribution
- A legitimate Steam installation of SpellForce: Platinum Edition, version 1.61, for the intended modding workflow
- Sufficient storage space for extracted and modified game assets

Ubuntu 22.04 LTS was selected as the build baseline to provide broad compatibility across Linux distributions.

## Compatibility and testing

| Environment | Status |
|---|---|
| CachyOS | Development environment |
| Ubuntu | All four applications successfully launched |
| Other Linux distributions | Not verified |

The mod launcher has been successfully tested with SpellForce modifications.

The CFF and FBX utilities require further functional testing. Successful application startup does not guarantee complete format compatibility or correct conversion results.

Always back up your original game files and modding projects before using experimental tools.

## Source code

The source code for each application is available in its respective directory within this repository.

The individual project directories contain their own documentation, build files and applicable licensing information.

Source code is provided for transparency, modification, research and community development. Successful compilation and reproducibility across different environments are not guaranteed.

## Project philosophy

SpellForce continues to receive community-created content, modifications and entirely new campaigns many years after its original release.

This project was created to ensure that Linux users can participate in that community without unnecessary dependencies on Windows-based modding utilities.

The project does not attempt to port or replace the original SpellForce game executable. The game itself can be played through existing compatibility solutions such as Wine and Proton.

## Credits and licensing

Credit goes to the original SpellForce developers, the developers of the official modding utilities, the SpellForce modding community and the open-source projects that contributed to format research and implementation.

Special acknowledgements:

- [Dragon UnPACKer](https://www.elberethzone.net/) – SpellForce archive codec reference and incorporated code, subject to MPL 2.0.
- [Tirganach](https://github.com/krateng/tirganach) by Johannes Krattenmacher – CFF format reference.
- [7-Zip](https://www.7-zip.org/) – Fallback archive handling.

Refer to the individual LICENSE and THIRD_PARTY_NOTICES files for applicable licensing terms and third-party acknowledgements.

## Disclaimer

This is an independent, unofficial community project. It is not affiliated with, sponsored by or endorsed by THQ Nordic or the original SpellForce developers.

The software is provided as-is, without warranties or guarantees of functionality, compatibility, accuracy or reproducibility, to the extent permitted by applicable law.

These applications were developed primarily within the author's own Linux environment. Functionality on other systems is not guaranteed.

No commitment is made regarding technical support, maintenance, bug fixes or future updates.

Use these tools at your own discretion.

---

**Made for the SpellForce community and Linux users.**

Happy modding! 🐧
