# Performance

At the default 4 Hz redraw rate gpuwatch used about 8 to 10 % of one CPU
core in fullscreen on a 3840×2160 display at 125 % scaling, measured on a
busy system. Most of that is per-frame work in Qt itself: on Wayland Qt
clears and copies the repainted area of its buffers, which grows with the
number of pixels, so 4K costs more than a smaller window. In a window of
1920×1080 device pixels 30 fps took about 13 % and 60 fps about 25 %.
The charts' min..max bands are filled column by column by gpuwatch
itself: as polygons, Qt's fill took most of a repaint, and more the
longer a series ran. At 30 fps in a window of 1600×1000 on a Core
i5-9500 that was 42 % of a core after 5 minutes and 43 to 55 % after 16,
against 20 % and 19 to 21 % now.
"Smooth" draws wider antialiased lines and bands and costs several times
the drawing time. Reading the sensors is negligible (below 0.1 % of a
core at 4 Hz).
