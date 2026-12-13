# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Run at the end of upstream's top CMakeLists.txt (host.cmake defers it),
# when upstream's targets exist:
#   - dethrace gets tools/host/host_extra.c (x87_slow_adds and its report);
#   - dethrace_pipe: the same game with the two-core triangle pipeline
#     (port/dr_pipe.c), as on the badge, with a thread for the second core.
# The pipe part follows components/dethrace/CMakeLists.txt ("the second
# core's drawing objects"): keep the two in step.

target_sources(dethrace PRIVATE ${DR_HOST}/host_extra.c)
# The heap shuffle (DR_HEAP_SHUFFLE, host_extra.c): the game's malloc and
# calloc go through it. dethrace_pipe and dethrace_present copy this.
target_link_options(dethrace PRIVATE -Wl,--wrap=malloc -Wl,--wrap=calloc)
# BrTokenSize() in a table, as on the badge (port/dr_token.c; its check mode
# DR_TOKEN_CHECK comes through HOST_CFLAGS). Before the copy of dethrace's
# link options to dethrace_pipe below.
target_sources(dethrace PRIVATE ${DR_PORT}/dr_token.c)
target_link_options(dethrace PRIVATE -Wl,--wrap=BrTokenSize)

# The bench mode (port/dr_bench.c, docs/bench.md), with the badge's wraps
# for it: off unless DR_BENCH is set. Before dethrace_pipe below copies
# dethrace's objects and link options.
target_sources(dethrace PRIVATE ${DR_PORT}/dr_bench.c)
foreach(sym DoMainMenuScreen DoSelectRace DoGridPosition DoRace CyclePollKeys EnsurePaletteUp
        AudioBackend_PlaySample AudioBackend_SoundIsPlaying AudioBackend_StopSample AudioBackend_CDAIsPlaying)
    target_link_options(dethrace PRIVATE "-Wl,--wrap=${sym}")
endforeach()
# The switch of the patched MungePedestrians() (bench option inactive) and
# its check mode DR_PEDS_CHECK, through HOST_CFLAGS (port/dr_peds.c).
target_sources(dethrace PRIVATE ${DR_PORT}/dr_peds.c)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_package(Threads REQUIRED)

set(PP ${CMAKE_SOURCE_DIR}/lib/BRender-v1.3.2/drivers/pentprim)
set(pipe_dir ${CMAKE_BINARY_DIR}/pipe)
file(MAKE_DIRECTORY ${pipe_dir})

# The objects the second core has a copy of (c1_draw and c1_srcs in the
# badge's CMakeLists.txt): the triangle functions of the Z-buffered
# rasterisers, their set-up files and the files with the state they share.
set(c1_draw fti8pizp.c zb8p2lit.c zb8p2unl.c zb8awtm.c zb8.c fti8_piz.c)
set(c1_pentprim ${c1_draw} fpsetup.c pfpsetup.c work.c)

# The lists of set-up and triangle functions, read off the patched sources.
set(c1_draw_paths)
foreach(f ${c1_draw})
    list(APPEND c1_draw_paths ${PP}/${f})
endforeach()
execute_process(COMMAND ${Python3_EXECUTABLE} ${DR_REPO}/tools/gen_pipe_list.py
        ${pipe_dir}/dr_pipe_list.h ${pipe_dir}/dr_pipe_list.cmake
        --setup ${PP}/fpsetup.c ${PP}/pfpsetup.c --draw ${c1_draw_paths}
    RESULT_VARIABLE res OUTPUT_QUIET)
if(NOT res EQUAL 0)
    message(FATAL_ERROR "tools/gen_pipe_list.py failed")
endif()
include(${pipe_dir}/dr_pipe_list.cmake)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${DR_REPO}/tools/gen_pipe_list.py ${PP}/fpsetup.c ${PP}/pfpsetup.c ${c1_draw_paths})

# port/dr_pipe.c with pentprim's compile flags (on the badge it is one of
# pentprim's sources), and the extra flags of the check modes.
add_library(dr_pipe_obj OBJECT ${DR_PIPE_SRC})
target_include_directories(dr_pipe_obj PRIVATE ${PP} ${pipe_dir} $<TARGET_PROPERTY:pentprim,INCLUDE_DIRECTORIES>)
target_compile_definitions(dr_pipe_obj PRIVATE $<TARGET_PROPERTY:pentprim,COMPILE_DEFINITIONS>)
separate_arguments(dr_pipe_cflags UNIX_COMMAND "${DR_PIPE_CFLAGS}")
target_compile_options(dr_pipe_obj PRIVATE $<TARGET_PROPERTY:pentprim,COMPILE_OPTIONS> -w ${dr_pipe_cflags})

# pentprim's own objects of those files and x86emu's, every symbol they
# define renamed c1_<name> (tools/c1_objcopy.py).
set(c1_dir ${CMAKE_BINARY_DIR}/c1)
string(REPLACE "." "\\." c1_re "${c1_pentprim}")
string(REPLACE ";" "|" c1_re "${c1_re}")
set(c1_in "$<FILTER:$<TARGET_OBJECTS:pentprim>,INCLUDE,/(${c1_re})\\.o$>" "$<TARGET_OBJECTS:x86emu>")
set(c1_objs)
foreach(f ${c1_pentprim} x86emu.c)
    list(APPEND c1_objs ${c1_dir}/c1_${f}${CMAKE_C_OUTPUT_EXTENSION})
endforeach()
add_custom_command(OUTPUT ${c1_objs}
    COMMAND ${Python3_EXECUTABLE} ${DR_REPO}/tools/c1_objcopy.py ${CMAKE_OBJCOPY} ${CMAKE_NM} ${c1_dir} ${c1_in}
    DEPENDS pentprim x86emu ${c1_in} ${DR_REPO}/tools/c1_objcopy.py
    COMMAND_EXPAND_LISTS VERBATIM)
set_source_files_properties(${c1_objs} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)

# The game: dethrace's own objects, its libraries, the pipeline and the copy.
add_executable(dethrace_pipe $<TARGET_OBJECTS:dethrace> $<TARGET_OBJECTS:dr_pipe_obj> ${c1_objs})
get_target_property(dr_libs dethrace LINK_LIBRARIES)
target_link_libraries(dethrace_pipe PRIVATE ${dr_libs} Threads::Threads)
get_target_property(dr_lopts dethrace LINK_OPTIONS)
if(dr_lopts)
    target_link_options(dethrace_pipe PRIVATE ${dr_lopts})
endif()
get_target_property(dr_rpath dethrace BUILD_RPATH)
if(dr_rpath)
    set_property(TARGET dethrace_pipe PROPERTY BUILD_RPATH "${dr_rpath}")
endif()
# The game task's half (the wrap list in the badge's CMakeLists.txt): each
# set-up stops the triangle function once it is done, and the render calls
# mark where triangles may be queued. RenderAFrame, BrPixelmapRectangleFill
# and BrPixelmapFill: the frame's depth clears are queued too.
# BrPixelmapDoubleBuffer, BrPixelmapRectangleCopy and BrPixelmapLine: the
# frame's 2D drawing (port/dr_twod.h; dr_pipe.c's weak wraps of the copy and
# the line).
foreach(sym ${dr_pipe_setups} DepthEffect BrZbSceneRenderBegin BrZbSceneRenderAdd BrZbSceneRenderEnd BrZbSceneRender
        BrZbModelRender BrDbModelRender RenderAFrame BrPixelmapRectangleFill BrPixelmapFill BrPixelmapDoubleBuffer
        BrPixelmapRectangleCopy BrPixelmapLine BrDevPaletteSetOld BrDevPaletteSetEntryOld FunkThoseTronics)
    target_link_options(dethrace_pipe PRIVATE "-Wl,--wrap=${sym}")
endforeach()

# dethrace_present: dethrace_pipe with the conversion on the second core
# (port/dr_present.c, as on the badge) and its check (present_check.c in
# the place of the badge's port/dr_platform.c). DR_PRESENT_CFLAGS: the
# negative controls of present_check.c.
add_library(dr_present_obj OBJECT ${DR_PORT}/dr_present.c ${DR_HOST}/present_check.c)
target_link_libraries(dr_present_obj PRIVATE BRender::Full)
separate_arguments(dr_present_cflags UNIX_COMMAND "${DR_PRESENT_CFLAGS}")
target_compile_options(dr_present_obj PRIVATE -Wall ${dr_present_cflags})
add_executable(dethrace_present $<TARGET_OBJECTS:dethrace> $<TARGET_OBJECTS:dr_pipe_obj> $<TARGET_OBJECTS:dr_present_obj>
    ${c1_objs})
target_link_libraries(dethrace_present PRIVATE ${dr_libs} Threads::Threads)
if(dr_lopts)
    target_link_options(dethrace_present PRIVATE ${dr_lopts})
endif()
if(dr_rpath)
    set_property(TARGET dethrace_present PROPERTY BUILD_RPATH "${dr_rpath}")
endif()
# The pipe's wraps, then the badge's wraps for port/dr_present.c, then the
# screen set-up for present_check.c. RenderAFrame and the two fills are
# wrapped once, in dr_pipe.c, which calls dr_present.c.
foreach(sym ${dr_pipe_setups} DepthEffect BrZbSceneRenderBegin BrZbSceneRenderAdd BrZbSceneRenderEnd BrZbSceneRender
        BrZbModelRender BrDbModelRender RenderAFrame BrPixelmapRectangleFill BrPixelmapFill BrPixelmapDoubleBuffer
        BrPixelmapRectangleCopy BrPixelmapCopy BrPixelmapLine BrPixelmapPixelSet BrPixelmapText BrPixelmapTextF
        BrPixelmapFree BrDevPaletteSetOld BrDevPaletteSetEntryOld FunkThoseTronics
        PDAllocateScreenAndBack)
    target_link_options(dethrace_present PRIVATE "-Wl,--wrap=${sym}")
endforeach()
