# ioquake3 for SGI IRIX

A native IRIX port of ioquake3, tuned for the SGI Octane with VPro (Odyssey) graphics.
Video, input and sound use GLX, X11 and the Audio Library directly, so SDL isn't needed.

It has been tested on **one machine**: an Octane with two 400 MHz R12000 processors, 6 GB of
memory and V12 graphics, running IRIX 6.5 and built with MIPSpro 7.4.4m. Reports from other
machines are welcome.

## What you need

- MIPSpro with C99 support (`/usr/bin/c99`). The makefile has GCC settings too, but they
  haven't been tested on IRIX.
- GNU make. The `b` script expects it at `/usr/sgug/bin/gmake`; edit the script if yours is
  somewhere else.
- `pak0.pk3` to `pak8.pk3` from your own copy of Quake III Arena, in `~/.q3a/baseq3`. They
  aren't included. To keep them elsewhere, set `Q3` to the folder that contains `baseq3`.

## Build and play

    ./b
    ./play +set r_smp 1 +set s_mixThread 1

The game remembers those two settings, so after that `./play` is enough. The build output goes
to `build.log` and the game's to `play.log`. Settings are kept in `home/baseq3/q3config.cfg`.

The build targets the R12000. For another processor, add `CPU=r10000`, for example, to the
gmake line in `b`.

## Settings

| Setting | Default | What it does |
|---|---|---|
| `r_smp` | 0 | 1 draws on a second processor |
| `s_mixThread` | 0 | 1 mixes sound on a second processor, when drawing isn't using it |
| `r_mode` | | 3 is 640x480, 4 is 800x600, 6 is 1024x768 |
| `r_videoSwitch` | 1 | In fullscreen, switches to a matching video format so the picture fills the screen; 0 centres it instead |
| `r_displayRefresh` | 0 | Refresh rate to look for in fullscreen; 0 tries 60, 75, then 72 |

`play` runs the game modules as native code with `sv_pure 0`, which is much faster. Servers
that insist on pure mode use the slower bytecode interpreter.

## Speed

The timedemo "four" at 640x480 on the machine above, not waiting for the monitor:

| Version | Frames per second |
|---|---|
| First working version | 37 |
| Native game modules | 53 |
| Faster sound | 65 |
| Drawing on the second processor | 82 to 85 |

In play, 800x600 mostly holds 60. 1024x768 often drops to 30, because IRIX waits for the
monitor and a frame that just misses one refresh waits for the next.

## Known problems

- Switching the video format needs `/usr/gfx/ucode/ODSY/vof/<size>_<rate>.vfo`. Damaged files
  are skipped. SGI's originals are in `eoe.sw.gfx` on the IRIX overlay discs.
- `./fs` tests video formats and can end your desktop session. Save your work first.
- Only the OpenGL 1 renderer is built.

## Thanks

- The [ioquake3](https://ioquake3.org) project and id Software.
- Technomancer, whose [SDL2 for IRIX](https://github.com/techomancer/SDL) showed how to switch
  video formats reliably.
- Nuclear, for the [write-up of the VPro bug](https://nuclear.mutantstargoat.com/blog/105-sgi_vpro_bug.html)
  behind the sky problems.

Developed with help from Claude, Anthropic's AI model. Licensed under the GPL, like ioquake3: see
[COPYING.txt](../COPYING.txt).
