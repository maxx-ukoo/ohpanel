#!/usr/bin/env python3
import json
import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from tools import gen_s3


class S3LayoutTest(unittest.TestCase):
    def test_home_clock_box_fits_the_full_time_format(self):
        source = json.loads((ROOT / "www" / "layout-eu.json").read_text(encoding="utf-8"))
        layout, _ = gen_s3.derive()

        source_clock = next(
            obj for obj in source["pages"]["home"]["objects"] if obj["n"] == "clock"
        )
        clock = next(obj for obj in layout["pages"]["home"]["objects"] if obj["n"] == "clock")
        font = layout["fonts"][clock["f"]]
        time_width = sum(font["widths"][ord(char) - font["first"]] for char in "00:00")

        self.assertGreaterEqual(clock["w"], time_width)
        self.assertEqual(clock["x"] + clock["w"], source_clock["x"] + source_clock["w"] + 15)

    def test_button_children_keep_their_offsets_from_tile(self):
        source = json.loads((ROOT / "www" / "layout-eu.json").read_text(encoding="utf-8"))
        layout, manifest = gen_s3.derive()

        source_page = source["pages"]["buttons"]
        target_page = layout["pages"]["buttons"]
        source_objects = {obj["n"]: obj for obj in source_page["objects"]}
        target_objects = {obj["n"]: obj for obj in target_page["objects"]}
        source_touch = {obj["n"]: obj for obj in source_page["touch"]}
        target_touch = {obj["n"]: obj for obj in target_page["touch"]}
        tile_names = [name for name in source_objects if name.startswith("tile") and name.endswith("_pic")]
        for tile_name in tile_names:
            group = tile_name[:-4]
            source_tile, target_tile = source_objects[tile_name], target_objects[tile_name]

            for suffix in ("icon", "name", "value", "text"):
                name = f"{group}_{suffix}"
                with self.subTest(object=name):
                    source_obj, target_obj = source_objects[name], target_objects[name]
                    self.assertEqual(
                        target_obj["y"] - target_tile["y"],
                        source_obj["y"] - source_tile["y"],
                    )
                    if suffix in ("name", "value", "text"):
                        self.assertGreaterEqual(target_obj["y"], target_tile["y"])
                        self.assertLessEqual(
                            target_obj["y"] + target_obj["h"],
                            target_tile["y"] + target_tile["h"],
                        )

            touch_name = f"{group}_hs"
            self.assertEqual(
                target_touch[touch_name]["y"] - target_tile["y"],
                source_touch[touch_name]["y"] - source_tile["y"],
            )

        source_manifest = json.loads(
            (ROOT / "boards" / "nspanel" / "nextion" / "display-manifest-eu.json")
            .read_text(encoding="utf-8")
        )
        source_boxes = source_manifest["boxes"]["buttons"]
        target_boxes = manifest["boxes"]["buttons"]
        for name, box in source_boxes.items():
            if name.startswith("tile") and name.endswith("_center"):
                group = name[:-7]
                self.assertEqual(
                    target_boxes[name][1] - target_boxes[f"{group}_pic"][1],
                    box[1] - source_boxes[f"{group}_pic"][1],
                )


if __name__ == "__main__":
    unittest.main()
