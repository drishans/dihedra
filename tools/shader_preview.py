"""Numpy port of App/Render/Shaders.metal for quick look checks. Keep in sync by hand.

Usage: python3 tools/shader_preview.py out.png [camera.png]

Rows: the glass, the bells and the strings looks, then the camera, at the
same settings. The camera row uses camera.png, or a built-in test card stored
sideways the way a camera delivers it in portrait, so it only looks upright
if the shader levels it. A fractional k shows the seam at 6 o'clock, and so
does the sixth tile, a whole k with the thumb pushed into rough feedback
(on the glass only; the other looks keep their seams shut). The seventh is
two fingers playing: a held one bowing up and to the right, its ring
spreading from where it struck and its wake dragging the picture, and the
fading ring of a note let go, in every mirror. The last is half way through
a switch to the next row's instrument.
"""
import sys
import numpy as np
from PIL import Image, ImageDraw

TAU = 6.28318530718
CAMERA_SCALE = 0.8
SEAM_OPEN = 0.5  # kSeamOpen in core/include/dihedra/Tuning.h
WAKE_REACH = 0.35
WAKE_SECONDS = 0.15
WAKE_MAX = 0.25
RING_WIDTH = 0.045
RING_BEND = 0.03
RING_BRIGHT = 0.55
GLOW_REACH = 0.12
GLOW_BRIGHT = 0.35


def fold(px, py, k):
    r = np.hypot(px, py)
    # Angle measured from straight up, clockwise, in (0, 2pi]; the wrap
    # (and the seam when k is fractional) sits at 6 o'clock.
    a = np.arctan2(px, py) + np.pi
    w = np.pi / k
    m = np.mod(a, 2 * w)
    m = np.where(m > w, 2 * w - m, m)
    return r * np.cos(m), r * np.sin(m)


def fold_k(k, rough):
    # The core's foldK (Fold.h), which the shader gets as a uniform. Rough
    # feedback pulls the sound flat, and the fold with it; not at k = 1.
    k = max(k, 1.0)
    return k - SEAM_OPEN * rough * min(max(k - 1.0, 0.0), 1.0)


def smoothstep(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0), 0.0, 1.0)
    return t * t * (3 - 2 * t)


def wake(fx, fy, k, wake_v, wake_at):
    # wake_v is already folded into the first wedge, as the core sends it.
    vx, vy = wake_v
    speed = np.hypot(vx, vy)
    if speed < 1e-4:
        return fx, fy
    tx, ty = fold(np.array(wake_at[0]), np.array(wake_at[1]), k)
    d2 = (fx - tx) ** 2 + (fy - ty) ** 2
    reach = np.exp(-d2 / (WAKE_REACH * WAKE_REACH))
    drag = WAKE_MAX * np.tanh(speed * WAKE_SECONDS / WAKE_MAX)
    return fx - vx * (drag / speed) * reach, fy - vy * (drag / speed) * reach


def ring_bend(fx, fy, k, lights):
    bx, by = fx.copy(), fy.copy()
    for l in lights:
        if l["ring"] <= 0.0:
            continue
        cx, cy = fold(np.array(l["at"][0]), np.array(l["at"][1]), k)
        dx, dy = fx - cx, fy - cy
        r = np.hypot(dx, dy)
        x = (r - l["radius"]) / RING_WIDTH
        b = RING_BEND * l["ring"] * x * np.exp(-x * x) / np.maximum(r, 1e-4)
        bx, by = bx + dx * b, by + dy * b
    return bx, by


def rainbow(t):
    return 0.5 + 0.5 * np.cos(TAU * (t + np.array([0.00, 0.33, 0.67])))


def voice_light(fx, fy, k, lights):
    light = np.zeros(fx.shape + (3,))
    for l in lights:
        tint = 0.4 + 0.6 * rainbow(0.8 * l["hue"])
        if l["ring"] > 0.0:
            cx, cy = fold(np.array(l["at"][0]), np.array(l["at"][1]), k)
            x = (np.hypot(fx - cx, fy - cy) - l["radius"]) / RING_WIDTH
            light += tint * (RING_BRIGHT * l["ring"] * np.exp(-x * x))[..., None]
        if l["glow"] > 0.0:
            gx, gy = fold(np.array(l["glow_at"][0]), np.array(l["glow_at"][1]), k)
            g2 = (fx - gx) ** 2 + (fy - gy) ** 2
            light += tint * (GLOW_BRIGHT * l["glow"] * np.exp(-g2 / (GLOW_REACH * GLOW_REACH)))[..., None]
    return light


def rotate(x, y, angle):
    c, s = np.cos(angle), np.sin(angle)
    return c * x - s * y, s * x + c * y


def palette(t):
    a = np.array([0.5, 0.5, 0.5])
    b = np.array([0.45, 0.45, 0.45])
    c = np.array([1.0, 1.0, 1.0])
    d = np.array([0.00, 0.33, 0.67])
    return a + b * np.cos(TAU * (c * t[..., None] + d))


def glass(fx, fy, time, k, fine):
    zoom = 1.25 + 0.2 * fine
    qx, qy = rotate(fx, fy, 0.03 * time + 0.5 * fine)
    qx, qy = qx * zoom, qy * zoom

    # Flowing base layer: domain-warped interference that fills the screen.
    wx = qx + 0.35 * np.sin(qy * 2.1 + time * 0.11)
    wy = qy + 0.35 * np.sin(qx * 1.7 - time * 0.09)
    v = (np.sin(wx * 3.1 + time * 0.07) + np.sin(wy * 2.7 - time * 0.05)
         + np.sin((wx + wy) * 2.2 + time * 0.04))
    # Glass-like cells: bright panes with dark leading between them.
    bands = v * 1.4
    cell = np.abs(np.mod(bands, 1.0) - 0.5) * 2.0          # 0 at edges, 1 at centers
    leading = np.clip((cell - 0.08) / 0.25, 0.0, 1.0)
    leading = leading * leading * (3 - 2 * leading)
    pane = np.floor(bands + 0.5)  # color steps hide under the leading

    # Drifting gems on top.
    glow = np.zeros_like(qx)
    for i in range(5):
        fi = float(i)
        cx = np.sin(time * 0.071 * (fi + 1.3) + fi * 1.7) * (0.3 + 0.15 * fi)
        cy = np.cos(time * 0.053 * (fi + 0.7) + fi * 2.3) * (0.3 + 0.15 * fi)
        d2 = (qx - cx) ** 2 + (qy - cy) ** 2
        glow += 0.006 / (0.003 + d2)

    r = np.hypot(qx, qy)
    t = 0.11 * pane + 0.05 * v + 0.15 * r + 0.015 * time + 0.09 * k + 0.08 * fine
    col = palette(t)
    light = (0.25 + 0.75 * leading) * (0.75 + 0.25 * np.cos(cell * 3.0))
    return col * light[..., None] + (1.0 - np.exp(-0.5 * glow))[..., None] * np.array([1.0, 0.95, 0.85])


def bells(fx, fy, time, k, fine, kf):
    zoom = 1.25 + 0.2 * fine
    qx, qy = rotate(fx, fy, 0.02 * time + 0.5 * fine)
    qx, qy = qx * zoom, qy * zoom
    r = np.hypot(qx, qy)
    # Hammer marks, and turned rings with dark grooves between them.
    dent = np.sin(qx * 17.0 + np.sin(qy * 5.0)) * np.sin(qy * 19.0 + np.sin(qx * 4.0))
    # The rings scallop once a wedge of the fold (kf), so the fold shows.
    scallop = np.cos(2.0 * kf * np.arctan2(fy, fx)) * smoothstep(0.0, 0.4, r)
    rings = r * 7.0 + 0.12 * dent + 0.3 * scallop
    band = np.mod(rings, 1.0)
    groove = smoothstep(0.0, 0.12, band) * (1.0 - smoothstep(0.88, 1.0, band))
    t = 0.07 * np.floor(rings) + 0.06 * dent + 0.09 * k + 0.05 * fine + 0.01 * time
    col = np.array([0.55, 0.40, 0.22]) + np.array([0.35, 0.28, 0.18]) * np.cos(
        TAU * (t[..., None] + np.array([0.0, 0.08, 0.2])))
    patina = smoothstep(0.6, 1.4, np.sin(qx * 3.1 + time * 0.03) + np.sin(qy * 2.3 - time * 0.02) + 0.5 * dent)
    col = col * (1 - 0.55 * patina)[..., None] + np.array([0.22, 0.52, 0.47]) * (0.55 * patina)[..., None]
    sheen = (0.5 + 0.5 * np.cos(2.0 * np.arctan2(qy, qx) + 2.0 * r - 0.05 * time)) ** 8
    light = (0.3 + 0.7 * groove) * (0.8 + 0.2 * dent)
    return col * light[..., None] + (0.35 * sheen * groove)[..., None] * np.array([1.0, 0.92, 0.75])


def strings(fx, fy, time, k, fine):
    zoom = 1.25 + 0.2 * fine
    qx, qy = rotate(fx, fy, 0.015 * time + 0.5 * fine)
    qx, qy = qx * zoom, qy * zoom
    col = np.zeros(fx.shape + (3,)) + np.array([0.035, 0.03, 0.09])
    for s in (0, 1):
        angle = 0.35 if s == 0 else 1.25
        ax, ay = np.cos(angle), np.sin(angle)
        spacing = 0.075 if s == 0 else 0.11
        a = qx * ax + qy * ay
        c = (qx * -ay + qy * ax) / spacing
        index = np.floor(c + 0.5)
        sway = 0.12 * np.sin(a * 3.0 + time * (0.3 + 0.05 * index) + index * 1.7)
        x = c + sway - index
        strand = np.exp(-x * x / 0.012)
        t = 0.05 * index + 0.3 * s + 0.09 * k + 0.05 * fine + 0.01 * time
        hue = np.array([0.62, 0.45, 0.42]) + np.array([0.38, 0.32, 0.28]) * np.cos(
            TAU * (t[..., None] + np.array([0.0, 0.12, 0.3])))
        col += hue * (strand * (0.75 + 0.25 * np.sin(a * 9.0 + index)))[..., None]
    return col


def looks(fx, fy, time, k, fine, kf, weights):
    col = np.zeros(fx.shape + (3,))
    if weights[0] > 1e-3:
        col += weights[0] * glass(fx, fy, time, k, fine)
    if weights[1] > 1e-3:
        col += weights[1] * bells(fx, fy, time, k, fine, kf)
    if weights[2] > 1e-3:
        col += weights[2] * strings(fx, fy, time, k, fine)
    return col


def mirrored(t):
    # Metal's mirrored_repeat address mode on normalized coordinates.
    return 1.0 - np.abs(np.mod(t, 2.0) - 1.0)


def sample_linear(image, u, v):
    h, w = image.shape[:2]
    x = mirrored(u) * w - 0.5
    y = mirrored(v) * h - 0.5
    x0 = np.floor(x).astype(int)
    y0 = np.floor(y).astype(int)
    ax = (x - x0)[..., None]
    ay = (y - y0)[..., None]
    x0c, x1c = np.clip(x0, 0, w - 1), np.clip(x0 + 1, 0, w - 1)
    y0c, y1c = np.clip(y0, 0, h - 1), np.clip(y0 + 1, 0, h - 1)
    top = image[y0c, x0c] * (1 - ax) + image[y0c, x1c] * ax
    bottom = image[y1c, x0c] * (1 - ax) + image[y1c, x1c] * ax
    return top * (1 - ay) + bottom * ay


def camera_view(fx, fy, k, fine, image, angle):
    # Turn the fold's wedge (k is the fold's) to face the camera's right, so
    # at k = 1 the screen's right half shows the camera's right half as it is.
    zoom = 1.25 + 0.2 * fine
    qx, qy = rotate(fx, fy, 0.5 * fine - 0.5 * np.pi / k)
    qx, qy = qx * zoom, qy * zoom
    # Level the image: a clockwise turn on screen is a counterclockwise sample.
    qx, qy = rotate(qx, qy, angle)
    qx, qy = qx * CAMERA_SCALE, qy * CAMERA_SCALE
    h, w = image.shape[:2]
    short = min(w, h)
    u = 0.5 + 0.5 * qx * short / w
    v = 0.5 - 0.5 * qy * short / h
    return sample_linear(image, u, v)


def shade(W, H, time, k, fine, camera=None, mix=1.0, angle=0.0, rough=0.0,
          wake_v=(0.0, 0.0), wake_at=(0.0, 0.0), weights=(1.0, 0.0, 0.0), lights=()):
    ys, xs = np.mgrid[0:H, 0:W].astype(np.float32) + 0.5
    s = 0.5 * min(W, H)
    px = (xs - 0.5 * W) / s
    py = -(ys - 0.5 * H) / s
    # The core opens the seam only as far as the glass is showing.
    kf = fold_k(k, rough * weights[0])
    fx, fy = fold(px, py, kf)
    gx, gy = ring_bend(*wake(fx, fy, kf, wake_v, wake_at), kf, lights)

    col = np.zeros((H, W, 3))
    if camera is None or mix < 1.0:
        col = looks(gx, gy, time, k, fine, kf, weights)
    if camera is not None:
        m = mix * mix * (3 - 2 * mix)
        col = col * (1 - m) + camera_view(gx, gy, kf, fine, camera, angle) * m
    col = col + voice_light(fx, fy, kf, lights)

    # Gentle vignette.
    rr = np.hypot(px, py)
    col *= (1.0 - 0.35 * np.clip(rr - 0.6, 0.0, 1.0))[..., None]
    return np.clip(col, 0.0, 1.0)


def test_card():
    """An upright portrait scene, returned sideways as a portrait camera buffer is."""
    w, h = 360, 640
    img = Image.new("RGB", (w, h))
    d = ImageDraw.Draw(img)
    for y in range(h // 2):  # sky
        g = y / (h / 2)
        d.line([(0, y), (w, y)], fill=(int(40 + 60 * g), int(90 + 80 * g), int(200 - 20 * g)))
    d.rectangle([0, h // 2, w, h], fill=(60, 120, 50))  # ground
    d.ellipse([w - 120, 40, w - 40, 120], fill=(250, 210, 60))  # sun, top right
    d.polygon([(w // 2, 170), (w // 2 - 50, 260), (w // 2 + 50, 260)], fill=(240, 240, 240))  # arrow up
    d.rectangle([w // 2 - 18, 260, w // 2 + 18, 330], fill=(240, 240, 240))
    d.rectangle([20, h - 120, 130, h - 40], fill=(200, 60, 60))  # red box, bottom left
    # A camera in portrait delivers this a quarter turn counterclockwise,
    # and the capture system asks for a 90 degree clockwise turn.
    return np.asarray(img.rotate(90, expand=True), dtype=np.float32) / 255.0, np.pi / 2


# Two fingers playing. A held one struck at the upper right and is bowing up
# and to the right at a brisk 2.5, so its wake drags the picture and it
# glows; its ring has spread a little. A note let go at the lower left has a
# wider, fainter ring. Hues follow the notes (Touches.h's noteAt).
PLAYING = dict(
    wake_at=(0.45, 0.5), wake_v=(1.6, 1.9),
    lights=[dict(at=(0.3, 0.35), radius=0.3, ring=0.6, glow_at=(0.45, 0.5), glow=0.9, hue=4 / 14),
            dict(at=(-0.5, -0.2), radius=0.55, ring=0.35, glow_at=(-0.5, -0.2), glow=0.1, hue=5 / 14)])


if __name__ == "__main__":
    out = sys.argv[1]
    if len(sys.argv) > 2:
        camera, angle = np.asarray(Image.open(sys.argv[2]).convert("RGB"), dtype=np.float32) / 255.0, 0.0
    else:
        camera, angle = test_card()
    rows = []
    for look, source in ((0, None), (1, None), (2, None), (0, camera)):
        tiles = []
        for k, fine, rough, extra in [(1, 0.0, 0.0, None), (3, 0.0, 0.0, None),
                                      (3.5, 0.0, 0.0, None), (5, 0.5, 0.0, None),
                                      (8, -0.5, 0.0, None), (3, 0.0, 0.6, None),
                                      (3, 0.0, 0.0, "playing"), (3, 0.0, 0.0, "switch")]:
            weights = [0.0, 0.0, 0.0]
            weights[look] = 1.0
            kwargs = {}
            if extra == "playing":
                kwargs = PLAYING
            elif extra == "switch":
                weights[look] = 0.5
                weights[(look + 1) % 3] = 0.5
            img = shade(300, 400, 40.0, k, fine, camera=source, angle=angle, rough=rough,
                        weights=tuple(weights), **kwargs)
            tiles.append((img * 255).astype(np.uint8))
        rows.append(np.concatenate(tiles, axis=1))
    Image.fromarray(np.concatenate(rows, axis=0)).save(out)
