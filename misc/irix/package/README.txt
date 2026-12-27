ioquake3 for the SGI O2
Quake III Arena
=======================

This is the program only.  You need your own copy of the game for its files.

It's made for the O2 with an R5000 processor.  There is another version for the
Octane with VPro graphics.  Both can be installed, and don't share any settings.

What you need
-------------
- an O2 with IRIX 6.5
- pak0.pk3 to pak8.pk3 from the "baseq3" folder of Quake III Arena, updated
  to 1.32

It has only been tested on an O2 with a 300 MHz R5000-class processor (RM5271)
and 1 GB of memory.  Expect about 17 frames per second there in a busy match with
the settings it starts with, and more when it's quiet.

Installing the game's files
---------------------------
As root, for everyone:

    cp pak[0-8].pk3 /usr/local/games/ioquake3-o2/baseq3
    chmod 644 /usr/local/games/ioquake3-o2/baseq3/*.pk3

Or only for you, in .ioquake3-o2/baseq3 in your home folder.  If they are already
in .ioquake3/baseq3 or .q3a/baseq3 in your home folder, there's nothing to do.  If
they are somewhere else, start the game once in a terminal with Q3 set to the
folder that has "baseq3" in it.  It remembers that.  In csh or tcsh:

    env Q3=/where/they/are /usr/local/bin/ioquake3-o2

Team Arena hasn't been tried.

Playing
-------
Choose Find > Games on the Toolchest, and open Quake_III_Arena_O2.  If its icon
looks like any other program, log out and in again.  Or in a terminal:

    /usr/local/bin/ioquake3-o2

It uses the whole screen at 640x480.  If the monitor shows nothing, start it with
+set r_videoSwitch 0.  It can also run in a window, with +set r_fullscreen 0, but
3D in a window can make the desktop of an O2 flicker.  Other programs do that too.

The first visit to a map takes about a minute, as its walls and their light are
made into one picture.  These are kept in .ioquake3-o2/baseq3/baked in your home
folder, so the next visit takes about half as long.  That needs about 50 MB for
each map.  You can delete them at any time, and +set r_bakeCache 0 doesn't keep
them.

Your settings, screenshots and demos are in .ioquake3-o2/baseq3 in your home
folder.  What the last run said is in .ioquake3-o2/log, and the one before in
.ioquake3-o2/log.old.

Better looking or faster
------------------------
These are off or low to make it faster.  Type them in the console, which the ~ key
opens.  The game remembers them:

    /r_dynamiclight 1        light from rockets and explosions
    /cg_shadows 1            shadows under players
    /cg_marks 1              bullet holes and scorches
    /cg_brassTime 2500       flying shells
    /cg_draw3dIcons 1        3D icons in the status bar
    /r_lodbias 0             detailed models

If you copy a q3config.cfg from another computer, the slow settings in it are
changed once.  The console lists them.

Running a server
----------------
ioq3ded-o2 is a server for others to join, without graphics or sound.  Start it in
a terminal with a map:

    /usr/local/bin/ioq3ded-o2 +map q3dm7

That's for your own network.  To list it on the internet, add +set dedicated 2
before +map.  Type status to see who is playing, and quit to stop it.  To join from
the game on another machine, open the console with the ~ key and type
/connect and the server's address.

Removing it
-----------
    versions remove ioquake3_o2

This leaves the game's files that you copied, and your settings.

Source code and licence
-----------------------
This program is free software under the GNU General Public License, version 2.
See COPYING.txt.  There is no warranty.  Notices for the libraries in it are in
NOTICES.txt.

The source code, with more about settings and problems:

    https://github.com/mzryz/ioq3	(branch o2)

It is based on ioquake3, https://ioquake3.org, and is not supported by its authors,
id Software or SGI.
