# ioquake3 for the SGI O2

Quake III Arena on an SGI O2, at 640x480 on the whole screen. On a 300 MHz O2 (RM5271), a short recorded
match went from 7.9 to 17.1 frames per second, partly through lighter settings.

This is an unofficial port of [ioquake3](https://github.com/ioquake/ioq3). It isn't made or supported by the
ioquake3 project, so please report problems here and not to them.

## Install it on an O2

You don't need to build anything: **[download ioquake3-o2-1.0-irix.tardist](https://github.com/mzryz/ioq3/releases/download/o2-1.0/ioquake3-o2-1.0-irix.tardist)**
(3 MB). The [release page](https://github.com/mzryz/ioq3/releases/tag/o2-1.0) has more details.

It needs IRIX 6.5 and the files of **your own copy of Quake III Arena**, updated to 1.32.

1. Open the file with Software Manager, or as root:

       inst -a -f ioquake3-o2-1.0-irix.tardist

2. Copy the game's files to one of these places. If they're already in `~/.ioquake3/baseq3` or `~/.q3a/baseq3`, skip this, as the game finds them there.

   **Only for you**, in your home folder. You don't need to be root:

       mkdir -p ~/.ioquake3-o2/baseq3
       cp pak[0-8].pk3 ~/.ioquake3-o2/baseq3

   **For everyone who uses the machine**, as root:

       cp pak[0-8].pk3 /usr/local/games/ioquake3-o2/baseq3
       chmod 644 /usr/local/games/ioquake3-o2/baseq3/*.pk3

   If they're already somewhere else, you can leave them there. Start the game once in a terminal with `Q3` set to
   the folder that *contains* `baseq3`, and it remembers that: `env Q3=/usr/games/quake3 /usr/local/bin/ioquake3-o2`

3. Log out of the desktop and in again. Choose **Find > Games** on the Toolchest and open **Quake_III_Arena_O2**, or run `/usr/local/bin/ioquake3-o2`.

It fills the screen at 640x480. It can run in a window with `+set r_fullscreen 0`, but 3D in a window can make the desktop of an O2 flicker, in other programs too.

The first visit to a map takes about a minute, and later ones about half as long, as the finished walls are kept in `~/.ioquake3-o2/baseq3/baked`. That's about 50 MB for each map. You can delete them at any time.

Settings are in `~/.ioquake3-o2/baseq3`, and the log is `~/.ioquake3-o2/log`. `/usr/local/bin/ioq3ded-o2 +map q3dm7` starts a server for others to join.

## What's different from the Octane version

This is a separate project from [the Octane/VPro version](https://github.com/mzryz/ioq3/tree/irix), made from its commit 51f0da63.
Changes here are only for the O2 (CRIME graphics, R5000), and don't go back to that one:

- `./b` builds for the R5000 instead of the R12000.
- Pre-lit walls (`r_bakeLight 1`) work on graphics without `GL_SGIS_texture_lod`, such as CRIME. They had
  no textures before. `r_ext_texture_lod 0` acts like CRIME on other cards.
- `./package` makes `dist/ioquake3-o2-1.0-irix.tardist` on the Octane, for Software Manager. It installs as
  `ioquake3-o2`, with its own folders and settings, so it can be next to the Octane version.
- `./bench` measures what the O2 spends its time on. `./bench quick` is for before and after a change.
- Defaults for the O2: 640x480, pre-lit walls, 16-bit textures, simpler filtering, curves and models.
  No moving lights, player shadows, marks on walls, flying shells or 3D icons in the status bar.
  Older saved settings are updated once.
- Sound mixing takes less time, and sounds the same.
- Music no longer stops and starts when the game is slow, and takes less time to read.
- Text, icons and the connection graph take less drawing, and look the same.
- Letters, digits and icons share one texture, as going from one texture to another is slow on the O2.
  `r_packPictures 0` and `vid_restart` give each its own again.
- Triangles that face away are left out before OpenGL gets them, which saves the processor a fifth of the
  points. `r_dropBacks 0` turns that off.
- The colour depth of the screen is set in IRIX's display settings, under Valid Frame Buffer Configurations.
  With 32x32 the game always gets 24-bit colour, whatever `r_colorbits` is.

**The rest of this file is from the Octane version.** Its package, speeds and defaults are for that machine.

---

# ioquake3 for SGI IRIX

Quake III Arena running natively on an SGI Octane: fullscreen, with sound, and drawing on the
second processor.

This is an unofficial port of [ioquake3](https://github.com/ioquake/ioq3), tuned for the
**Octane with VPro (Odyssey) graphics**. It isn't made or supported by the ioquake3 project, so
please report problems here and not to them.

**Contents:** [Install the package](#install-the-package) · [What it does](#what-it-does) · [Speed](#speed) · [What you need](#what-you-need) ·
[Quick start](#quick-start) · [Where files go](#where-files-go) ·
[Using two or more processors](#using-two-or-more-processors) · [Pre-lit walls](#pre-lit-walls) ·
[Screen modes](#screen-modes) ·
[Other settings](#other-settings) · [Quirks](#quirks) · [Troubleshooting](#troubleshooting) ·
[For developers](#for-developers) · [Thanks](#thanks)

## Install the package

You don't need to build anything: **[download ioquake3-1.0-irix.tardist](https://github.com/mzryz/ioq3/releases/download/irix-1.0/ioquake3-1.0-irix.tardist)**
(3 MB). The [release page](https://github.com/mzryz/ioq3/releases/tag/irix-1.0) has more details.

It needs IRIX 6.5, OpenGL graphics, an R5000, R8000, R10000 or later processor, and the files of
**your own copy of Quake III Arena**, updated to 1.32.

1. Open the file with Software Manager, or as root:

       inst -a -f ioquake3-1.0-irix.tardist

2. Copy the game's files to one of these places. If they're already in `~/.q3a/baseq3`, skip this, as the game finds them there.

   **Only for you**, in your home folder. You don't need to be root:

       mkdir -p ~/.ioquake3/baseq3
       cp pak[0-8].pk3 ~/.ioquake3/baseq3

   **For everyone who uses the machine**, as root:

       cp pak[0-8].pk3 /usr/local/games/ioquake3/baseq3
       chmod 644 /usr/local/games/ioquake3/baseq3/*.pk3

   If they're already somewhere else, you can leave them there. Start the game once in a terminal with `Q3` set to
   the folder that *contains* `baseq3`, and it remembers that: `env Q3=/usr/games/quake3 /usr/local/bin/ioquake3`

3. Log out of the desktop and in again. Then choose **Find > Games** on the Toolchest and open
   **Quake_III_Arena**, or run `/usr/local/bin/ioquake3`.

It starts in a window. `/usr/local/bin/ioquake3 +set r_fullscreen 1` fills the screen, and it's remembered.
Settings are in `~/.ioquake3/baseq3`, and the log is `~/.ioquake3/log`. It already uses a second
processor if there is one.

`/usr/local/bin/ioq3ded +map q3dm7` starts a server for others to join.

The sections on building, and on where files go, are for building it yourself. Where the others say
`./play`, use `/usr/local/bin/ioquake3`, and `~/.ioquake3/log` for `play.log`.

## What it does

- **Runs without SDL.** Video, input and sound use GLX, X11 and the SGI Audio Library directly.
- **Draws on a second processor** while the first prepares the next frame.
- **Fills the screen** at 640x480, 800x600 and 1024x768 by switching the video output, then puts
  your desktop back when you quit, or if the game crashes.
- **Can draw walls once instead of twice**, which is about a quarter faster at 1024x768. This is
  [on by default](#pre-lit-walls) for VPro cards with 128 MB: V8 and V12.
- **Runs the game code natively** instead of as interpreted bytecode, which is much faster.
- **Draws skies correctly on VPro**, working around a hardware bug that leaves stray triangles
  across them.

It has been tested on **one machine**: an Octane with two 400 MHz R12000 processors, 6 GB of
memory and V12 graphics, running IRIX 6.5 and built with MIPSpro 7.4.4m. Other machines may well
work, and reports are very welcome.

## Speed

The timedemo `four` at 640x480 on that machine, not waiting for the monitor:

| Version | Frames per second |
|---|---|
| First working version | 37 |
| + native game code | 53 |
| + faster sound | 65 |
| + sound on the second processor | 71 |
| Drawing on the second processor instead | **82 to 85** |

With and without [pre-lit walls](#pre-lit-walls), and with the lighter graphics settings:

| Resolution | Walls drawn twice | Pre-lit walls |
|---|---|---|
| 800x600 | 71 | **86** |
| 1024x768 | 54 | **69** |

In normal play at 60 Hz, without pre-lit walls:

| Resolution | What to expect |
|---|---|
| 640x480, 800x600 | Mostly a steady 60. **800x600 is the sweet spot.** |
| 1024x768 | Playable, but often drops to 30. Pre-lit walls should help |

The play figures are with the lighter graphics settings [below](#lighter-graphics).

## What you need

- **IRIX 6.5** and an SGI with OpenGL. Only VPro has been tested.
- **MIPSpro with C99 support** (`/usr/bin/c99`). The makefile has GCC settings too, but they
  haven't been tested on IRIX.
- **GNU make.** The `b` script expects `/usr/sgug/bin/gmake`, so edit that line if yours is
  somewhere else.
- **Your own copy of Quake III Arena**, updated to 1.32: `pak0.pk3` to `pak8.pk3`. The game's
  files aren't included and can't be shared here.

## Quick start

1. Copy your `.pk3` files to `~/.q3a/baseq3`:

       mkdir -p ~/.q3a/baseq3
       cp /where/they/are/pak*.pk3 ~/.q3a/baseq3

2. Build it. This takes a few minutes and shows nothing until it ends with `BUILD OK`:

       ./b

3. Play, with both processors and 800x600 fullscreen:

       ./play +set r_smp 1 +set s_mixThread 1 +set r_mode 4 +set r_fullscreen 1

The game remembers those settings, so from then on it's just `./play`.

You need to be logged in to the desktop on the machine itself. You can start the game over SSH,
and it will appear on the machine's own screen. If it isn't allowed to, run `xhost +localhost` in
a terminal on that desktop first.

## Where files go

| What | Where |
|---|---|
| Quake 3's `.pk3` files | `~/.q3a/baseq3` |
| Your settings | `home/baseq3/q3config.cfg`, in this folder |
| Your own `autoexec.cfg` | `home/baseq3` or `~/.q3a/baseq3` |
| Screenshots and recorded demos | `home/baseq3/screenshots` and `home/baseq3/demos` |
| The game's log | `play.log`; the three before it are `play-1.log` to `play-3.log` |
| The build's log | `build.log` |

- **To keep the game files elsewhere**, set `Q3` to the folder that *contains* `baseq3`. For
  `/usr/games/quake3/baseq3`, in `sh` or `ksh`:

      Q3=/usr/games/quake3 ./play

- **If there's already a `q3config.cfg` in `~/.q3a/baseq3`**, the first run starts from those
  settings. After that, the one in `home/baseq3` is used.
- **`autoexec.cfg` is read last, every time.** If a setting keeps changing back, look there.
- **Use `./play`, not the program itself.** It sets these folders up and turns on the native game
  code.

## Using two or more processors

Both settings are off until you turn them on, and are remembered afterwards.

| Setting | What it does | To apply it in the game |
|---|---|---|
| `r_smp 1` | Draws on another processor | `/vid_restart` |
| `s_mixThread 1` | Mixes sound on another processor | `/snd_restart` |

Which to use:

| Your machine | Use | Why |
|---|---|---|
| Two processors | `r_smp 1` and `s_mixThread 1` | The fastest |
| Three or more | `r_smp 1` and `s_mixThread 1` | The game, drawing and sound each get their own |
| Two processors, but drawing looks wrong | `r_smp 0` and `s_mixThread 1` | Still faster than using one |
| One processor | It doesn't matter | The game sees that there's only one, and carries on without threads |

**With two processors, they don't add up.** While `r_smp` is drawing on the second processor, sound stays on the
first, even with `s_mixThread 1`. Running both on the second processor was slower (74 frames per
second against 83), so the game avoids it. It's still worth leaving `s_mixThread` on, as it takes
over whenever `r_smp` isn't in use.

**With three or more, sound keeps its own thread while `r_smp` is drawing.** This hasn't been timed on a
real machine yet. It may not be much faster, as drawing usually takes the longest. To compare, use
`s_mixThread 0` and `s_mixThread 1` with `r_smp 1`. `play.log` says how many processors were found:

    Sound mixer: 4 processors, always in its own thread

To check that it's working, look in `play.log` for `...drawing in a separate thread`. When you
quit, a line like this shows how it went:

    Render thread: 776 frames, 16.5 ms drawing, 15.5 ms waited for it

At 60 Hz, about 16.7 ms or less means that most frames arrived on time. These times include
waiting for the monitor.

## Pre-lit walls

VPro can't draw two textures at once, so walls are normally drawn twice: first one texture, then the
other, for the wall and the light on it. With this on, the game combines the two when a map loads, and
then draws those walls once.

**It turns itself on for VPro cards with 128 MB**, which are V8 and V12. Only V12 has been tested. V6 and
V10 have 32 MB, most of which isn't for textures, so it stays off there. To see what you have, look for
`GL_RENDERER` in `play.log`: the last part of `VPRO/B/128` is the memory.

To choose for yourself, use one of these. The game remembers it:

    ./play +set r_bakeLight 0      # never
    ./play +set r_bakeLight 1      # always
    ./play +set r_bakeLight -1     # let the game decide

In the game's console, follow a change with `/vid_restart`. If you ran an earlier version, it may have
saved `0`, so use `-1` once to get the new behaviour.

| Setting | Default | What it does |
|---|---|---|
| `r_bakeCache` | 1 | Keeps the finished pre-lit walls in `baked/<map>.bin` in the game's home folder, up to 50 MB for each map, so that only the first visit has to make them. They're made again if the map, its textures or the settings change. It's safe to delete them |
| `r_bakeLight` | -1 | -1 decides by the graphics card, 0 is off, 1 is on, with 16-bit textures. 2 uses 32-bit, which takes twice the memory and isn't recommended |
| `r_bakeMegs` | 48 | The most graphics memory to use for it, in megabytes |
| `r_bakeDetail` | 0.6 | The least detail walls should keep, from 0.25 to 1. If they don't all fit, it can go down to three quarters of this |
| `r_bakePage` | 512 | The size of the textures that hold the walls: 512 or 1024 |

- **The walls can look softer close up.** The game takes detail away only if the walls don't fit
  otherwise, so small maps such as q3dm1 stay almost as sharp as before.
- **Maps take longer to load**: 3 to 6 seconds longer on the test machine, using both processors.
- **More memory isn't better.** 48 MB suits a V12 with 128 MB. Without less detailed walls, anything
  above that made the game hitch, and an early version that used 72 MB ran at 10 frames per second.
- **Other cards haven't been tested.** If you turn it on for one, start with a much lower `r_bakeMegs`,
  and turn it off again if the game stutters.
- **Walls with extra effects are still drawn twice or more**, so maps with many of them, such as
  q3tourney4, gain less.

`play.log` says how many walls it covered, and how much detail they kept.

## Smooth edges

This hides jagged edges by drawing a thin smooth line along them: on walls, arches, pillars, doors,
players, weapons and items. It's **off by default**. All but the last three also need pre-lit walls to be on:

    ./play +set r_smoothEdges 1

Or in the game's console, type `/r_smoothEdges 1` and then `/vid_restart`. The game remembers it.

| `r_smoothEdges` | What it does |
|---|---|
| 0 | Off |
| 1 | Edges that stick out or end in the open, where it shows most |
| 2 | Inside corners too, such as where a wall meets the floor, and where two textures meet on a flat surface |

The numbers are about walls and doors. Everything else is smoothed with both.

On the test machine's V12, setting 2 costs 11 to 14% of the speed:

| | Off | 2 |
|---|---|---|
| 640x480 | 102 to 110 fps | 90 to 94 fps |
| 800x600 | 94 fps | 83 fps |

See-through textures stay jagged. So does anything with extra effects, such as the shiny metal doors in
q3dm12, any wall that a moving light shines on, and the few player skins that darken one texture with
another.

Smoothing the whole picture was tried as well. Drawing it at twice the height and shrinking it halved the
speed at 640x480, because the V12 is slow at copying the picture. Its accumulation buffer was slower still.
[How it all works](docs/irix-antialiasing.md) has the details and measurements.

## Screen modes

Set `r_mode`, then use `/vid_restart` or start the game again:

| `r_mode` | Size |
|---|---|
| 3 | 640x480 |
| 4 | 800x600 |
| 6 | 1024x768 |
| 8 | 1280x1024 |
| 9 | 1600x1200 |

| Setting | Default | What it does |
|---|---|---|
| `r_fullscreen` | 1 | 0 plays in a window |
| `r_videoSwitch` | 1 | Switches the video output so that the picture fills the screen. 0 leaves it alone and centres the picture on black |
| `r_displayRefresh` | 0 | The refresh rate to use. 0 looks for 60 Hz, then 75, then 72. It isn't remembered, so put it in `autoexec.cfg` or after `./play` |

**Why it drops straight from 60 to 30.** IRIX waits for the monitor to swap pictures, and
`r_swapInterval 0` can't turn that off. A frame that just misses one refresh has to wait for the next. At 75 Hz, it
drops to 37 instead, but each frame also has less time to be ready (13.3 ms instead of 16.7), so
it happens more often. 60 Hz is usually the better choice.

**Not waiting for the monitor.** `r_copyFrame 1` copies each finished picture to the screen instead of
swapping. It's off by default, as the picture can tear. It works at once, without `/vid_restart`, and
the game remembers it. Quake also has its own limit of 85 fps, which `com_maxfps 125` raises:

    ./play +set r_copyFrame 1 +set com_maxfps 125

On the test machine's V12 at 60 Hz, without smooth edges:

| | Swapping | Copying | Nothing shown (`r_noSwap 1`) |
|---|---|---|---|
| 640x480 | 58 fps | 84 fps | 104 fps |
| 800x600 | 58 fps | 70 fps | |
| 1024x768 | 51 fps | 52 fps, but steadier | |

Copying takes 2 to 5 ms for each frame, so it gains the most where frames are quick to draw.

**How it fills the screen.** The game asks IRIX which video formats suit your graphics card and
monitor, loads the one that matches the size, such as `800x600_60`, and your monitor stretches the
picture. If there isn't one, you get a centred picture with black borders. This isn't tied to one
kind of graphics card, but only V12 has been tested.

## Other settings

### Sound

| Setting | Default | What it does |
|---|---|---|
| `s_fastMix` | 1 | Mixes left and right in one go, and leaves out what is below -60 dB. 0 mixes as before |
| `s_musicOutput` | 1 | Music has its own output, with 0.7 seconds waiting, so it plays on when a frame is slow. Changing the volume of the music takes that long to be heard. 0 mixes it with the rest. It needs `s_alSpeed 22050` |
| `s_alSpeed` | 22050 | Sample rate. Higher takes more processor time |
| `s_alLatency` | 80 | Delay in milliseconds, from 20 to 150. Raise it if the sound crackles |

### Lighter graphics

The defaults already suit the O2: no moving lights, shadows, marks on walls, flying shells or 3D
icons in the status bar, and simpler models and curves. To have any of that back, put it in
`autoexec.cfg`:

    seta r_dynamiclight 1     // light from rockets and explosions
    seta cg_shadows 1         // shadows under players
    seta cg_marks 1           // bullet holes and scorches
    seta cg_brassTime 2500    // flying shells
    seta cg_draw3dIcons 1     // took the most time of these
    seta r_lodbias 0          // detailed models
    seta r_subdivisions 4     // smooth curves

Saved settings win from the defaults. So the first time this version finds settings from an older
one, or from another computer, it changes the slow ones, and lists them in the console. It only does
that once: what you change afterwards stays. Keys, names, sound and mouse settings are left alone.

## Quirks

- **Online play on pure servers is slower.** Servers with `sv_pure 1` insist on the bytecode in the
  `.pk3` files, and there's no fast bytecode compiler for MIPS yet. Games you start yourself use
  `sv_pure 0` and native code.
- **Mods and Team Arena haven't been tested.** Only the main game is built as native code, so
  they'd use their own, slower bytecode.
- **Only the OpenGL 1 renderer is included.** The newer one needs far more than VPro offers.
- **VPro can't draw two textures at once**, so walls with lighting are drawn in two passes. That's
  part of why higher resolutions slow down. [Pre-lit walls](#pre-lit-walls) avoid it for most walls.
- **Voice chat, OpenAL and web downloads aren't built in.**
- **The dedicated server**, `build/IRIX/ioq3ded`, is built but hasn't been tested.

## Troubleshooting

| Problem | What to try |
|---|---|
| `No .../baseq3/pak0.pk3` | The game files aren't where `play` looks. See [Where files go](#where-files-go) |
| `BUILD FAILED` | Look for the first error in `build.log` |
| Can't open the display | Log in to the desktop on the machine, and run `xhost +localhost` there |
| Black borders in fullscreen | `play.log` says why. There may be no video format for that size, or a damaged one. On VPro, they are in `/usr/gfx/ucode/ODSY/vof`, and SGI's originals are in `eoe.sw.gfx` on the IRIX overlay discs |
| Desktop stuck at the wrong size | `/usr/gfx/setmon -n 1600x1200_60`, with your own desktop's format |
| Flicker or missing graphics | Try `r_smp 0` |
| Stutters with pre-lit walls | Lower `r_bakeMegs`, or use `r_bakeLight 0` |
| Monitor shows nothing, or "out of range" | Start with `./play +set r_videoSwitch 0` |

`./fs 1024x768_60` tries a video format with SGI's own `setmon` and shows a test picture.
**Save your work before you use it**, because a format that the X server doesn't like can end your
desktop session.

## For developers

| Script | What it does |
|---|---|
| `b` | Builds everything with MIPSpro |
| `play` | Starts the game. Anything you add is passed on, such as `./play +map q3dm1` |
| `bench` | Builds, then measures the speed with different settings. The window stays still or black while it runs |
| `fs` | Tries video formats |
| `t`, `d` | Tests left over from fixing the sky and the first black screen |

- **Another processor:** the build is for the R12000. Use `CPU=r10000 ./b`, for example.
- **After changing a header**, run `gmake -f Makefile.irix clean` first. With MIPSpro, the makefile
  doesn't notice which files use it.
- **The IRIX code** is in `code/irix`, the drawing thread in `code/renderergl1/tr_smp.c`,
  and the pre-lit walls in `code/renderergl1/tr_bake.c`.
- **Only list video formats that match the monitor.** Asking `XSGIvcListVideoFormats` for all of
  them has brought down the X server on VPro.
- `r_worldLists 1` keeps the level's walls in display lists. It was 4% slower here, so it's off,
  but other graphics boards may differ.

The tags `irix-working-60fps`, `irix-working-80fps`, `irix-working-fullscreen`,
`irix-working-prelit`, `irix-working-fastload`, `irix-working-smooth`, `irix-working-auto`, `irix-working-edges`, `irix-working-curves`, `irix-working-models`, `irix-working-doors`, `irix-working-threads`, `irix-working-copyframe`, `irix-working-arches` and `irix-working-vidmode` mark the main steps along the way. `irix-1.0` is the
released package, which `./package` makes in `dist`. It needs SGI's `gendist`, from `inst_dev`, and GNU tar.

## Thanks

- **id Software** for Quake III Arena, and the [ioquake3 project](https://ioquake3.org) for keeping
  it alive.
- **Technomancer**, whose [SDL2 for IRIX](https://github.com/techomancer/SDL/tree/SDL2-irix) showed
  how to find and switch video formats on any card.
- **Nuclear**, for the
  [write-up of the VPro bug](https://nuclear.mutantstargoat.com/blog/105-sgi_vpro_bug.html) behind
  the broken skies.

Developed with help from Claude, Anthropic's AI model.

Licensed under the GPL, version 2, like ioquake3: see [COPYING.txt](COPYING.txt). The original README,
which covers the engine's many other settings, is in
[docs/ioquake3-readme.md](docs/ioquake3-readme.md).
