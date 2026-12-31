# Technical overview

What stops NHL 2004 (EA Canada, 2003) on Windows 10/11, how Steel Blades fixes it, and how the
Steel Blades game mode is built into the game. Addresses are in `nhl2004.exe` version 1.04.

## Layout

| Part | What it does |
|---|---|
| `src/SteelBlades.Core` | recognises the user's files by content, reads the ISO images (ISO 9660/Joliet) and EA's BIGF archives, installs a base, builds the two game profiles, writes the registry values and `steelblades.ini` |
| `src/SteelBlades.Launcher` | WPF launcher (`SteelBlades.exe`), English and German |
| `src/SteelBlades.Cli` | command line for development and automated tests (`probe` runs the game on a hidden desktop, muted) |
| `src/native/d3d8` | `d3d8.dll`, 32-bit C++: renderer, fixes and the Steel Blades game mode |
| `tools/tours` | scripted menu and gameplay runs for the test automation |

## Installing without EA's installer

EA's installer needs Internet Explorer 6, Flash and SafeDisc. Instead, the launcher reads
`en-us_filelist.txt` on disc 1 (all 148 files of a full install), copies them out of the ISO images,
and unpacks the menu archive `fe.viv` itself (9419 files), as EA's last setup step did. The
executable is a version 1.04 `nhl2004.exe` without copy protection (the retail one is SafeDisc 2, which does not run any
more).

Two profiles, `classic` and `steelblades`, are hard links to the base plus a few overlay files
(`d3d8.dll`, a side-by-side manifest, patched menu scripts, the announcer for Steel Blades). A
manifest of hashes lets the launcher rebuild a profile whenever its overlay changes; saved games live
outside the profiles.

COM: the menu uses EA's `BrowserEngine` and `BEControls` ActiveX controls. Instead of registering
them system-wide, each profile gets `nhl2004.exe.manifest` with registration-free COM entries. The
manifest has no `trustInfo`, so the game keeps registry virtualisation and needs no administrator
rights. The `miscStatus` flags must match EA's registration: without them the movie control is never
activated in place and the intro movie never reports its end – the famous "hangs at start" problem.

## Renderer: Direct3D 8 on Direct3D 9Ex

On current Windows, Direct3D 8 refuses the game a hardware device in many setups, and the game
only asks for 16-bit fullscreen modes. `d3d8.dll` is a complete Direct3D 8 implementation on
Direct3D 9Ex:

- The game sees the 16-bit fullscreen modes it wants; it renders in 32 bit into its own render target
  at the chosen size, which `Present` scales into a borderless flip-model window (independent flip:
  the latency of exclusive fullscreen, VRR where available). Frame limiter with a high-resolution
  timer.
- Shaders: vs.1.1/ps.1.0 tokens are rewritten for Direct3D 9 (version bump, implicit `.w` swizzles,
  neutral `TEXCOORDn` semantics for shader inputs, which drivers otherwise may treat as colour or
  point size).
- Managed textures: Direct3D 9 only tracks dirty regions of the top level; the game writes its own
  mip levels, so far-away players were black. Locks now mark a texture dirty, and all levels are
  uploaded before it is drawn.
- 2D overlays drawn with a fixed vertex format while a pixel shader was still bound (in Direct3D 8 they
  went through the fixed-function stage) turned the pause menu black: the pixel shader is switched off
  for such draws.
- Widescreen (Hor+): a hook on `EAGL::ViewPort::SetPerspective` (0x61ECC0) keeps the vertical
  field of view and widens the horizontal one, culling included. HUD elements are kept in the centre
  4:3, menu text on 2D layers too; player names and icons are scaled with the resolution.
- Loading screen: the game photographs its menu window with GDI. Windows' compatibility layer reports
  16-bit colour for a 32-bit desktop (noise, doubled picture) and the window size made the picture
  tile 2×2 at high resolutions; both are answered as the game expects.

## Menu (HTML in the Internet Explorer engine)

- **Scaling:** the menu is built for 800×600 and is zoomed. EA's windowless ActiveX controls (grid,
  combo box, button) drew at fixed pixel sizes; their interface tables are patched so they get 800×600
  rectangles and draw through a GDI world transform, with text laid out at device resolution. The
  Direct2D text of the HTML itself is respaced with the font's design widths so letters no longer
  drift apart ("Vancouv er").
- **Crash entering Season Central:** helpers at 0x4546F0/0x454740 call `VariantClear` and use the
  object afterwards. The 2003 script engine kept it alive; today's engine creates a fresh wrapper each
  time. The game's `VariantClear` import is redirected to delay the release by one second.
- **Script fixes** (applied to copies of EA's files at profile build, each original text must occur
  exactly once): a missing `ComboBox.js` locked the menu after the created-player pages and the draft;
  "View Rosters" used the dynasty manager outside a dynasty; dead online ticker requests; NHL 2003
  image paths; the date in Season Central; the European leagues' titles; empty layers over the music
  player's buttons (today's engine does not click through them).
- **Code fixes:** loading a season could hang forever in a random-team loop with no valid team
  (0x478A85, rewritten to choose among valid teams); the SM-liiga menu crashed on text ids beyond the
  end of the text table (0x42DD28/37/46); Scoring Leaders in a season read the playoff statistics
  (jump index at 0x43F028).
- **Text:** EA's texts are Windows-1252, converted with the thread's ANSI code page; on locales
  without one (custom locales) every byte above 0x7F became U+FFFD. Conversions now go through 1252.
- **Saved games:** the game writes into Documents\NHL 2004; the DLL redirects the Documents lookup to
  `work\saves\<profile>`.

## Gamepads

The game uses DirectInput 7 and reads a second stick from Z/Rz. Windows' DirectInput driver for Xbox
pads puts both triggers on one axis, and eleven actions do not fit on ten buttons. The DLL offers
the game its own joysticks "Gamepad 1…4": XInput pads directly, DualShock 4 and DualSense read as
raw HID reports (USB and Bluetooth layouts), in the Xbox layout. The button numbers are chosen so the
game's built-in default gives the console layout. The game's own saved default for joysticks was
broken (floats where button masks belong); it is repaired once in the main menu. In menus the pad
drives the mouse pointer.

## Steel Blades game mode

Active only in the `steelblades` profile (the DLL checks its own path); Classic installs none of
the hooks.

- **Camera turn at every period:** `ViewPort::SetViewMatrix` (0x61F3C0) is hooked; before the first
  face-off of a period the view orbits the point the camera looks at, from the top-down view into the
  side-on Broadcast camera, while the simulation-step query (0x5589D0) holds the players. Commentary
  channels are held until the turn ends; the announcer sample plays at its start.
- **Shot arrow:** the puck body's `SetVelocity` (0x4E7E50) is hooked. The first velocity after the
  puck leaves a stick inside the attacking zone, fast and towards the goal, is a shot; its direction
  is turned in the ice plane onto the arrow and stays turned until something deflects the puck.
  Measured: the puck crosses the goal line within ±2 units of the arrow.
- **Fights:** NHL 2004's fight scene (state machine 0x4A0F10, fighters at 0x79BF30/34) is the stage.
  The fight command function (0x4BA100) is hooked: punches and high/low blocks as in Blades of
  Steel, a computer opponent with difficulty levels, only the loser penalised (0x4A08A0). The camera
  is replaced by a fixed side view (the game's telephoto projection, 0x5CE3A6, swapped for a normal
  lens so its culling still matches), framed in blue with POWER dots, team logos (WIC-decoded from the
  menu's GIFs) and fighter cards (photo, number, name, fighting attribute from the roster).
  The game's intro to the fight is hidden behind a black "FIGHT!" frame.
- **Rules from the launcher:** written into the game's `GameDataInterface` by the patched game setup
  page (writing them earlier crashes the game).
- **Pause and quit:** overlays hide while the pause flag (0x791118) is set; the overlay state block
  is released with the device, so quitting a match and starting another one works.

## Tests

`steelblades probe <profile> [seconds]` starts the game on a hidden Win32 desktop, muted, with
`STEELBLADES_TEST=menutour` and a tour file: menu navigation, clicks, script calls, a scripted test
pad and screenshots. Tours in `tools/tours` cover the menus, seasons, a full dynasty year, the
gamepads, the camera turn, the shot arrow and the fights. The log `steelblades-d3d8.log` lists fps,
slow frames, crashes (module, registers, stack) and every hook's decisions.
