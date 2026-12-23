# Anti-aliasing Quake 3 on an SGI V12

The V12 (VPro Odyssey) has no multisampling, and full-scene anti-aliasing (FSAA) at least halved our frame
rate. So this port leaves the picture alone and draws anti-aliased, textured **lines** over the edges of
walls, curves, doors and models. That costs 11 to 14% of the speed instead of 48 to 69%.

The code is in `code/renderergl1/tr_edges.c`, and the setting is `r_smoothEdges` (0, 1 or 2, off by default).

**Test machine:** Octane, 2x 400 MHz R12000, V12 with 128 MB (`VPRO/B/128`), IRIX 6.5. All speeds are
fullscreen timedemos of 1260 frames with `r_smp 1`, `s_mixThread 1`, `r_picmip 1`, `r_dynamiclight 0`, pre-lit
walls (`r_bakeLight 1`) and `r_noSwap 1`, which skips showing the frames so that the monitor's refresh rate
doesn't limit them.

## What the card offers

- The driver lists no multisample extension, so Quake's `r_ext_multisample` does nothing.
- There is no multitexture either. Quake normally draws a wall twice, once for the texture and once for the light.
- It can draw anti-aliased lines (`GL_LINE_SMOOTH`), which CAD wireframes depend on.

## Attempt 1: FSAA

Both methods were **supersampling**: every pixel gets several full samples, textures included.

### Draw larger, then shrink

This is ordered-grid supersampling (OGSS). The scene is drawn once, at 1x2 (2 samples) or 2x2 (4 samples)
the size, then copied to a texture with `glCopyTexSubImage2D` in strips and drawn back at normal size with
bilinear filtering.

There are no framebuffer objects here, so the large picture needs a real window. In fullscreen the monitor
shows only a corner of the 1600x1200 desktop, and the rest of the window sat in the part nobody sees.

### Accumulation buffer

The scene is drawn 2 or 4 times, each shifted by a fraction of a pixel in the projection matrix, and added up
with `glAccum`. The 4-sample version used a rotated grid, which is better on nearly level or upright edges.

### Results at 640x480

| Method | Samples | Speed | Render thread per frame |
|---|---|---|---|
| None | 1 | 104 fps | 8.8 ms |
| Larger, 1x2 | 2 | 54 fps | 17.7 ms |
| Larger, 2x2 | 4 | 32 fps | 30 ms |
| Accumulation | 2 | not finished in time | 89 ms |
| Accumulation | 4 | not finished in time | 123 ms |

### Why it was slow

A small test program timed the steps on their own:

| Step | 640x960 | 1280x960 |
|---|---|---|
| Copy the picture to a texture | 9.2 ms | 18.4 ms |
| Draw it back at 640x480 | 1.8 ms | 2.7 ms |

- **The copy is the bottleneck.** It runs at about 66 million pixels per second whatever the texture format.
  At 1x2 the copy alone takes longer than drawing the whole normal frame.
- **`glCopyPixels` doesn't help.** Shrinking 640x960 with it took 12.5 ms, and 1280x960 took 73.8 ms.
- **2x2 also looked wrong.** Halving in one direction averages properly, but halving in both at once left about
  1 pixel in 7 black or wrong in the test. It would need two steps, so even more time.
- **Accumulation behaves like software.** SGI advertised a hardware accumulation buffer, but these times
  don't fit one. We tried one format, 24 bits per colour, so another might do better.

At 17.7 ms, 640x480 with 2 samples was slower than plain 1024x768 (about 14 ms), which has more pixels anyway.
FSAA was removed.

## Attempt 2: smooth only the edges

Textures are already filtered, so most visible jaggies are where polygons end. The idea is close to Matrox's
Fragment Anti-Aliasing on the Parhelia, which spends extra samples only on edge pixels. The V12 can't do that,
but it can draw a smooth line there.

### The trick

Once the solid surfaces are drawn, and before the see-through ones, each chosen edge is drawn again as a
1-pixel line with **the surface's own texture and colour**:

```c
glEnable( GL_LINE_SMOOTH );
glBlendFunc( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA );
glLineWidth( 1 );
glDrawArrays( GL_LINES, first, count );
```

`GL_LINE_SMOOTH` turns how much of a pixel the line covers into alpha. One half of the line lies on its own
surface, where it can't be seen. The other half fades into whatever is behind, which hides the steps.

Three details make it work:

- **One pass.** A line has to match its surface in one draw. Walls qualify because `tr_bake.c` has already
  combined texture and light into one texture.
- **Depth.** The lines are scaled 0.2% towards the eye (`EDGE_NEARER`, 0.998), so they pass the depth test
  against their own surface without moving on the screen.
- **Texture blur.** A line only knows how fast the texture changes along it, not across it. On a floor seen
  from a low angle it picks a mipmap that is far too sharp, which gave specks. A LOD bias of 1.5 fixes that,
  through `GL_SGIX_texture_lod_bias` on VPro or `GL_EXT_texture_lod_bias` elsewhere.

### Which edges get a line

**Walls** are worked out once, when the map loads. Edges are matched by their corner positions, and dropped if
a surface simply continues across them. In the test demo's map 14,158 of 44,010 edges were left, found in about
0.22 seconds. `r_smoothEdges 1` also skips inside corners, such as where a wall meets the floor; 2 keeps them.
It also keeps edges where a flat surface goes on with another texture, such as a floor and its trim.

Where two walls meet, both have a line in the same place, but only one is drawn. Beyond the edge the other wall
can be nearer than the line, which hides it, and then the second line would be drawn over the good one. On an
inside corner the wall seen from the lowest angle gets the line, on an outside corner the one facing the viewer
most, and on a flat surface the one on the viewer's side.

**Curves** (arches, pillars) change with distance and viewpoint, so they are done every frame. A line is drawn
around open rims and wherever a triangle facing the viewer meets one facing away: the silhouette.

**Players, weapons and items** use the same silhouette test. Which triangles are neighbours is stored at load
time, and the lines use the vertex colours from that frame's lighting.

**Doors, lifts and pendulums** are treated like walls, but matched only within their own part and moved with it.

### Results

| | Off | `r_smoothEdges 2` | Cost |
|---|---|---|---|
| 640x480 | 102 to 110 fps | 90 to 94 fps | about 14% |
| 800x600 | 94 fps | 83 fps | about 11% |

The 640x480 figures are from several sessions, and runs vary by a few percent. The 800x600 ones are single
runs from different sessions, so treat that cost as approximate.

That's about 1.5 ms per frame at 640x480, for roughly 1,100 lines in each view. Walls are most of the cost;
curves, models and doors each added less than the runs vary.

### Is it really the CAD hardware?

Probably, but we only measured the result. Anti-aliased lines are basic CAD work, and the V12 draws them
textured, blended and depth-tested quickly enough for this. We haven't timed smooth lines against plain ones,
or profiled the card. Two other things matter as much: there are few lines, and nothing is copied back from
the screen.

## Bugs worth knowing about

- **Dark lines on walls seen almost edge-on.** Quake still submits walls turned slightly away and lets OpenGL
  cull them. OpenGL doesn't cull lines, so those need their own facing test.
- **Dark lines across doors and pendulums.** They're built from blocks with hidden, often black, sides between
  them. Those edges have to be found and left out.
- **White outlines on one player skin.** Its second layer darkens the first, so one line can't match it. Such
  skins are skipped.

- **Little teeth along stairs.** Both walls at an edge drew a line, and the worse one often covered the better
  one. Now one is chosen for each view, as described above.
- **Light lines along dark trim.** Right at the edge of a wall its texture has often started again, so the line
  got the colour of the opposite side. Lines now read the texture half a texel further in.
- **Long walls without lines.** Walls too long for one page of pre-lit texture were left out, so they got no
  lines either. They now keep less detail along their length instead.

To check the first two, the same views were drawn at 2560x1920 on a PC and scaled down as a reference. Allowing for
a shift of up to half a pixel, since a line moves its edge outwards by about that much, the new way was closer
to the reference in all 8 views that were scored.

## What it doesn't do

- See-through textures such as grates stay jagged, because their edges are in the texture.
- Surfaces with several layers or moving reflections, such as the shiny doors in q3dm12, are skipped.
- So are walls while a moving light shines on them.
- Where two surfaces cut through each other there is no edge to draw.
- It doesn't calm shimmering inside textures, which supersampling would.

## Try it

    ./play +set r_smoothEdges 2

Or type `/r_smoothEdges 2` in the console, then `/vid_restart`. To compare while playing, these take effect
at once: `/r_smoothEdgeWidth 0` hides the lines, and `/r_smoothEdgeWidth 1` brings them back.
