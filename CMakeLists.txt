cmake_minimum_required(VERSION 3.24)
project(ponderosa VERSION 0.4.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
# A release needs no Visual C++ runtime installed, and names no folder on the machine that built it.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
if(MSVC)
  file(TO_NATIVE_PATH "${CMAKE_SOURCE_DIR}" _source_dir)
  add_compile_options("/d1trimfile:${_source_dir}")
else()
  add_compile_options(-ffile-prefix-map=${CMAKE_SOURCE_DIR}=.)
endif()

# Strata, pinned to a full commit SHA (see strata.ref). Not cached, so a new ref reaches an existing build.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/strata.ref" _strata_ref)
string(STRIP "${_strata_ref}" _strata_ref)
option(PONDEROSA_WITH_WINDOW "Build Strata's SDL3 window surface (interactive viewer)" ON)

# The browser build: Emscripten, Strata's WebGL 2 backend and its web kit, which owns the context, so no SDL.
if(EMSCRIPTEN)
  set(PONDEROSA_WITH_WINDOW OFF CACHE BOOL "" FORCE)
  add_compile_options(-fwasm-exceptions)
  add_link_options(-fwasm-exceptions -sALLOW_MEMORY_GROWTH=1)
  set(STRATA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(STRATA_WITH_SIM OFF CACHE BOOL "" FORCE)
endif()

include(FetchContent)
set(STRATA_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(STRATA_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(STRATA_WITH_USD OFF CACHE BOOL "" FORCE)
set(STRATA_WITH_SDL ${PONDEROSA_WITH_WINDOW} CACHE BOOL "" FORCE)
FetchContent_Declare(strata
  GIT_REPOSITORY https://github.com/Preponderous-Software/strata.git
  GIT_TAG ${_strata_ref})
FetchContent_MakeAvailable(strata)

# streetkit, the map library Ponderosa is built on, pinned like Strata (see streetkit.ref).
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/streetkit.ref" _streetkit_ref)
string(STRIP "${_streetkit_ref}" _streetkit_ref)
set(STREETKIT_BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(streetkit
  GIT_REPOSITORY https://github.com/Preponderous-Software/streetkit.git
  GIT_TAG ${_streetkit_ref})
FetchContent_MakeAvailable(streetkit)

add_library(ponderosa_tiles INTERFACE)
target_include_directories(ponderosa_tiles INTERFACE app)
target_link_libraries(ponderosa_tiles INTERFACE streetkit::streetkit)

if(EMSCRIPTEN)
  add_executable(ponderosa-web app/web_main.cpp)
  target_link_libraries(ponderosa-web PRIVATE ponderosa_tiles strata::static)
  target_include_directories(ponderosa-web PRIVATE "${strata_SOURCE_DIR}/web/kit")
  target_compile_options(ponderosa-web PRIVATE -Wall -Wextra -Wno-unused-function)
  set_target_properties(ponderosa-web PROPERTIES OUTPUT_NAME ponderosa SUFFIX ".js")
  # The kit's exports (Strata's web/kit/build-kit.sh), plus this page's. wasmBinary is in the incoming
  # list so that the bytes the loading shell fetched are not downloaded a second time.
  set(_incoming "ENVIRONMENT,arguments,canvas,dynamicLibraries,elementPointerLock,instantiateWasm,locateFile")
  string(APPEND _incoming ",monitorRunDependencies,noExitRuntime,noInitialRun,onAbort,onExit,onRuntimeInitialized,postRun")
  string(APPEND _incoming ",preInit,preRun,print,printErr,setStatus,statusMessage,stderr,stdin,stdout,thisProgram,wasm")
  string(APPEND _incoming ",websocket,wasmBinary")
  set(_exports "_malloc,_free,_sk_init,_sk_restore,_sk_kit_version,_sk_resize,_sk_set_quality,_sk_set_camera,_sk_set_sun")
  string(APPEND _exports ",_sk_view_proj,_sk_stats,_sk_frame")
  string(APPEND _exports ",_pon_start,_pon_tile,_pon_tile_wanted,_pon_overview,_pon_search_streets,_pon_go_to_street,_pon_step,_pon_toggle_fly,_pon_set_radius,_pon_status,_pon_jump,_pon_go_to_start,_pon_set_lamps,_pon_night,_pon_set_landmarks,_pon_places,_pon_go_to_place,_pon_walk,_pon_walk_state")
  target_link_options(ponderosa-web PRIVATE
    -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2 -sENVIRONMENT=web -sMODULARIZE=1 -sEXPORT_NAME=createPonderosa
    -sSTACK_SIZE=1MB -sINITIAL_MEMORY=96MB
    "-sEXPORTED_FUNCTIONS=${_exports}" "-sINCOMING_MODULE_JS_API=${_incoming}"
    -sEXPORTED_RUNTIME_METHODS=HEAPF32,HEAP32,HEAPU8,stringToNewUTF8,UTF8ToString)
  return()  # The viewer and tests below run natively; web/smoke tests the page.
endif()

add_executable(ponderosa app/main.cpp)
find_package(Threads REQUIRED)  # the tile reader
target_link_libraries(ponderosa PRIVATE ponderosa_tiles strata::static Threads::Threads)
# The controller is read through SDL3's gamepad API (app/gamepad_sdl.h); Strata links SDL3 privately, so its headers are named here.
target_link_libraries(ponderosa PRIVATE SDL3::Headers)
if(WIN32)
  target_link_libraries(ponderosa PRIVATE user32)  # the message box that says why the viewer stopped
endif()
if(NOT MSVC)
  target_compile_options(ponderosa PRIVATE -Wall -Wextra)
endif()

enable_testing()
add_executable(test_app tests/cpp/test_app.cpp)
target_link_libraries(test_app PRIVATE ponderosa_tiles strata::static Threads::Threads)  # strata for the header the reader shares with the stream
target_compile_definitions(test_app PRIVATE PONDEROSA_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME app_units COMMAND test_app)
# The controller reader against an SDL virtual gamepad (no hardware, no window).
add_executable(test_pad_sdl tests/cpp/test_pad_sdl.cpp)
target_include_directories(test_pad_sdl PRIVATE app)
target_link_libraries(test_pad_sdl PRIVATE SDL3::SDL3-static)
add_test(NAME pad_sdl COMMAND test_pad_sdl)
set_tests_properties(pad_sdl PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")
# Headless render (needs build/tiles from `uv run ponderosa build`), passing through enough tiles to unload some.
add_test(NAME render_fly
  COMMAND $<TARGET_FILE:ponderosa> --headless --width 640 --height 360 --fly --altitude 120 --yaw 90 --pitch -35 --walk-ahead 3
          --tiles ${CMAKE_CURRENT_SOURCE_DIR}/build/tiles --screenshot ${CMAKE_CURRENT_BINARY_DIR}/fly.png)
add_test(NAME render_overview
  COMMAND $<TARGET_FILE:ponderosa> --headless --width 640 --height 360 --fly --altitude 400 --yaw 90 --pitch -30 --radius 300
          --tiles ${CMAKE_CURRENT_SOURCE_DIR}/build/tiles --screenshot ${CMAKE_CURRENT_BINARY_DIR}/overview.png)
add_test(NAME render_walk
  COMMAND $<TARGET_FILE:ponderosa> --headless --width 640 --height 360 --yaw 90 --radius 300 --pass-east -900
          --tiles ${CMAKE_CURRENT_SOURCE_DIR}/build/tiles --screenshot ${CMAKE_CURRENT_BINARY_DIR}/walk.png)
set_tests_properties(render_walk render_fly render_overview PROPERTIES ENVIRONMENT "LIBGL_ALWAYS_SOFTWARE=1;GALLIUM_DRIVER=llvmpipe")

# Mistakes on the command line are named, not guessed at: a value that is not a number, and a --tiles folder with no map.
add_test(NAME cli_bad_number COMMAND $<TARGET_FILE:ponderosa> --headless --east abc)
add_test(NAME cli_no_map_in_tiles_folder COMMAND $<TARGET_FILE:ponderosa> --headless --tiles ${CMAKE_CURRENT_BINARY_DIR}/no-such-tiles)
set_tests_properties(cli_bad_number PROPERTIES PASS_REGULAR_EXPRESSION "--east takes a number, not \"abc\"")
set_tests_properties(cli_no_map_in_tiles_folder PROPERTIES PASS_REGULAR_EXPRESSION "There is no map in .*no-such-tiles \\(from --tiles\\)")

# A window that cannot get its graphics says why and what to try (on Windows the same words go into a message box, which a
# test cannot answer, so this runs where there is no such box).
if(NOT WIN32)
  add_test(NAME cli_no_graphics COMMAND $<TARGET_FILE:ponderosa> --tiles ${CMAKE_CURRENT_SOURCE_DIR}/build/tiles)
  set_tests_properties(cli_no_graphics PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=no-such-driver"
    PASS_REGULAR_EXPRESSION "The graphics could not be started.*needs a graphics card with OpenGL 4.5")
endif()

# A tile or the overview that cannot be read (needs build/tiles): a copy is damaged, then the viewer is run on it.
foreach(damage overview tile missing)
  add_test(NAME damaged_${damage}
    COMMAND ${CMAKE_COMMAND} -DPONDEROSA=$<TARGET_FILE:ponderosa> -DTILES=${CMAKE_CURRENT_SOURCE_DIR}/build/tiles
            -DWORK=${CMAKE_CURRENT_BINARY_DIR}/damaged_${damage} -DDAMAGE=${damage} -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/damaged_tiles.cmake)
  set_tests_properties(damaged_${damage} PROPERTIES ENVIRONMENT "LIBGL_ALWAYS_SOFTWARE=1;GALLIUM_DRIVER=llvmpipe")
endforeach()

# Scripted input (docs/scripted-input.md): each tests/script/NAME.script plays keys and clicks into the real event loop and
# checks the state. NAME.settings, if there, is the settings file it starts from (otherwise the defaults). Header comments
# in a script choose the rest: `# args: --east 0 --north 0` adds program options (these start in play, not on the start
# screen) and `# tiles: named` runs on a copy of the tiles with the start screen's landmarks and three named streets added
# (named_tiles.cmake), which the tiles `ponderosa build` writes lack.
set(NAMED_TILES ${CMAKE_CURRENT_BINARY_DIR}/named-tiles)
add_test(NAME script_named_tiles
  COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/build/tiles -DDST=${NAMED_TILES} -DLANDMARKS=${CMAKE_CURRENT_SOURCE_DIR}/data/start-landmarks.csv -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/script/named_tiles.cmake)
set_tests_properties(script_named_tiles PROPERTIES FIXTURES_SETUP named_tiles)
file(GLOB _scripts CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tests/script/*.script)
foreach(_script ${_scripts})
  get_filename_component(_name ${_script} NAME_WE)
  set(_settings ${CMAKE_CURRENT_SOURCE_DIR}/tests/script/${_name}.settings)
  set(_settings_args --settings ${_settings})
  if(NOT EXISTS ${_settings})
    set(_settings_args)
  endif()
  file(STRINGS ${_script} _header REGEX "^# (args|tiles):")
  set(_args)
  set(_tiles ${CMAKE_CURRENT_SOURCE_DIR}/build/tiles)
  set(_named_tiles FALSE)
  foreach(_line ${_header})
    if(_line MATCHES "^# args: *(.*)$")
      separate_arguments(_more UNIX_COMMAND "${CMAKE_MATCH_1}")
      list(APPEND _args ${_more})
    elseif(_line MATCHES "^# tiles: *named")
      set(_tiles ${NAMED_TILES})
      set(_named_tiles TRUE)
    endif()
  endforeach()
  add_test(NAME script_${_name}
    COMMAND $<TARGET_FILE:ponderosa> --script ${_script} ${_settings_args} --width 640 --height 360 --tiles ${_tiles} ${_args})
  set_tests_properties(script_${_name} PROPERTIES ENVIRONMENT "LIBGL_ALWAYS_SOFTWARE=1;GALLIUM_DRIVER=llvmpipe")
  if(_named_tiles)
    set_tests_properties(script_${_name} PROPERTIES FIXTURES_REQUIRED named_tiles)
  endif()
endforeach()
