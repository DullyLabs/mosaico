# The remote in 3D

A page that shows each feature on a 3D model of the remote. The screen runs the remote's own `ui.c`, compiled to WebAssembly, so it opens the real menus. You can also click the screen, AI and BOOT yourself.

![The AI button and the screen](../../pr-assets/dji-osmo-pocket-3-remote/tour/light.jpg)

Serve `site/` with any web server and open it in Chrome.

| Key | Does |
|---|---|
| A | Plays all the chapters in a row |
| R | Plays this chapter again |
| Arrows | Previous or next chapter |
| Space | Pause |
| B | Light or dark background |
| H | Hides the text |
| F | Full screen |

To film the chapters in 4K at 60 frames a second, without the text:

```sh
uv run --script render.py FOLDER [light|dark] [CHAPTER...]
```

After a change to the remote's screens or to `models.py`, run `make`. It needs emscripten and uv.

The camera and its view are made up. The picture here moves 10 times a second. On the real remote that is about once a second, and about 5 while you steer or track.
