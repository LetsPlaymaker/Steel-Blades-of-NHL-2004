# Changelog

## 1.1.3 (2027-01-01)

- **Menu buttons and the left navigation no longer depend on the exact page structure** (player report:
  script error in `eahtml_button.htc`, line 301, and a main menu that no longer responded). Both found
  their parts by position among the page's nodes; they now find them by tag, table cell and id.
- **Script errors are now written to the log** (`steelblades-d3d8.log`: `script error: <file> line <n>
  char <n>: <message>`) instead of opening a window that blocks the game. The menu's scripts keep
  running, as with "Yes" in that window. The same error is logged three times and after that only counted.
- **More about the system at the top of the log**, for reports: launcher version, Windows version and
  build, display scaling, the script engine and `mshtml.dll` the menu loaded (version and path), the
  page's document mode, and the Internet Explorer registry settings that change how the menu runs
  (`JScriptReplacement`, `FEATURE_BROWSER_EMULATION` and `FEATURE_ENABLE_PERSISTENCE` for `nhl2004.exe`,
  in HKCU and HKLM). These are only read; Steel Blades never writes there.

## 1.1.2 (2026-12-31)

- **Own roster files** (NHL 04 Classic · Advanced → Rosters): community rosters such as NHL04 Rebuilt work. Put the
  mod's folder with its `db.viv` (and its `NHL 2004 Exh.exh`, which holds the lineups) into `DISCS`; it is
  listed under the folder's name, "(own roster)". Only the roster tables are taken: the game's tuning, your
  rules and settings, team logos and jerseys stay Steel Blades'. Faces and photos are matched by player name;
  players without a match get the default face.
- **Fixed: crash at start when the game folder is long** (player report: the package unpacked into
  Documents, a game folder of 125 characters). NHL 2004 builds the path of its archives in a 128-byte
  buffer; longer paths now work (tested up to 190 characters).
- The launcher also finds the nhl2004.exe of version 1.04 when it is put into `DISCS` as the file itself,
  not only inside a .zip (player report: the launcher asked for an exe but only took a zip). The nhl2004.exe
  1.0 from the disc, put there by mistake, is shown as rejected (SafeDisc) instead of being ignored.
- One known nhl2004.exe of version 1.04 stops at start-up with "Please run the game from the CDROM"
  (reported by a player, reproduced here). The launcher no longer lists it as found: it shows the file as
  rejected, with that reason, and never builds a profile with it. A profile built with it before is rebuilt
  with a usable executable, or the launcher says that none is there.
- The launcher's texts describe Steel Blades as arcade hockey "in the spirit of the 8-bit classics"; the
  fight camera option is called "8-bit style (framed side view)".

## 1.1.1 (2026-12-31)

- The launcher, the README and `DISCS\README.txt` describe the needed executable only as NHL 2004 version
  1.04 without copy protection, no longer by file names.
- README and `DISCS\README.txt` explain why the discs alone are not enough (SafeDisc) and that this
  project does not include, link to or help find such an executable.
- README: the download step no longer names the 1.0 package.

## 1.1 (2026-12-30)

- **Picture upgrades** (launcher → Display): anti-aliasing (MSAA up to 8x, default 4x), anisotropic
  texture filtering (default 16x), sharpening, an optional glow (bloom, off by default) and supersampling
  (the match rendered at 150 % or 200 % and filtered down, for fast graphics cards; off by default). Lines and
  logos on the ice stay sharp in the distance; sticks, glass and boards lose their jagged edges.
- **HD ice from NHL 2005 / NHL 06 / NHL 07** (launcher → Display, on by default when such a disc is in `DISCS`): the
  centre ice of the 2004/05, 2005/06 and 2006/07 seasons at four times the resolution (with the arena names of that
  season), the puck of 2005/06 and 2006/07 at twice, the EA SPORTS and NHLPA logos on the ice sharp in every season,
  the gold NHL shield before 2005/06 and the silver one from 2005/06.
- **Sticks and skates from NHL 06 / NHL 07** (launcher → Display): the brands and designs of 2006 (Bauer Vapor,
  Easton Synergy, CCM Vector …) in place of NHL 2004's.
- **Sharper faces from NHL 06 / NHL 07:** the 3D faces taken from the later games now keep twice the texture
  resolution (256×256 instead of 128×128): stubble, eyes and wrinkles are visible in close-ups.
- **Window mode works:** "Window" opened a borderless window as large as the screen, so it looked like
  fullscreen (player report). It is now a real window with a title bar that you can move: the chosen
  resolution, or automatically ¾ of the screen height.
- **Arena announcer choice** (NHL 04 Classic · Advanced → Commentary): **German (NHL 06/07)** — announcements,
  jersey numbers and the names of over 3300 players (Crosby, Ovechkin …) in German, with NHL 2005's for players the
  later games dropped; a few rare lines stay English. **English (NHL 06/07)** — NHL 2004's own announcer (NHL 07 has
  the same recordings) with 2149 more names (5089 instead of 2940).
- **Colour style** (launcher → Display): Original, TV broadcast (more contrast, cooler ice) or vivid; only the
  match picture changes, the score clock and names stay as they are.
- **Fixed: crash right after the main menu when Steel Blades sits in a deep folder.** NHL 2004 builds the path of
  its controller settings in a 128-byte buffer; a saves folder longer than about 96 characters overflowed it. Long
  saves folders now reach the game as a short path relative to the game folder (`..\..\..\saves\…`); the saved
  games stay in `work\saves`, nothing is written outside the Steel Blades folder.
- Fixed: with supersampling the game could stay in a small 800x600 window in the middle of the screen (the mouse
  then missed the menu buttons): the game switched the desktop to 800x600 when the supersampled resolution did not exist as a display mode. Steel Blades no longer lets the game change the display mode (borderless fullscreen needs none), and the window always covers the monitor. Leaving a match no longer leaves the last match picture beside the menu, the mouse reaches the whole menu (the game kept it inside 800x600), the title screen no longer shows its picture six times side by side, the main menu's X (quit) reacts on its whole surface, and no stray text cursor blinks beside it.
- **Fixed: crash at start on some PCs** (player log): Windows' old DirectInput 7 corrupted its memory while
  listing the controllers. The game's DirectInput 7 calls now run on DirectInput 8 (`[input] dinput8=0` in
  `steelblades.ini` switches back).
- Fixed: with supersampling and on wide screens the mouse in a match pointed beside the buttons it showed; black
  bars beside the 4:3 menu sometimes kept the remains of a graphics driver notification.
- **Fixed: black menu after uninstalling another NHL 2004 installation or mod** (player report, NHL 2004
  Rebuilt). Its start page and game folder in the registry took over: the game showed that mod's menus
  and, once it was gone, hung on an invisible browser error. The game now always uses its own folder and pages.
- **Optional extras from NHL 2005, NHL 06 and NHL 07** (your own disc images in `DISCS`, nothing is
  included): player photos for players NHL 2004 has none for, over 100 extra jerseys from NHL 06
  with menu previews, and the 2004/05, 2005/06 and 2006/07 rosters to choose under NHL 04 Classic ·
  Advanced → Rosters. Each roster season keeps its own saved games. Dynasty and franchise setup show
  the loaded season; imported jerseys show their source game, e.g. "Vintage 7 (NHL 06)".
  **Up to 15 jerseys per team** (NHL 2004 stopped at 10): Dallas gets all its NHL 06 designs (13),
  Vancouver 11; NHL 2005 disc 1 adds about 30 designs of 2004/05 (national teams, DEL clubs, Anaheim).
  NHL 2005 disc 1 also gives the 2004/05 season its own goalie masks (76) and 3D faces (+70; older seasons
  +60), HD centre ice with the arena names of 2004/05, the gold NHL shield in HD for the seasons before
  2005/06, and 21 more names for the German arena announcer.
- **EA Trax soundtracks of NHL 2005, NHL 06 and NHL 07** (9 + 13 + 17 menu songs, from the same
  discs): pick the soundtrack under Advanced → Soundtrack, NHL 2004's own, one of the others or all
  49 songs. They play in both games' menus with title, artist and album; skip through them in the EA
  Trax player. A match keeps NHL 2004's arena music. Fixed along the way: NHL 2004 lost the artist of your own menu tunes when a menu
  page opened.
- **Goalie masks and 3D faces** of the later games: goalies wear the masks of the chosen season,
  players without their own NHL 2004 face get the one from NHL 06 / NHL 07. The mouth of each face is found
  and set onto NHL 2004's mouth, so the lips no longer sit too high and too thick (e.g. Crosby).
- **Player pictures in the match** (goal scorer, penalties, stars): the players of the later seasons show their
  photo from NHL 2005 / 06 / 07 instead of a silhouette (1080 players, e.g. Crosby and Ovechkin).
- **EA's roster updates** (`DISCS`, as released): NHL 2004's March 2004 update becomes a season of its
  own, "2003/04 update"; NHL 2005's October 2004 update refreshes 2004/05. Missing top rookies are
  added from NHL 07 (2005/06: Crosby, Ovechkin, Phaneuf, Lundqvist and others; 2006/07: Kopitar).
- **The game year follows the roster season:** with the 2005/06 rosters a season or dynasty starts in October
  2005, with 2006/07 in October 2006 (before, every season started in October 2003). Player ages, the calendar,
  draft and awards follow; player profiles list careers up to the season before (e.g. Crosby's rookie season
  2005/06 with the 2006/07 rosters). Saved seasons and dynasties started with the old year are moved aside once
  (kept as `.old` in the saves folder), as they would not fit.
- **Career statistics per season:** each roster season brings its own game's career statistics,
  matched to its players (before, a profile could show another player's career), up to the season before
  the roster season.
- **Anaheim Ducks 2006/07:** new name and logo (centre ice, puck, boards, menus), from NHL 07.
- **Commentary:** players of the later seasons are called by name. The names come from Jim Hughson's recordings in
  NHL 2004 and NHL 06 (with NHL 06 among the DISCS sources). Otherwise a player is called by his surname when
  NHL 2004 has it. The 2005/06 rookies he never recorded (Crosby, Ovechkin, Phaneuf, Vanek, Prucha) are put
  together from syllables of his other names (e.g. "Cross" + the "-by" of Maltby), built from your discs; so are
  52 players of 2006/07 (Parise, Getzlaf, Weber, Suter, Kostitsyn, Umberger, ...), four of them simply with
  the recording of a name that sounds the same (Perrault = Perreault). Named, 2004/05 and 2005/06: all dressed NHL
  players; 2006/07: 93 %.
  The missing names exist only in NHL 07, spoken by another announcer, and are left out.
  NHL 04 Classic · Advanced → Commentary shows, for the chosen season, how many players he names and who is missing.
  The names from NHL 06 are converted into NHL 2004's speech format, so they sound clean instead of scratchy.
- **Score clocks of NHL 2005, NHL 06 and NHL 07** (from the same discs): choose under NHL 04 Classic ·
  Advanced → Score clock. They apply in both games and show score, time, period, messages such as
  ICING and power plays ("5 ON 4", "5 ON 3") in the look of the chosen game, with its fonts. NHL 2004's
  own clock stays the default; the opacity setting of Steel Blades applies to all of them. On a wide picture NHL 2005's and NHL 06's boards sit at the left edge, NHL 07's bar spans the whole width with its contents centred.
- On a wide picture NHL 2004's own notices in the top corners (its score clock, LINE 3, the EA Trax song, other
  messages) now sit at the picture's edges too, like the new score clocks, instead of at the edges of the centred
  4:3 area; in every resolution and aspect ratio.
- If the launcher hits an error, it shows a message and writes `SteelBlades-error.txt` instead of closing
  without a word.
- The PLAY button fills with yellow while the game starts (5–10 s until its window appears).
- New 3D faces from NHL 06 / NHL 07 no longer show an open black mouth (their teeth are a separate model
  NHL 2004 does not have): the mouth is closed with the lips' colour.
- The log records the game's timer and match clock speed every 30 s (for reports of a game running
  too fast).
- NHL 04 Classic gets the reworked loading screen too (shorter bar, waits for a button).
- The Log button opens the log of the game you played last; the launcher points to the log whenever
  the game reported a crash.
- README: how to report problems; issue template.

## 1.0 (2026-12-26)

First release.

- **Launcher** (English and German, follows the Windows language on the first start): checks the
  `DISCS` folder, builds the game from your own NHL 2004 disc images, settings for picture and
  controls, Advanced pages for both games.
- **NHL 04 Classic:** own Direct3D 8 renderer on Direct3D 9Ex; fullscreen up to 4K, widescreen
  (Hor+), frame limiter and VSync; scaled, sharp menus; Xbox and PlayStation pads with menu pointer;
  fixed crashes and hangs (Season Central, SM-liiga, season loading, several menu pages); repaired
  menu details; saved games kept in the launcher's folder.
- **Steel Blades of NHL 04:** side view with a camera turn at every period and an announcer; shot
  arrow; fights with punches and high/low blocks, computer opponent levels, framed side-on fight
  camera with POWER dots, team logos and fighter cards, loser-only penalty; arcade tempo; rules
  from the launcher; see-through scoreboard; loading screen that waits for you.
