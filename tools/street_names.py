"""Writes build/<area>-raw/street-names.csv for a city from its pinned extract: the way id and name of each public
road, and nothing else about it. streetkit's `names` asks Overpass instead, which fails for a whole city; this can go
once streetkit reads a city's names from its extract.

    uv run --extra city python tools/street_names.py build/fort-collins-raw
"""

import csv
import re
import sys
from pathlib import Path

import osmium
from streetkit.streets import ROADS

raw = Path(sys.argv[1])
road = re.compile(f"^({'|'.join(ROADS)})(_link)?$")
rows = []


class Reader(osmium.SimpleHandler):
    def way(self, w):
        name = w.tags.get("name")
        if name and road.match(w.tags.get("highway", "")):
            rows.append((w.id, name))


Reader().apply_file(str(raw / "region.osm.pbf"))
path = raw / "street-names.csv"
with path.open("w", newline="", encoding="utf-8") as f:
    writer = csv.writer(f, lineterminator="\n")
    writer.writerow(["way", "name"])
    writer.writerows(sorted(rows))
print(f"wrote {path}: {len(rows)} roads")
