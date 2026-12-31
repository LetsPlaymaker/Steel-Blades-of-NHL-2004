# Player guide

## The launcher

The main page has one tile per game, each with **PLAY** and **Advanced …**. The settings on the
right (picture, controls) apply to both games and take effect at the next start. The flags at the
top right switch between English and German.

- **Setup** (under DATA, and automatically on the first start): checks the `DISCS` folder, takes
  the serial number and builds the game. Run it again after you have changed the files in DISCS.
- **Saved games** opens the folder with your seasons, dynasties, rosters and created players. Each
  game keeps its own (`work\saves\classic`, `work\saves\steelblades`).
- **Log** opens the log of the last game (`steelblades-d3d8.log`), useful when reporting a problem.
- **Rosters** (NHL 04 Classic · Advanced): besides NHL 2004's own rosters, community roster files work too. Put the
  mod's folder with its `db.viv` (and its `NHL 2004 Exh.exh`, which holds the lineups) into `DISCS`;
  it appears in the list under the folder's name, "(own roster)". Only the roster data is used: the
  game's tuning, your rules and settings, team logos and jerseys stay Steel Blades'. Faces and photos
  are matched by player name; players without a match get the default face.

When the launcher is updated, it brings both games up to date by itself at the next PLAY; your
saved games stay.

### Picture

| Setting | Meaning |
|---|---|
| Mode | **Fullscreen** (borderless, same latency as exclusive fullscreen) or **Window** |
| Resolution | **Automatic** = your monitor's resolution, or any mode of the main monitor |
| Aspect ratio | **Widescreen**: the picture keeps its height and shows more at the sides; the HUD stays in the centre. **Original 4:3 with borders** |
| Frame rate | no limit, 60, 120, 144, 165 or 240 fps. The game speed does not depend on the frame rate |
| VSync | no tearing |
| Skip intros | goes straight to the main menu (the intro movies can also be skipped with a click, Esc, Enter or A) |

The menu is scaled to the screen, its lists and text are drawn sharply at the full resolution.

### Controls

**Gamepads (Xbox and PlayStation)** – Xbox pads, pads in Xbox mode (Steam Input, 8BitDo …),
DualShock 4 and DualSense, by USB or Bluetooth, no extra tools needed. PlayStation pads use the
Xbox layout (cross = A, circle = B, square = X, triangle = Y).

| Button | With the puck | Without the puck |
|---|---|---|
| A | pass | switch player |
| X | shot | shot / goalie save |
| Y | saucer pass | poke check |
| B | deke | body check |
| RB | deke shot | charge hit |
| LT | – | hook, tie-up |
| RT | sprint | sprint |
| LB | shift | shift |
| Back | line change | line change |
| Start | pause | pause |

Everything can be changed in the game's own controller options, LT and RT included.

In the menus the left stick moves the mouse pointer, **A** clicks, **B** = Esc, **Start** = Enter,
the right stick scrolls. The D-pad goes to the game (choosing a team). Before the face-off, push
the stick (or D-pad) to the side to join a team; **A** then skips the walk-in. On the controller
screen **Start** starts the match.

A pad that is switched on after the game started works at once. The keyboard has to be moved to a
team with the arrow keys as well.

## Steel Blades of NHL 04

Arcade hockey: fast, simple, with fights that matter and the game going straight on afterwards.

- **Side view.** You play from left to right. Every period starts in the usual top-down view; before
  the first face-off the camera swings round into the side view, and the announcer calls it.
- **Shot arrow.** In front of the goal the puck is in, an arrow slides from post to post. Every shot
  goes where the arrow is at the moment you shoot – for you and for the computer. In defence,
  keep your goalie in line with the arrow.
- **Fights.** Collisions can turn into a fist fight. The view cuts to a framed side-on close-up
  (home player always on the left), with both teams' logos, a card for each fighter (photo,
  number, name, fighting rating) and five POWER dots each.

  | | |
  |---|---|
  | Punch | **A** – to the head; with the stick down: to the body |
  | Block | hold **B** – high; with the stick down: low |

  A block only works in the right height. Whoever runs out of POWER loses; when time runs out, the
  one with less POWER loses. By default only the loser goes to the penalty box for five
  minutes, so the winner's team gets a power play.
- **Arcade tempo.** Faster skating and acceleration, harder checks, no fatigue.
- **Loading screen.** Waits for a click, Enter, Space, A or Start ("Click to continue"), so you can
  read it.
- The scoreboard is see-through so it does not hide play at the top left.

### Advanced (Steel Blades)

| Setting | Choices (default in bold) |
|---|---|
| Shot arrow colour | **red**, yellow, green, blue, black |
| Scoreboard opacity | 100 %, 75 %, **55 %**, 35 % |
| Fight camera | **8-bit style** (framed side view) or NHL 2004 (the game's moving camera, with meters) |
| Tempo | as in NHL 2004, **Arcade**, Turbo |
| Fights | off, **as in NHL 2004**, more often, very often |
| Computer opponent in a fight | easy, **medium**, hard, brutal |
| Penalty after a fight | both 5 minutes (as in NHL 2004), **only the loser**, none |
| Period length | **5**, 8, 10, 15, 20 minutes |
| Other penalties | none, **few**, normal, strict |
| Tie after regulation | overtime until a goal, **shootout**, overtime then shootout, one overtime 4 on 4 or 5 on 5, none |
| Offside, Icing | on / off (**off**) |

The rules are set when the game setup screen opens; NHL 04 Classic is not affected by any of them.

## NHL 04 Classic

The original game with nothing added to its play. What is different from 2003:

- It runs: own Direct3D 8 implementation, menus that no longer hang, no copy-protection driver.
- Fullscreen in any resolution, widescreen, high frame rates, sharp menu text, player names and
  icons scaled to the resolution, a correct loading screen.
- Gamepads as above, and a repaired default button layout (the game wrote an unusable one).
- Fixed crashes and hangs: entering Season Central, the SM-liiga menu, loading certain seasons,
  the menu locking up after "Manage created players",
  "Import created players", the draft round and "View Rosters".
- Repaired menu details: Scoring Leaders in a season showed zeros, the European leagues' titles,
  the date in Season Central, the music player buttons, missing images and icons, special
  characters in team names.
- The display resolution list in the game's options is replaced by a hint to the launcher.

## Known limits

- Online play: EA's servers are long gone. Online menus show their offline state.
- The official 1.04 patch's data files (new `arena.viv` and menu DLLs) are not applied; the game
  runs the 1.04 executable with the 1.0 data, as most players had it.
- Force feedback (rumble) is not supported.
