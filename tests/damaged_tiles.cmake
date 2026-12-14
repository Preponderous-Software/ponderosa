# Runs the headless viewer on a copy of build/tiles with one thing damaged, and checks what it says and returns.
#   -DDAMAGE=overview: overview.bin is cut short. The viewer goes on without it: exit 0, a note on stderr.
#   -DDAMAGE=tile:     a tile is cut short. The viewer stops: exit 1, the plain message naming the tile.
#   -DDAMAGE=missing:  a tile is gone, the same.
file(REMOVE_RECURSE "${WORK}")
file(COPY "${TILES}/" DESTINATION "${WORK}")
file(GLOB tiles "${WORK}/*.tile")
list(SORT tiles)
list(GET tiles 0 victim)  # the walk starts near the middle, so any tile of this small area is within reach
if(DAMAGE STREQUAL "overview")
  file(WRITE "${WORK}/overview.bin" "truncated")
elseif(DAMAGE STREQUAL "tile")
  file(WRITE "${victim}" "truncated")
elseif(DAMAGE STREQUAL "missing")
  file(REMOVE "${victim}")
endif()
get_filename_component(name "${victim}" NAME)
execute_process(COMMAND "${PONDEROSA}" --headless --width 320 --height 180 --fly --altitude 400 --radius 100000
                        --tiles "${WORK}"
                RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err)
message("exit ${code}\n${out}\n${err}")
if(DAMAGE STREQUAL "overview")
  if(NOT code EQUAL 0)
    message(FATAL_ERROR "a damaged overview must not stop the viewer")
  endif()
  if(NOT err MATCHES "overview could not be read")
    message(FATAL_ERROR "no note about the overview on stderr")
  endif()
else()
  if(NOT code EQUAL 1)
    message(FATAL_ERROR "an unreadable tile must give exit code 1, got ${code}")
  endif()
  if(NOT err MATCHES "A map tile could not be read: [0-9_]+\\.tile\\. Unzip the download again\\.")
    message(FATAL_ERROR "no plain message about the tile on stderr")
  endif()
endif()
