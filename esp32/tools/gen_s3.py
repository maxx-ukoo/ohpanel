#!/usr/bin/env python3
"""Generate the ESP32-S3-4848S040 display design and compact asset package.

The S3 panel shares the command-driven Engine with the Nextion design. Its
renderer uses the same layout description (promoted from the EU 480x320 design
to 480x480) and the same .zi fonts, but pictures are transparent RGBA sources
packed as zlib-compressed RGB565+alpha records. Identical pictures are stored
once and referenced by every Nextion picture id that resolves to them.

Outputs (all deterministic):
  www/layout-s3-4848s040.json
  boards/s3/display-manifest-s3-4848s040.json
  components/app_display_s3/src/s3_assets.bin  (embedded on the S3 build)

Run standalone (needs Pillow/numpy; the PlatformIO hook falls back to the
system Python when its own interpreter lacks them):
  python3 tools/gen_s3.py --all
"""

import copy
import hashlib
import json
import os
import pathlib
import shutil
import struct
import sys
import zlib

# Resolve ROOT when running via PlatformIO (where __file__ may not be defined)
if '__file__' in dir():
    ROOT = pathlib.Path(__file__).resolve().parent.parent
else:
    # When run via PlatformIO extra_scripts, __file__ is not defined;
    # use the current working directory's parent to find the project root.
    ROOT = pathlib.Path.cwd()
    # Walk up to find the project root (contains .pio or is the project dir)
    for p in pathlib.Path.cwd().parents:
        if (p / '.pio').exists() or (p / 'platformio.ini').exists():
            ROOT = p
            break
NEXTION = ROOT / "boards" / "nspanel" / "nextion"
ASSETS = NEXTION / "assets"
S3 = ROOT / "boards" / "s3"
VARIANT = "s3-4848s040"
LAYOUT = ROOT / "www" / f"layout-{VARIANT}.json"
MANIFEST = S3 / f"display-manifest-{VARIANT}.json"
BIN = ROOT / "components" / "app_display_s3" / "src" / "s3_assets.bin"
FONTS = ROOT / "build" / "s3-fonts"
MAGIC = b"OHS3A2\0\0"


def _shift(v):
    return v + 15, round(v * 1.5)


def _component_group(name):
    for prefix in ("tile", "card", "chip", "row", "side", "relay"):
        suffix = name[len(prefix):] if name.startswith(prefix) else ""
        digits = len(suffix) - len(suffix.lstrip("0123456789"))
        if digits and suffix[digits:digits + 1] == "_":
            return prefix + suffix[:digits]
    return None


def _transform_geometry(node, boxes=False):
    """x += 15, y = round(y * 1.5); widths and heights stay as they are."""
    if isinstance(node, dict):
        if boxes:
            # boxes maps page -> name -> [x, y, w, h]
            return {k: _transform_box_list(v) if isinstance(v, dict) else v for k, v in node.items()}
        out = {}
        for k, v in node.items():
            out[k] = _transform_geometry(v)
        if isinstance(out.get("x"), (int, float)) and isinstance(out.get("y"), (int, float)):
            out["x"] = out["x"] + 15
            out["y"] = round(out["y"] * 1.5)
        return out
    if isinstance(node, list):
        return [_transform_geometry(v) for v in node]
    return node


def _transform_box_list(node):
    if isinstance(node, dict):
        out = {}
        for k, v in node.items():
            if isinstance(v, list) and len(v) == 4 and all(isinstance(n, (int, float)) for n in v):
                x, y, w, h = v
                out[k] = [x + 15, round(y * 1.5), w, h]
            else:
                out[k] = _transform_box_list(v)
        anchors = {}
        for name, box in node.items():
            group = _component_group(name)
            if group and name.endswith("_pic") and isinstance(box, list) and len(box) == 4:
                anchors[group] = (box[1], out[name][1])
        for name, box in node.items():
            group = _component_group(name)
            if group in anchors and isinstance(box, list) and len(box) == 4:
                source_y, target_y = anchors[group]
                out[name][1] = target_y + box[1] - source_y
        return out
    return node


def _preserve_page_group_offsets(source_page, transformed_page):
    anchors = {}
    for obj in source_page.get("objects", []):
        name, y = obj.get("n"), obj.get("y")
        group = _component_group(name) if isinstance(name, str) else None
        if group and name.endswith("_pic") and isinstance(y, (int, float)):
            anchors[group] = (y, round(y * 1.5))
    for collection in ("objects", "touch"):
        source_objects = source_page.get(collection, [])
        transformed_objects = transformed_page.get(collection, [])
        for source, transformed in zip(source_objects, transformed_objects):
            name, y = source.get("n"), source.get("y")
            group = _component_group(name) if isinstance(name, str) else None
            if group in anchors and isinstance(y, (int, float)):
                source_y, target_y = anchors[group]
                transformed["y"] = target_y + y - source_y


def _move_obj(obj, x, y, w=None, h=None):
    obj["x"], obj["y"] = x, y
    if w is not None and "w" in obj:
        obj["w"] = w
    if h is not None and "h" in obj:
        obj["h"] = h


def _override_page(page, boxes, name, x, y, w=None, h=None):
    for o in page.get("objects", []):
        if o.get("n") == name:
            _move_obj(o, x, y, w, h)
    for o in page.get("touch", []):
        if o.get("n") == name:
            _move_obj(o, x, y, w, h)
    if boxes is not None and name in boxes:
        b = boxes[name]
        boxes[name] = [x, y, b[2] if w is None else w, b[3] if h is None else h]



def _obj_text(n, x, y, w, h, font, *, pco=65535, bco=65535, sta=0, xc=0, yc=0, txt="", pic=65535):
    return {"n": n, "t": 116, "x": x, "y": y, "w": w, "h": h, "f": font, "pco": pco, "bco": bco,
            "sta": sta, "xc": xc, "yc": yc, "txt": txt, "pic": pic}


def _supplemental_pages(layout, manifest):
    """The layout JSON built for the web preview only covers the previewed pages;
    the firmware also draws boot, blank, volpage, netpage and splash. Build
    those from ohpanel_hmi.py's layout constants (transformed to 480x480)."""
    default_bg = manifest.get("default_background", "aurora")
    bgs = {b["id"]: int(b["pic"]) for b in manifest.get("backgrounds", [])}
    bg_pic = bgs.get(default_bg, 48)
    close_pic = int(manifest.get("pictures", {}).get(default_bg, {}).get("close", {}).get("x", 45))
    restart = manifest.get("pictures", {}).get(default_bg, {}).get("restart", {"off": 51, "on": 52})
    logo = manifest.get("pictures", {}).get(default_bg, {}).get("logo", {})
    logo_pic = int(logo.get("boot", logo.get("dock", 50)))
    pages = layout["pages"]

    # boot: five label/value rows, a QR marker, and the logo at the bottom.
    boot_objs, boot_touch = [], []
    boot_objs.append(_obj_text("status", 42, 39, 250, 35, 4, xc=0, yc=2))
    row_y = [round(y * 1.5) for y in (70, 95, 120, 145, 170)]
    for row, y in zip(("firmware", "device", "ip", "ipv6", "info"), row_y):
        boot_objs.append(_obj_text(f"{row}_text", 42, y, 95, 20, 2, pco=52857, yc=2))
        below = row in ("ipv6", "info")
        end = 462 if below else 322
        boot_objs.append(_obj_text(f"{row}_value", 147, y, end - 147, 20, 1 if row == "ipv6" else 2, yc=2))
    boot_touch.append({"n": "qr_area", "x": 326, "y": 51, "w": 110, "h": 110, "c": "qr_area", "v": "release"})
    boot_objs.append({"n": "logo_pic", "t": 112, "x": 90, "y": 333, "w": 300, "h": 64, "pic": logo_pic})
    pages["boot"] = {"pic": bg_pic, "background": True, "objects": boot_objs, "touch": boot_touch}

    # blank: the black wake page, no objects.
    pages["blank"] = {"pic": 0, "background": False, "objects": [], "touch": []}

    # splash: the display's own startup picture (covered by the firmware at once).
    pages["splash"] = {"pic": 0, "background": False, "objects": [], "touch": []}

    # volpage: title, minus/value/plus, slider, mute button, close.
    vol_objs, vol_touch = [], []
    vol_objs.append(_obj_text("title", 25, 0, 300, 30, 3, pco=50712, yc=2))
    vol_objs.append(_obj_text("value", 91, 87, 298, 64, 5, pco=52857, xc=1))
    vol_objs.append(_obj_text("minus", 27, 87, 64, 64, 5, pco=52857, xc=1))
    vol_objs.append(_obj_text("plus", 389, 87, 64, 64, 5, pco=52857, xc=1))
    vol_objs.append({"n": "slider", "t": 1, "x": 27, "y": 225, "w": 426, "h": 30, "pco": 16384, "bco": 14823,
                     "sta": 1, "pic": 65535, "wid": 14, "hig": 30})
    vol_objs.append({"n": "mute", "t": 98, "x": 25, "y": 390, "w": 430, "h": 48, "f": 7, "pco": 65535,
                     "bco": 50712, "sta": 2, "xc": 1, "yc": 1, "txt": "",
                     "pic": int(restart.get("off", 51))})
    vol_objs.append({"n": "close_hs", "t": 109, "x": 391, "y": 0, "w": 104, "h": 44})
    vol_objs.append({"n": "close", "t": 112, "x": 428, "y": 8, "w": 25, "h": 25, "pic": close_pic})
    for n in ("minus", "plus"):
        vol_touch.append({"n": n, "x": {"minus": 27, "plus": 389}[n], "y": 87, "w": 64, "h": 64,
                          "c": n, "v": "release"})
    vol_touch.append({"n": "mute", "x": 25, "y": 390, "w": 430, "h": 48, "c": "mute", "v": "release"})
    vol_touch.append({"n": "close_hs", "x": 391, "y": 0, "w": 104, "h": 44, "c": "close", "v": "release"})
    vol_touch.append({"n": "close", "x": 428, "y": 8, "w": 25, "h": 25, "c": "close", "v": "release"})
    pages["volpage"] = {"pic": bg_pic, "background": True, "objects": vol_objs, "touch": vol_touch}

    # netpage: title, back arrow hotspot, nine label/value rows, close.
    net_objs, net_touch = [], []
    net_objs.append(_obj_text("title", 25, 0, 300, 30, 3, pco=50712, yc=2))
    net_objs.append({"n": "back_hs", "t": 109, "x": 15, "y": 0, "w": 300, "h": 36})
    for r in range(9):
        y = round((38 + 30 * r) * 1.5)
        net_objs.append(_obj_text(f"row{r + 1}_text", 29, y, 104, 26, 1, pco=52857, yc=1))
        net_objs.append(_obj_text(f"row{r + 1}_value", 133, y, 318, 26, 1, xc=2, yc=1))
    net_objs.append({"n": "close_hs", "t": 109, "x": 391, "y": 0, "w": 104, "h": 44})
    net_objs.append({"n": "close", "t": 112, "x": 428, "y": 8, "w": 25, "h": 25, "pic": close_pic})
    net_touch.append({"n": "back_hs", "x": 15, "y": 0, "w": 300, "h": 36, "c": "back", "v": "release"})
    net_touch.append({"n": "close_hs", "x": 391, "y": 0, "w": 104, "h": 44, "c": "close", "v": "release"})
    net_touch.append({"n": "close", "x": 428, "y": 8, "w": 25, "h": 25, "c": "close", "v": "release"})
    pages["netpage"] = {"pic": bg_pic, "background": True, "objects": net_objs, "touch": net_touch}


def derive():
    eu_layout = json.loads((ROOT / "www" / "layout-eu.json").read_text(encoding="utf-8"))
    eu_manifest = json.loads((NEXTION / "display-manifest-eu.json").read_text(encoding="utf-8"))
    layout = _transform_geometry(copy.deepcopy(eu_layout))
    for name, page in eu_layout.get("pages", {}).items():
        if name in layout.get("pages", {}):
            _preserve_page_group_offsets(page, layout["pages"][name])
    manifest = _transform_geometry(copy.deepcopy(eu_manifest), boxes=True)

    layout["variant"] = VARIANT
    layout["screen"] = [480, 480]
    layout["visible"] = [480, 480]
    manifest["variant"] = VARIANT
    manifest["screen"] = {"w": 480, "h": 480, "visible_w": 480, "visible_h": 480}

    # Fixed-height shapes and groups need their visual centres on the square
    # screen. Move them together with their hotspots and manifest boxes.
    lpages, mpages = layout["pages"], manifest["boxes"]
    if "home" in lpages:
        home = lpages["home"]
        clock = next((obj for obj in home.get("objects", []) if obj.get("n") == "clock"), None)
        if clock:
            clock_font = layout["fonts"][clock["f"]]
            time_width = sum(
                clock_font["widths"][ord(char) - clock_font["first"]] for char in "00:00"
            )
            clock_width = max(clock["w"], time_width + 6)
            if clock_width > clock["w"]:
                extra_width = clock_width - clock["w"]
                _override_page(
                    home, mpages.get("home"), "clock",
                    clock["x"] - extra_width, clock["y"], clock_width, clock["h"],
                )
    if "light" in lpages:
        pg = lpages["light"]
        bx = mpages.get("light")
        _override_page(pg, bx, "wheel_pic", 115, 115, 250, 250)
        # Slider to the right of the wheel, vertically centred with it.
        for n in ("slider", "temp_slider"):
            _override_page(pg, None, n, 185, 111, 110, 258)
    if "thermostat" in lpages:
        pg = lpages["thermostat"]
        bx = mpages.get("thermostat")
        _override_page(pg, bx, "ring_hs", 110, 110, 260, 260)
        _override_page(pg, bx, "now", 155, 172, 170, 76)
        _override_page(pg, bx, "target", 152, 280, 176, 26)
        _override_page(pg, bx, "state_hs", 165, 315, 150, 24)
        _override_page(pg, bx, "minus", 47, 224, 31, 32)
        _override_page(pg, bx, "minus_hs", 35, 212, 56, 56)
        _override_page(pg, bx, "plus", 401, 224, 31, 32)
        _override_page(pg, bx, "plus_hs", 389, 212, 56, 56)
        for n in ("busy1", "busy2", "busy3"):
            _override_page(pg, None, n, {"busy1": 204, "busy2": 228, "busy3": 252}[n], 228, 24, 24)
        _override_page(pg, bx, "power_hs", 192, 357, 96, 30)

    _supplemental_pages(layout, manifest)

    # A deterministic design id, printed in logs and the web UI.
    core = {"layout": layout, "pictures": manifest.get("pictures"), "backgrounds": manifest.get("backgrounds")}
    manifest["design"] = hashlib.sha256(json.dumps(core, sort_keys=True, separators=(",", ":")).encode()).hexdigest()[:8]
    return layout, manifest


def _write_if_changed(path, data):
    if isinstance(data, str):
        data = data.encode("utf-8")
    if path.exists() and path.read_bytes() == data:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def _rgb565_bytes(img):
    """RGB image -> little-endian RGB565 raw pixels."""
    import numpy as np
    from PIL import Image
    a = np.asarray(img.convert("RGB"), dtype=np.uint32)
    rgb = ((a[:, :, 0] >> 3) << 11) | ((a[:, :, 1] >> 2) << 5) | (a[:, :, 2] >> 3)
    return rgb.astype("<u2").tobytes()


def _picture_record(img):
    """RGBA image -> (w, h, flags, raw RGB565 + optional A8)."""
    import numpy as np
    from PIL import Image
    img = img.convert("RGBA")
    a = np.asarray(img, dtype=np.uint8)
    rgb = ((a[:, :, 0].astype(np.uint32) >> 3) << 11) | ((a[:, :, 1].astype(np.uint32) >> 2) << 5) | \
          (a[:, :, 2].astype(np.uint32) >> 3)
    raw = rgb.astype("<u2").tobytes()
    alpha = a[:, :, 3]
    flags = 0
    if bool((alpha < 255).any()):
        flags = 1
        raw += alpha.tobytes()
    w, h = img.size
    return w, h, flags, raw


def _backgrounds():
    sys.path.insert(0, str(ASSETS))
    sys.path.insert(0, str(NEXTION))
    import generate
    import numpy as np
    generate.W = generate.H = 480
    out = {}
    for key, (_, fn) in generate.BACKGROUNDS.items():
        img = generate.to_rgb565(np.clip(fn(), 0, 1))
        out[key] = img.convert("RGBA")
    return out


def _pictures(layout, manifest):
    sys.path.insert(0, str(ASSETS))
    sys.path.insert(0, str(NEXTION))
    import compose
    import generate
    from PIL import Image

    backgrounds = _backgrounds()
    by_id = {}
    for b in manifest["backgrounds"]:
        by_id[int(b["pic"])] = backgrounds[b["id"]]

    style_cache = {}
    for bg, slots in manifest["pictures"].items():
        style_key = "white" if bg == "white" else "dark"
        if style_key not in style_cache:
            style_cache[style_key] = compose.slots(generate.STYLES[bg])
        slot_info = style_cache[style_key]
        for slot, states in slots.items():
            if slot not in slot_info:
                raise SystemExit(f"gen_s3: no source pictures for slot {bg}/{slot}")
            x, y, w, h, pictures = slot_info[slot]
            for state, pid in states.items():
                if state not in pictures:
                    raise SystemExit(f"gen_s3: no source picture for {bg}/{slot}/{state}")
                pic = pictures[state]
                if slot.startswith("weather"):
                    pic = compose.fit_icon(pic, w, h, bottom=slot == "weather_home")
                elif pic.size != (w, h):
                    raise SystemExit(f"gen_s3: {bg}/{slot}/{state}: {pic.size} != {(w, h)}")
                by_id[int(pid)] = pic.convert("RGBA")
    return backgrounds, by_id


def _fonts():
    sys.path.insert(0, str(NEXTION))
    sys.path.insert(0, str(NEXTION / "tools"))
    import fonts
    return fonts.build(str(FONTS))


def build_binary():
    layout, manifest = derive()
    _write_if_changed(LAYOUT, json.dumps(layout, separators=(",", ":"), ensure_ascii=False))
    _write_if_changed(MANIFEST, json.dumps(manifest, separators=(",", ":"), ensure_ascii=False))

    fonts = _fonts()
    _, by_id = _pictures(layout, manifest)

    records = []
    record_index = {}
    id_map = []
    for pid in sorted(by_id):
        w, h, flags, raw = _picture_record(by_id[pid])
        key = (w, h, flags, hashlib.sha256(raw).digest())
        idx = record_index.get(key)
        if idx is None:
            idx = len(records)
            record_index[key] = idx
            records.append((w, h, flags, raw))
        id_map.append((pid, idx))

    header_size = 32
    font_dir_size = 16 * len(fonts)
    rec_dir_size = 20 * len(records)
    map_dir_size = 8 * len(id_map)
    cursor = header_size + font_dir_size + rec_dir_size + map_dir_size

    font_entries, font_data = [], bytearray()
    for fid, raw in enumerate(fonts):
        comp = zlib.compress(raw, 9)
        font_entries.append((fid, 0, len(raw), len(comp), cursor))
        font_data += comp
        cursor += len(comp)
    pic_entries, pic_data = [], bytearray()
    for w, h, flags, raw in records:
        comp = zlib.compress(raw, 9)
        pic_entries.append((w, h, flags, len(raw), len(comp), cursor))
        pic_data += comp
        cursor += len(comp)

    payload_for_crc = bytearray()
    for e in font_entries:
        payload_for_crc += struct.pack("<HHIII", *e)
    for w, h, flags, rsz, csz, off in pic_entries:
        payload_for_crc += struct.pack("<HHHHIII", w, h, flags, 0, rsz, csz, off)
    for pid, idx in id_map:
        payload_for_crc += struct.pack("<II", pid, idx)
    payload_for_crc += font_data + pic_data

    out = bytearray(MAGIC)
    out += struct.pack("<6I", zlib.crc32(payload_for_crc), len(payload_for_crc), len(fonts), len(records),
                       len(id_map), 0)
    out += payload_for_crc
    _write_if_changed(BIN, bytes(out))

    return len(fonts), len(records), len(id_map), len(out)


def ensure(project_root=None):
    """Regenerate S3 assets only when inputs change."""
    root = pathlib.Path(project_root) if project_root else ROOT
    inputs = [ROOT / "www" / "layout-eu.json", NEXTION / "display-manifest-eu.json",
              ROOT / "tools" / "gen_s3.py", NEXTION / "layout.py", NEXTION / "layout_eu.py",
              NEXTION / "fonts.py", NEXTION / "tools" / "zifont.py", NEXTION / "own_icons.py",
             NEXTION / "assets" / "compose.py", NEXTION / "assets" / "generate.py"]
    h = hashlib.sha256()
    for p in inputs:
        h.update(str(p.relative_to(ROOT)).encode())
        if p.exists():
            h.update(p.read_bytes())
    for p in sorted((ASSETS / "fonts").glob("*")):
        if p.is_file():
            h.update(p.name.encode())
            h.update(p.read_bytes())
    for d in ("meteocons", "meteocons-line"):
        for p in sorted((ASSETS / d).glob("*.svg")):
            h.update(p.name.encode())
            h.update(p.read_bytes())
    stamp = root / ".pio" / "s3-assets-cache" / "fingerprint"
    expected = h.hexdigest()
    outputs = [LAYOUT, MANIFEST, BIN]
    if stamp.exists() and all(p.exists() for p in outputs) and stamp.read_text(encoding="utf-8") == expected:
        return
    # The PlatformIO Python may not have Pillow/numpy: locate one that does.
    candidates = [sys.executable, shutil.which("python3"), shutil.which("python")]
    chosen = None
    import subprocess
    for exe in [c for c in candidates if c]:
        try:
            r = subprocess.run([exe, "-c", "import PIL, numpy"], capture_output=True)
            if r.returncode == 0:
                chosen = exe
                break
        except OSError:
            pass
    if chosen is None:
        raise SystemExit("gen_s3: need a Python interpreter with Pillow and numpy")
    subprocess.run([chosen, str(ROOT / "tools" / "gen_s3.py"), "--all"], check=True)
    stamp.parent.mkdir(parents=True, exist_ok=True)
    stamp.write_text(expected, encoding="utf-8")


if __name__ == "__main__":
    if "--all" in sys.argv or len(sys.argv) == 1:
        nf, nr, nid, size = build_binary()
        print(
            f"gen_s3: {nf} fonts, {nr} unique pictures "
            f"for {nid} picture ids, {size} bytes"
        )
    else:
        sys.exit(__doc__)

elif "__file__" not in globals():
    # Loaded by PlatformIO as an extra_script.
    print("gen_s3: PlatformIO hook invoked")
    ensure()
