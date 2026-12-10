# Frequently asked questions

## Is this an emulator?

No. The Builder statically recompiles the game's PowerPC code into C++ on your computer and compiles it for the Quest's ARM64 processor. A native runtime re-implements the Wii U system services, and the graphics commands are translated to Vulkan. The result is a native Android program.

## Is it legal?

The repository contains no Nintendo code or assets, and the Builder only works with a game you dumped from your own console. See [Why this project is legal](../README.md#why-this-project-is-legal). This is not legal advice, and laws differ between countries.

## Can you send me the game files, or a ready APK?

No. The project never distributes game files or anything built from them, and you should not share yours. The launcher APK in the releases contains only the project's own code and open-source libraries; the game library is built on your computer.

## Which headsets are supported?

Meta Quest 3 and Quest 3S. Quest 2 and Quest Pro are not supported: the port is tuned for the Snapdragon XR2 Gen 2 and has not been tested on older chips. PC VR headsets are not supported either.

## Which versions of the game work?

Only the **European** game, base **v16** plus update **288**. The VR hooks exist only for that version. The US and Japanese versions are not supported on the Quest. See [VersionDb](../VersionDb.md).

## Do I need to keep the headset connected to play?

No. The cable is only needed to install and to apply updates that need your computer. Runtime updates come over Wi-Fi.

## Where are my saves? Are they safe?

Saves live on the headset in the app's folder. The Builder backs them up to `quest-backups/` before every installation and keeps the ten most recent backups. **Uninstalling the app deletes the saves on the headset**, so make a backup with the Builder first. See [Backups and restoring saves](INSTALL.md#backups-and-restoring-saves).

## Can I play online?

Yes, on the community server, with other SplatQuest players. Nintendo's servers are gone; see [Online play](ONLINE.md).

## How is it related to SplatPC?

SplatQuest started as a branch of the [SplatPC PC port](https://github.com/PC-PORTERS/SplatPC-Splatoon-Native-PC-Port) and shares its recompiler and much of its runtime. It is now a separate project that targets only the Quest. Questions about the Quest version go to this repository.

## How can I help?

Report bugs with logs, test on your headset, or contribute code: see [Contributing](../CONTRIBUTING.md).
