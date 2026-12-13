# Notices

The code is under the MIT license (see LICENSE). The data it uses is not.

- **Map data** © OpenStreetMap contributors, under the
  [Open Database License](https://www.openstreetmap.org/copyright). The files under `data/raw/osm-sample.osm`, the
  regional extract from [Geofabrik](https://download.geofabrik.de/) that a city build reads, and the tiles and overview
  built from them, are a derivative database and stay under the ODbL.
- **Elevation** courtesy of the U.S. Geological Survey, 3D Elevation Program (`data/raw/dem-3dep.tif`). USGS data is
  in the public domain; attribution is requested.
- **Lidar** courtesy of the U.S. Geological Survey, 3D Elevation Program: the 2013 South Platte River survey and the
  2020 and 2021 surveys over Fort Collins, gridded into the squares `city/SOURCES.json` pins. Public domain;
  attribution is requested. Building heights and roofs, and trees, in a city build are measured from it.
- **Rendering** by [Strata](https://github.com/Preponderous-Software/strata) (MIT), fetched at build time at the
  commit in `strata.ref`.
