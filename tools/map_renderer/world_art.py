"""Read the client world atlas layout for offline map tools."""

import json
import math
from functools import lru_cache
from pathlib import Path

from PIL import Image

WORLD_DATA = Path(__file__).resolve().parents[2] / "staged" / "client" / "data"
TILES_PER_SHEET = 3600


def _read_json(path):
    return json.loads(path.read_text(encoding="utf-8"))


class WorldArt:
    """Resolve ground and object AMD references in the staged world manifests."""

    def __init__(self, data_root=WORLD_DATA):
        self.data_root = Path(data_root)
        config = self.data_root / "general" / "config"
        tiles = _read_json(config / "tiles.json")
        self.ground = {}
        for sprite_id, runs in tiles["ids"].items():
            for first, count, first_tile in runs:
                for offset in range(count):
                    sheet, frame = divmod(first_tile + offset, TILES_PER_SHEET)
                    self.ground[int(sprite_id), first + offset] = tiles["sheets"][sheet], frame

        rooms = _read_json(config / "rooms.json")["rooms"]
        for name, room in rooms.items():
            for sprite_id, runs in room["ids"].items():
                for first, count, first_frame in runs:
                    for offset in range(count):
                        self.ground[int(sprite_id), first + offset] = f"world/rooms/{name}.png", first_frame + offset

        objects = _read_json(config / "objects.json")
        self.objects = {
            tuple(entry["id"]): (objects["sheets"][entry["sheet"]], entry["frame"])
            for entry in objects["objects"].values()
        }
        shadows = _read_json(config / "object_shadows.json")
        self.shadows = {
            tuple(objects["objects"][name]["id"]): shadows["kinds"][spec["kind"]] | spec
            for name, spec in shadows["objects"].items()
            if name in objects["objects"]
        }

    @lru_cache(maxsize=32)
    def _sheet(self, path):
        image_path = self.data_root / path
        with Image.open(image_path) as source:
            image = source.convert("RGBA")
        frames = _read_json(image_path.with_suffix(".frames.json"))["frames"]
        return image, frames

    @lru_cache(maxsize=2048)
    def _frame(self, reference):
        image, frames = self._sheet(reference[0])
        x, y, width, height, pivot_x, pivot_y = frames[reference[1]]
        return image.crop((x, y, x + width, y + height)), pivot_x, pivot_y

    def get_ground(self, sprite_id, frame):
        """Return an atlas crop and pivot for a ground reference, if present."""
        reference = self.ground.get((sprite_id, frame))
        return self._frame(reference) if reference is not None else None

    def get_object(self, sprite_id, frame):
        """Return an atlas crop and pivot for an object reference, if present."""
        reference = self.objects.get((sprite_id, frame))
        return self._frame(reference) if reference is not None else None

    @lru_cache(maxsize=128)
    def get_shadow(self, sprite_id, frame):
        """Return an offline shadow positioned relative to the object's tile."""
        spec = self.shadows.get((sprite_id, frame))
        if spec is None:
            return None

        if spec["kind"] in ("frame", "parts", "ground") and sprite_id in (200, 223):
            # Preserve the offline renderer's translucent structure pass at the object pivot.
            image, pivot_x, pivot_y = self.get_object(sprite_id, frame)
            shadow = image.copy()
            shadow.putalpha(image.getchannel("A").point(lambda alpha: alpha // 3))
            return shadow, pivot_x - 16, pivot_y - 16
        if spec["kind"] != "tree":
            return None

        image, pivot_x, pivot_y = self.get_object(sprite_id, frame)
        scale, skew = spec["height"], spec["skew"]
        offset_x, offset_y = spec.get("offset", (0, 0))
        slant = skew * image.height
        x = offset_x - slant
        y = image.height + offset_y - scale * image.height
        left = math.floor(min(x, offset_x))
        top = math.floor(y)
        right = math.ceil(max(x, offset_x) + image.width)
        bottom = math.ceil(y + scale * image.height)
        mask = image.getchannel("A").transform(
            (right - left, bottom - top),
            Image.Transform.AFFINE,
            (1, -skew / scale, left - x - skew * (top - y) / scale, 0, 1 / scale, (top - y) / scale),
        )
        shadow = Image.new("RGBA", mask.size)
        shadow.putalpha(mask.point(lambda alpha: spec["alpha_day"] if alpha else 0))
        return shadow, pivot_x + left - 16, pivot_y + top - 16
