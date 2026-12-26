# Steel Blades of NHL 2004

**Two games in one launcher, built from your own copy of NHL 2004 for PC**

> **Fan project. Not affiliated with or endorsed by Electronic Arts, the NHL or Konami.
> NHL 2004 is a trademark of Electronic Arts; NHL and the team names and logos are trademarks of the
> NHL and its teams. Requires your own copy of the game.**

- **NHL 04 Classic** – EA's 2003 original on today's Windows: fullscreen up to 4K, widescreen,
  60 fps and more, Xbox and PlayStation pads, repaired menus and fixed crashes.
- **Steel Blades of NHL 04** – arcade hockey in the spirit of the 8-bit classics, on NHL 2004's 3D
  engine: a side view that the camera swings into at the start of every period, every shot goes
  where the moving arrow points, and fist fights in a framed side-on close-up with POWER meters,
  player cards and a winner-takes-all penalty.

The package contains **no game files**. The launcher builds the game on your computer from your
own disc images; nothing from them leaves your computer.

![Launcher](docs/images/launcher.png)

## Getting started

1. Download `Steel-Blades-of-NHL-2004-v1.0-windows-x64.zip` from the [Releases](../../releases)
   page and unpack it into a folder you can write to (your Documents, not Program Files).
2. Put your files into the **DISCS** folder (see [Your game files](#your-game-files)).
3. Start **SteelBlades.exe**. The first page checks DISCS. Enter your serial number and press
   **BUILD THE GAME** (under a minute).
4. Press **PLAY** on *NHL 04 Classic* or *Steel Blades of NHL 04*.

The launcher speaks English and German (flags at the top right). On the first start it follows the
Windows language.

[docs/guide.md](docs/guide.md) explains the settings, the controls and the Steel Blades rules.

## Your game files

Put these into `DISCS` next to `SteelBlades.exe`. They are recognised by their content, not by
their names, and are only read, never changed:

| File | What it is |
|---|---|
| NHL 2004 disc 1 as an ISO image | volume name `NHL 2004 DISC 1` |
| NHL 2004 disc 2 as an ISO image | volume name `NHL 2004 DISC 2` |
| NHL 2004 **version 1.04 without copy protection** | `NHL-2004_NoCD_Win_EN_For-version-104.zip` *or* `NHL-2004_Patch_Win_EN_Patch-104.exe` |

You also need the game's **serial number** (20 characters, from the box or the manual).

Why a version 1.04 executable without copy protection: the retail `nhl2004.exe` is protected with
SafeDisc 2, whose driver does not run on Windows 10 or 11 any more.

## Requirements

- Windows 10 or 11, 64-bit. No .NET installation and no administrator rights needed.
- A graphics card with Direct3D 9 (any PC from the last 15 years). On the development PC the game
  ran at 160 fps and more in 4K.
- About 1.5 GB free in the launcher's folder.

## Portable

Everything stays in the launcher's folder: the built game (`work\`), settings, saved games and logs.
Your Documents folder is not touched. The only thing outside: the game keeps a few of its own
options in the registry under `HKEY_CURRENT_USER\Software` (as it always did), no administrator rights needed.
**Delete the folder to remove everything.**

## How it works

NHL 2004 is a Direct3D 8 game with an Internet Explorer–based menu. Neither works properly on
current Windows: the system's Direct3D 8 gives the game no hardware device, and the menu hangs in
the intro. Steel Blades replaces Direct3D 8 with its own implementation on Direct3D 9Ex
(`d3d8.dll` next to the game), and that DLL also carries all fixes and the Steel Blades game
mode: a camera hook, the shot arrow, the fight system and its overlays, an XInput/HID gamepad
bridge, and fixes in the game's code and menu scripts. Both games are hard-linked copies of one
base installation, so the second costs almost no disk space.

[docs/technical.md](docs/technical.md) has the details: what was broken and how it is fixed.

## Licence

MIT (`LICENSE`). See `NOTICE.md`.

## Building it

You need Windows, the [.NET 10 SDK](https://dotnet.microsoft.com/download) and Visual Studio 2022
(or its Build Tools) with the C++ x86 tools.

```bash
git clone https://github.com/LetsPlaymaker/Steel-Blades-of-NHL-2004.git
cd Steel-Blades-of-NHL-2004
bash tools/release/make-release.sh 1.0      # Git Bash: builds d3d8.dll and the launcher package
```

The package lands in `release/`. For development: `src/native/d3d8/build.cmd` builds the renderer
into `work/build/d3d8`, `dotnet build SteelBlades.slnx` the launcher, the core and the
command-line tool (`steelblades inventory | install | profile | verify | launch | probe`). A
development checkout reads `steelblades.local.json` in the repository root
(`{ "sourceFolder": "DISCS", "workspace": "work", "serial": "…" }`, never committed).

Nothing from the game may ever be committed: no disc images, executables, game data or extracted
files (`.gitignore` keeps them out).
