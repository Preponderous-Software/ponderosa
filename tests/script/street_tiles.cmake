# Makes a copy of a tile folder with a few street names and roads added to its manifest, for the scripts that need
# street search or bookmarks named for a street (the tiles the CI builds carry no street names).
#   cmake -DSRC=build/tiles -DDST=build/app/street-tiles -P street_tiles.cmake
# The tiles are linked, not copied. Roads are UTM metres (east north pairs) around the map's usual start point
# (493560.2 4492992.3 for Old Town): Test Street runs east-west through it, Linden Street north-south 140 m east of it,
# and Linden Court is a short east-west street 290 m south.
if(NOT SRC OR NOT DST)
  message(FATAL_ERROR "street_tiles.cmake needs -DSRC=tiles -DDST=folder")
endif()
if(NOT EXISTS ${SRC}/manifest.txt)
  message(FATAL_ERROR "no tiles in ${SRC}: run `uv run ponderosa build` first")
endif()
file(REMOVE_RECURSE ${DST})
file(MAKE_DIRECTORY ${DST})
file(GLOB _files ${SRC}/*)
foreach(_f ${_files})
  get_filename_component(_n ${_f} NAME)
  if(_n STREQUAL "manifest.txt")
    continue()
  endif()
  file(CREATE_LINK ${_f} ${DST}/${_n} SYMBOLIC)
endforeach()
file(READ ${SRC}/manifest.txt _manifest)
string(APPEND _manifest
  "street 0 Test Street\n"
  "street 1 Linden Street\n"
  "street 2 Linden Court\n"
  "road 0 493300.0 4492992.0 493800.0 4492992.0\n"
  "road 1 493700.0 4492800.0 493700.0 4493200.0\n"
  "road 2 493600.0 4492700.0 493660.0 4492700.0\n")
file(WRITE ${DST}/manifest.txt "${_manifest}")
