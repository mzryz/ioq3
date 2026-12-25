ioquake3 for SGI IRIX
Quake III Arena
=====================

This is the program only.  You need your own copy of the game for its files.

What you need
-------------
- IRIX 6.5 and an R5000, R8000, R10000 or later processor (MIPS IV)
- graphics with OpenGL
- pak0.pk3 to pak8.pk3 from the "baseq3" folder of Quake III Arena, updated
  to 1.32

It has only been tested on an Octane with two R12000 processors, V12 graphics
and IRIX 6.5.30.  Other machines may work, but nobody has tried them yet.

Installing the game's files
---------------------------
As root, for everyone:

    cp pak[0-8].pk3 /usr/local/games/ioquake3/baseq3
    chmod 644 /usr/local/games/ioquake3/baseq3/*.pk3

Or only for you, in .ioquake3/baseq3 in your home folder.  If they are already in
.q3a/baseq3 in your home folder, there's nothing to do.  If they are somewhere
else, start the game once in a terminal with Q3 set to the folder that has
"baseq3" in it.  It remembers that.  In csh or tcsh:

    env Q3=/where/they/are /usr/local/bin/ioquake3

Team Arena hasn't been tried.

Playing
-------
Choose Find > Games on the Toolchest, and open Quake_III_Arena.  If its icon looks
like any other program, log out and in again.  Or in a terminal:

    /usr/local/bin/ioquake3

The first time it opens a 640x480 window.  For the whole screen:

    /usr/local/bin/ioquake3 +set r_fullscreen 1

The game remembers this.  If the monitor shows nothing, start it with
+set r_videoSwitch 0.

With two or more processors, the first start turns on r_smp and s_mixThread, which
draw and mix sound on another one.  Smooth edges are off: +set r_smoothEdges 2
turns them on, and costs some speed.

Your settings, screenshots and demos are in .ioquake3/baseq3 in your home folder.
It starts with new settings.  To use old ones, copy your q3config.cfg there.
What the last run said is in .ioquake3/log, and the one before in .ioquake3/log.old.

Running a server
----------------
ioq3ded is a server for others to join, without graphics or sound.  Start it in a
terminal with a map:

    /usr/local/bin/ioq3ded +map q3dm7

That's for your own network.  To list it on the internet, add +set dedicated 2
before +map.  Type status to see who is playing, and quit to stop it.  To join from
the game on another machine, open the console with the ~ key and type
/connect and the server's address.

Removing it
-----------
    versions remove ioquake3

This leaves the game's files that you copied, and your settings.

Source code and licence
-----------------------
This program is free software under the GNU General Public License, version 2.
See COPYING.txt.  There is no warranty.  Notices for the libraries in it are in
NOTICES.txt.

The source code, with more about settings and problems:

    https://github.com/mzryz/ioq3	(branch irix)

It is based on ioquake3, https://ioquake3.org, and is not supported by its authors,
id Software or SGI.
