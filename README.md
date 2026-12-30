# Splinter Cell Essentials (PSP) on Linux

DISCLAMER! This was made entirely by Claude Code

The PSP game translated ahead of time from its MIPS code to C++ and run natively, using
[PSPRecomp](https://github.com/jessicanataliagta/PSPRecomp) (MIT) and a host built on its GTA profile.

**This repository holds no game files.** You need your own disc image of ULUS-10070
(1,812,267,008 bytes). Don't publish `game/`, `generated*/` or `analysis/`: they are, or are made
from, the game.

## What this adds

Compared with the game on a PSP:

- **Sharper picture:** drawn by the graphics card at up to 8 times the PSP's resolution.
- **Ultrawide:** 21:9 and 32:9 show more of the scene at the sides. Menus, HUD and videos stay 16:9 in the middle.
- **Higher frame rates:** 30, 60, 120, 144 or unlimited, at the same game speed, with an optional frame rate counter.
- **Modern camera controls:** mouse, right stick, trackpad or gyro, and you can walk while you look around.
- **Controllers:** Xbox, PlayStation and the 2026 Steam Controller, which works without Steam.
- **Matching button symbols:** they switch between keyboard, Xbox and PlayStation as you change what you play with.
- **Multiplayer:** on one PC, over the home network or over the internet (over the internet not tested but should work).
- **Settings menu:** in the main menu, in place of Credits.
- **Linux installer:** builds the game on your PC from your own copy.

## Install

You need a 64-bit PC running Linux, a graphics card with OpenGL 4.5, and the North American version of the game
(ULUS-10070) as a disc image (`.iso`) or a folder with its files. The installer checks this and says so if it cannot
use your copy.

1. Get `SplinterCellEssentialsInstaller.run`; `installer/make_installer.sh` packs it into `dist/`.
2. Right-click it and choose **Run as a Program**, or run it in a terminal.
3. Choose your copy and where to install, and press **Install**. It compiles the game on your PC, which takes several
   minutes, and 2.5 GB while it works. The game itself takes 1.5 GB.

The window needs GTK 4, libadwaita 1.6 or newer and PyGObject. It offers to install the build tools it needs if any
are missing. Without a window: `./SplinterCellEssentialsInstaller.run --source <iso or folder> --dest <folder>`.
Installing again to the same folder updates the game and keeps saves and settings, which are in its `host/` folder.
After a system upgrade that brings a new major version of FFmpeg, do that too. Tested on Fedora 45 only.

To remove the game, delete its folder and `~/.local/share/applications/splintercell.desktop`.

## Rebuild from nothing

For working on the port; to play, use the installer.


Needs Fedora 45 or similar with `podman`, `python3`, SDL2 and ffmpeg libraries, internet for the
container's first build, and about 3 GB of space.

    ./rebuild.sh /path/to/disc.iso

The game runs outside the container, so the PC's ffmpeg and SDL2 must be the same major versions as
the container's (`Containerfile`: Fedora 45). After a Fedora upgrade, change the version there, run
`podman build -t splintercell-dev -f Containerfile .`, delete `build/game` and rebuild.

After changing only `host/`, the same script compiles just what changed.

## Play

    ./play.sh                    # from the menu
    ./play.sh 01_1_1_COLUMBIA    # straight into a mission; names in maps.txt

    SCE_RENDERER=cpu ./play.sh   # the old renderer, at PSP resolution

The graphics card (OpenGL 4.5) draws at the smallest multiple of 480x272 that fills the window, up to 8x;
`SCE_GL_SCALE=N` fixes the multiple. In a window wider than 16:9 the game shows more of the scene at
the sides, up to 32:9; Settings has the aspect ratio and resolution.
Settings also has the frame rate (30, 60, 120, 144 or unlimited) and a frame rate counter. 30 is the original pace; the
game runs at the same speed at every rate, only smoother. Videos stay at their own 30. Without OpenGL 4.5 the game falls back to the CPU renderer.
The camera turns with the mouse, the right stick, or a swipe on the right trackpad of a Steam Controller (on a PlayStation
controller its touchpad). A controller's gyro turns it too; Settings, Gyro: off, only while a thumb is on the trackpad or on the
Steam Controller's right stick (On Touch, the default), or always. Trackpad and gyro have their own speeds; Invert Mouse
also applies to the trackpad.
You can walk and look around at the same time; the PSP's own way, holding Circle and using the walking stick, still works too.
Keys are listed at the top of `play.sh`. The log is `logs/play.txt`.

**Your save is `host/SAVEDATA/`.** It is not in this repository, so back it up separately.

### Button symbols

The symbols follow what you touched last: keys (Space, C, E, R, Q, F, WASD), an Xbox controller (A, B, X, Y, LB, RB) or a
PlayStation controller (its own symbols, L1, R1). Several controllers can be connected; the one touched last plays.
The 2026 Steam Controller works directly, without Steam, and shows the Xbox symbols; that needs a recent SDL 3 (3.4.22 works),
with an older one it acts as a keyboard and mouse unless Steam passes it on.
Controllers of other makes count as Xbox ones, and so does a PlayStation controller that Steam passes on as an Xbox one. The symbols
change at once, the wording of instructions ("the WASD keys", "the left stick", English only) with the next mission or menu.

They are drawn by the graphics card renderer: `kSymbols` in `host/gl_renderer.cpp` lists where the game's pictures have button
symbols, `button_label` in `host/settings.cpp` what goes there, `kKeyNames` and `kPadNames` the wordings.
`SCE_FAKE_PADS=ps5:300,xbox:400,key:500` simulates controllers for tests.

### Multiplayer

Two players can play each other on two PCs in the same home network, or with two copies on one PC. Both need the same
version of this port. Choose Multiplayer in both, use a profile with a different name in each, then host in one and
search in the other; games show up by themselves. For a second copy on the same PC start `./play2.sh` next to
`./play.sh` (an installed game has both scripts in its folder); it keeps its own profile in `player2/`.

If the other PC's game doesn't show up, its firewall may be in the way: it has to let in UDP ports 10070 to 10077. Guest
Wi-Fi networks often keep PCs apart too.

**Over the internet:** both players enter the other's address under Settings, Friend's Address (select it, then type or
paste with Ctrl+V), and then host and search as usual. Two kinds of address work:

- [Tailscale](https://tailscale.com) or a similar private network: install it on both PCs, share one with the other, and
  use the 100.x.y.z address it shows. Nothing to set up on the router.
- The public address of each home. Most routers let the game through by themselves when both addresses are filled in. If
  not, forward UDP port 10070 on both routers, or use Tailscale. Providers that share one address between several homes
  need Tailscale.

A match runs at full speed up to a ping of about 100 ms and gets slower beyond that: 14 frames a second at 140 ms, 10 at
200. Apart from the home network, the game only takes in packets from the friend's address. They are not encrypted,
except by Tailscale. If the friend plays with `play2.sh`, add its port to the address, `:10071`.

Both copies wait for each other, so a match is only as fast as the slower PC. Without a graphics card (most virtual
machines) the processor draws, and the Auto resolution is then the PSP's own; a higher one makes the match slow for both.

Matches run at the PSP's pace, 20 frames a second, whatever the frame rate setting says, because both copies go through
the same frames in step. For the same reason `host/same_math.cpp` replaces the system's sine and cosine, which differ
slightly between PCs.

`host/adhoc.inc` carries the PSP's wireless play over UDP. It listens only once Multiplayer is chosen, and
only to local addresses and the friend's. `scripts/two.sh` runs two hidden copies for tests, also as if on two PCs with a bad network,
and `scripts/insync.py` compares where each of them has the players, frame by frame.

## What is where

| Path | What |
|---|---|
| `host/main.cpp` | Does the disc launcher's job: starts the menu or mission program, passes the hand-over record between them, picks the videos, Quit |
| `host/movies.*` | The videos, with subtitles |
| `host/sce_hle.inc` | System calls this game needs beyond the GTA profile |
| `host/gl_renderer.*`, `host/gl_submit.inc` | The OpenGL renderer: one shader for every PSP drawing state, and the hand-over from the PSP side |
| `host/settings.*` | PC settings (`host/settings.ini`), the settings screen in place of Credits, and the mouse camera |
| `host/sdl_*` | Window, keyboard, gamepad, sound device |
| `host/base/` | PSPRecomp's GTA host with this game's changes (system calls, graphics, sound mixer) |
| `patches/host_base.patch` | Those changes only, against `make_host.py` + `patch_host.py` output |
| `patches/psprecomp.patch` | Fixes to the translator |
| `third_party/` | The PSPRecomp version used (f6e7d41), without its GTA code |
| `installer/` | The installer: `engine.py` does the work, `gui.py` is its window, `make_installer.sh` packs both with the source |
| `scripts/` | Test and inspection tools; the `*test.sh` ones run the game with a hidden window |

## Worth knowing

- The disc has two programs: `SPLINTERCELL.PRX` (missions) and `SPLINTERCELL_M.PRX` (menu and the
  two-player maps). Each becomes its own executable, and one starts the other.
- Level walls are GE Bezier patches. The game swaps buffers without waiting for vblank, so the host paces it.
- Saving and loading reread the level in an unpaced loop. The sound mixer skips that backlog, and
  Start and Select are held back for half a second after it (the game breaks if they're down on the first frame).
- Late sound buffers (under 20 ms) join the previous one; restarting the stream instead is heard as crackle.
- Quit Game in a mission closes the program. On a PSP it returns to the menu.
- The game copies its loading pictures straight into video memory, so the OpenGL renderer looks for changes there.
- Mouse camera: `main.cpp` replaces `EPlayerCam::UpdateRotationForSam/Other`, turns the view, then runs the original.
  Mouse units are exact in every camera mode; through a scope they shrink with the viewing angle.
- Settings screen: the game still opens its credits page (class hash 0xA0BE4289, `GUIController` +0x64); the host draws
  over it with the disc's own menu font and sends Circle to leave. The word CREDITS is changed as HUD.INT is read.
- `SCE_MOUSE=FIRST-LAST:DX,DY;...` moves the mouse in test runs.
- `SCE_TOUCH` and `SCE_GYRO=FIRST-LAST:X,Y;...` with `SCE_FAKE_PADS=steam:1` swipe the trackpad (thousandths of its width per
  picture) and turn the controller (degrees per second); `SCE_CAMERA_LOG=1` logs how far the camera turned.
- Clearing ignores the depth test. Getting that wrong left old goggles pictures behind as fog.
- Wide windows: `perspective()` in `host/main.cpp` widens the projection of the cameras `UGameEngine::Draw` makes; what
  the game leaves out as invisible follows from it. `fit_wide()` in `host/gl_renderer.cpp` puts HUD and menus in the
  middle. Tests: `SCE_WINDOW=3440x1440` sets the window size, `SCE_GL_STEP_ALL=1` with `SCE_GL_STEP` lists every draw.
- Frame rate: the main loop waits until 1/30 s has passed, then for vblank. Above 30, `main.cpp` skips that wait, the
  buffer swap paces the game (`sce_frame_period` in `vcs_profile.cpp`), and `exact_clock()`/`exact_tick()` replace the
  engine's float clock, too coarse for short steps. Guest time then follows real time instead of an estimate of the
  PSP's CPU, which would cap missions near 130. Test times (`SCE_KEYS`, `PSPRECOMP_STOP_VBLANK`) count 1/30 s at every
  rate. Sliding along obstacles depends a little on the step length, as in any Unreal game. `SCE_PAWN=1` logs Sam's physics.
- `scripts/glcompare.sh` draws the same frames with both renderers and compares them. `SCE_GL_STEP=VBLANK`
  names the first draws that differ.
- CPU renderer: use two thirds of the CPU threads for drawing; using all of them makes frames stall.

## Not done

- Later missions were only test-run for about 10 seconds each; the ending was tested by faking the hand-over.

## License

[MIT](LICENSE). Parts of `host/` come from [PSPRecomp](https://github.com/jessicanataliagta/PSPRecomp), also MIT. The subtitle
letters are made from Liberation Sans (SIL Open Font License 1.1). `host/base/ge_gpu_hdr_shaders.inc`, which this port doesn't use, is not MIT: it is
SimulateHDR from ProperShaders, a fork of [Blooming HDR](https://github.com/BlueSkyDefender/Depth3D) by Jose Negrete
(BlueSkyDefender), changed by PSPRecomp, under [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/).

These licenses cover the port's code only, not the game, which belongs to its owners.
