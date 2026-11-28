"""Makes the Raster FPS app icon from a frame the game renders itself.

The picture is drawn by the game's own rasterizer, like everything else in it:
one of our 3D soldiers from behind, close up, against Emberforge's burning evening
sky, with a RASTER badge in the game's pixel font (MainWindow::renderAppIcon).

    1.  fps_game --app-icon frame.png 3.14 0.38        (yaw, pitch: the shot used)
    2.  python tools/make_app_icon.py frame.png          (needs Pillow)

This script only cuts and sizes it for Android:
  * adaptive icon (Android 8+): the middle 600 x 600 of the frame is the 108 dp
    background layer; the launcher shows the inner two thirds in its own shape
    (circle, squircle ...), where the soldier and the badge are. The foreground
    layer is empty.
  * legacy icon (Android 7 and older): that inner two thirds, 48 dp.
  * tools/app_icon_512.png: a 512 px preview (the Play Store size).
"""
import os, sys
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
RES = os.path.join(HERE, '..', 'android', 'res')
DENSITIES = (('mdpi', 1), ('hdpi', 1.5), ('xhdpi', 2), ('xxhdpi', 3), ('xxxhdpi', 4))


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    frame = Image.open(sys.argv[1]).convert('RGB')
    w, h = frame.size
    side = min(600, w, h)
    sq = frame.crop(((w - side) // 2, (h - side) // 2, (w - side) // 2 + side, (h - side) // 2 + side))
    inner = sq.crop((side // 6, side // 6, side - side // 6, side - side // 6))     # what a launcher shows
    empty = Image.new('RGBA', (8, 8), (0, 0, 0, 0))
    for name, k in DENSITIES:
        d = os.path.join(RES, 'mipmap-' + name)
        os.makedirs(d, exist_ok=True)
        n = int(108 * k)
        sq.resize((n, n), Image.LANCZOS).save(os.path.join(d, 'ic_launcher_background.png'))
        empty.resize((n, n)).save(os.path.join(d, 'ic_launcher_foreground.png'))
        m = int(48 * k)
        inner.resize((m, m), Image.LANCZOS).save(os.path.join(d, 'ic_launcher.png'))
    inner.resize((512, 512), Image.LANCZOS).save(os.path.join(HERE, 'app_icon_512.png'))
    print('icons written under', os.path.normpath(RES))


if __name__ == '__main__':
    main()
