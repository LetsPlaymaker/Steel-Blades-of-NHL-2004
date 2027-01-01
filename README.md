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

1. Download `Steel-Blades-of-NHL-2004-v1.1.3-windows-x64.zip` from the [Releases](../../releases)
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
| NHL 2004 **version 1.04 without copy protection** | `nhl2004.exe` of version 1.04: the file itself or a .zip that contains it |

You also need the game's **serial number** (20 characters, from the box or the manual).

**NHL 2004 version 1.04 (`nhl2004.exe`)**: The original disc version uses SafeDisc, which Windows 10
and 11 no longer support, so the discs alone are not enough. The launcher needs a version 1.04
executable that runs without it. This project does not include, link to or help find one.

### Optional: NHL 2005, NHL 06 and NHL 07

NHL 2005, NHL 06 and NHL 07 (PC) run on the same engine. If you also put their disc images into DISCS,
the launcher takes from them what NHL 2004 lacks (nothing of these games is included either). Each one
is optional; any combination works:

| File | What it adds |
|---|---|
| NHL 2005 **disc 2** as ISO or BIN/CUE (volume name `NHL 2005 DISC 2`) | about 300 player photos for players without one, the 2004/05 rosters |
| NHL 2005 **disc 1** as ISO or BIN/CUE (volume name `NHL 2005 DISC 1`, together with disc 2) | about 30 jerseys of 2004/05 (national teams, German clubs, Anaheim), the goalie masks and 3D faces of 2004/05, HD centre ice of 2004/05 |
| NHL 06 as an ISO image (volume name `NHL06`) | over 100 extra jerseys (vintage, national teams, European clubs) with menu previews, the 2005/06 rosters, goalie masks, 3D faces |
| NHL 07 as an ISO image (volume name `NHL07`, US or European DVD) | about 90 more player photos, about 40 jerseys (Anaheim's 2006 "Ducks" set, European clubs' 2006/07 designs), the 2006/07 rosters with Anaheim's new 2006 logo (centre ice, puck, menus), goalie masks, 3D faces |

One NHL 07 DVD is enough: the US and the European DVD carry the same game data. With all of them a team has
up to 15 jerseys (NHL 2004 stopped at 10); imported ones show their source game, e.g. "Vintage 8 (NHL 06)".

EA's own roster updates can go into `DISCS` too, as they were released (the zip or the file inside):

| File | What it adds |
|---|---|
| NHL 2004 roster update (`NHL2004MarRoster.zip` or the `.ros`; December to March, the latest is used) | a season of its own, "2003/04 update": trades up to the March 2004 deadline, over 100 rookies and call-ups |
| NHL 2005 roster update (`db.viv`, October 2004) | the 2004/05 rosters with the summer 2004 signings |

Each game came out before that season's rookies had joined the players' union. Steel Blades adds the top rookies
it lacks from the next game, with their data from there: Crosby, Ovechkin, Phaneuf, Vanek, Prucha, Carter,
Richards, Lundqvist, Steen and Jussi Jokinen in 2005/06, Kopitar in 2006/07.

Each season also brings the career statistics of its own game, matched to its players (the game shows the
seasons up to 2002/03, as it believes it is 2003/04). The announcer (Jim Hughson) says the names he recorded
for NHL 2004 and, with NHL 06 among the sources, for NHL 06. That covers every dressed player of 2004/05,
all but five of 2005/06 (Crosby and Ovechkin among them) and 85 % of 2006/07. Other players are called by
their surname when he recorded it, or stay unnamed. NHL 07 has those names, but in another announcer's voice.
NHL 04 Classic · Advanced → Commentary shows, for the chosen season, who is named and who is not. There you also
pick the arena announcer: NHL 2004's, **German (NHL 06/07)** (announcements, numbers and over 3300 names in German)
or **English (NHL 06/07)** (NHL 2004's own announcer with about 2100 more names, Crosby and Ovechkin among them).

Choose the roster season under NHL 04 Classic · Advanced → Rosters (2003/04 original, 2003/04 update, 2004/05, 2005/06, 2006/07);
it applies to both games. Each season keeps its own saved games, because a saved season refers to the
players of its roster. Goalies wear the masks of the season: 2004/05, 2005/06 and 2006/07 those of NHL 2005,
NHL 06 and NHL 07 (about 60 goalies without a mask of their own in NHL 2004 get one).
Players without their own 3D face in NHL 2004 get the one from NHL 2005, NHL 06 or NHL 07, matched by name
(about 400 per season, including NHL 2004 players who only had a generic head). The face is converted
onto one of NHL 2004's head models, so the head shape is the same for all of them.

The same discs bring their EA Trax menu songs (NHL 2005: 9, NHL 06: 13, NHL 07: 17). Pick the soundtrack
under Advanced → Soundtrack: NHL 2004's own, one of the others, or all of them; skip through the songs in
the game's EA Trax player. The soundtrack is the menu music: during a match (intro, stoppages, goals) the
arena plays NHL 2004's own clips.

## Requirements

- Windows 10 or 11, 64-bit. No .NET installation and no administrator rights needed.
- A graphics card with Direct3D 9 (any PC from the last 15 years). On the development PC the game
  ran at 160 fps and more in 4K.
- About 1.5 GB free in the launcher's folder (about 2 GB with the NHL 05/06/07 extras).

## Portable

Everything stays in the launcher's folder: the built game (`work\`), settings, saved games and logs.
Your Documents folder is not touched. The only thing outside: the game keeps a few of its own
options in the registry under `HKEY_CURRENT_USER\Software` (as it always did), no administrator rights needed.
**Delete the folder to remove everything.**

## Reporting problems

Please open an issue on the [Issues](../../issues/new/choose) page and attach the **log** of the
session: press **Log** on the launcher's settings page (it opens the log of the game you played last),
or take `steelblades-d3d8.log` from `work\profiles\classic\game\` (NHL 04 Classic) or
`work\profiles\steelblades\game\` (Steel Blades). If the game crashed, the log ends with `crash:` lines
that show where. Errors of the menu's scripts are in it as `script error:` lines. Also tell us what you did just before, your Windows version, graphics card and
screen resolution, and which pad you use.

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
bash tools/release/make-release.sh 1.1.3    # Git Bash: builds d3d8.dll and the launcher package
```

The package lands in `release/`. For development: `src/native/d3d8/build.cmd` builds the renderer
into `work/build/d3d8`, `dotnet build SteelBlades.slnx` the launcher, the core and the
command-line tool (`steelblades inventory | install | profile | verify | launch | probe`). A
development checkout reads `steelblades.local.json` in the repository root
(`{ "sourceFolder": "DISCS", "workspace": "work", "serial": "…" }`, never committed).

Nothing from the game may ever be committed: no disc images, executables, game data or extracted
files (`.gitignore` keeps them out).
