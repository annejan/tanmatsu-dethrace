# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# dethrace (Carmageddon) as an ESP-IDF component.
#
# The game, BRender 1.3.2, S3 (sound), smackw32, libsmacker and inih come
# from the dethrace/ submodule, unchanged. Upstream builds with CMake; this
# file lists the same sources as upstream's targets, with these differences:
#  - no SDL: port/dr_platform.c is the platform (it defines SDL2_bootstrap,
#    the name harness.c looks for when DETHRACE_PLATFORM_SDL2 is set);
#  - no miniaudio: port/dr_audio.c is the audio backend;
#  - port/dr_os.c takes the place of src/harness/os/*.c;
#  - BRender: only the software renderer (softrend, pentprim, virtual_fb),
#    no glrend, 3dfx, ddraw, mcga or vesa;
#  - x86emu: the x87 stack is double, not long double (see below).

set(D ${CMAKE_CURRENT_LIST_DIR}/dethrace)
set(BR ${D}/lib/BRender-v1.3.2)
set(GEN ${CMAKE_CURRENT_BINARY_DIR}/generated)
set(P ${CMAKE_CURRENT_LIST_DIR}/port)

if(NOT EXISTS ${D}/src/DETHRACE/common/main.c OR NOT EXISTS ${BR}/core/fw/brbegin.c)
    message(FATAL_ERROR "dethrace is missing. Run: git submodule update --init --recursive")
endif()

# Build a patched copy of the upstream source file ${rel} (a path in
# dethrace/), in ${GEN}. The other arguments are pairs of text to find and
# text to put in its place. A text must be found exactly once, or the
# configure step stops: an upstream change cannot drop a patch without a
# message. The calls are in patches.cmake; the PC test build
# (tools/host/apply_patches.cmake) has its own dr_patched_copy() with the
# same rules.
#
# Rules for the texts (from tanmatsu-shadowwarrior's sw_patched_copy()):
#  - no semicolon: CMake would take the text for two;
#  - square brackets only in pairs, for the same reason;
#  - all on one line: some upstream files have DOS line ends;
#  - one call for a file, with all its pairs.
# A text that starts with ALL: may be found more than once (at least once),
# and every place gets the new text.
function(dr_patched_copy rel)
    if(CMAKE_BUILD_EARLY_EXPANSION)
        return()
    endif()
    get_property(done GLOBAL PROPERTY DR_PATCHED_FILES)
    if(rel IN_LIST done)
        message(FATAL_ERROR "${rel} is patched twice: put all its pairs in one dr_patched_copy()")
    endif()
    set_property(GLOBAL APPEND PROPERTY DR_PATCHED_FILES ${rel})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${D}/${rel})
    file(READ ${D}/${rel} text)
    set(pairs ${ARGN})
    list(LENGTH pairs n)
    math(EXPR odd "${n} % 2")
    if(n EQUAL 0 OR odd)
        message(FATAL_ERROR "${rel}: the patch texts do not come in pairs. A semicolon or a single square bracket in a text?")
    endif()
    math(EXPR last "${n} - 1")
    foreach(i RANGE 0 ${last} 2)
        math(EXPR j "${i} + 1")
        list(GET pairs ${i} from)
        list(GET pairs ${j} to)
        set(all FALSE)
        if(from MATCHES "^ALL:")
            set(all TRUE)
            string(SUBSTRING "${from}" 4 -1 from)
        endif()
        string(FIND "${text}" "${from}" at)
        if(at EQUAL -1)
            message(FATAL_ERROR "${rel} changed upstream: \"${from}\" is gone. Check the patch in ${CMAKE_CURRENT_LIST_FILE}")
        endif()
        string(FIND "${text}" "${from}" rat REVERSE)
        if(NOT all AND NOT rat EQUAL at)
            message(FATAL_ERROR "${rel}: \"${from}\" is there more than once. Make the text longer.")
        endif()
        string(REPLACE "${from}" "${to}" text "${text}")
    endforeach()
    file(WRITE ${GEN}/${rel}.new "${text}")
    configure_file(${GEN}/${rel}.new ${GEN}/${rel} COPYONLY)
endfunction()

# Sources of one upstream folder: every .c file, without the ones named.
function(dr_glob out dir)
    file(GLOB files ${dir}/*.c)
    foreach(skip ${ARGN})
        list(REMOVE_ITEM files ${dir}/${skip})
    endforeach()
    set(${out} ${files} PARENT_SCOPE)
endfunction()

# The patches themselves: patches.cmake, shared with the PC test build
# (tools/host/).
include(${CMAKE_CURRENT_LIST_DIR}/patches.cmake)

# --- BRender -------------------------------------------------------------

# The lists of upstream's BRender CMake files (core/*/CMakeLists.txt,
# drivers/*/CMakeLists.txt), read off a native build's compile commands.
dr_glob(br_fmt      ${BR}/core/fmt)
dr_glob(br_fw       ${BR}/core/fw foo.c)
dr_glob(br_host     ${BR}/core/host ports.c)
dr_glob(br_math     ${BR}/core/math)
dr_glob(br_nulldev  ${BR}/core/nulldev)
dr_glob(br_pixelmap ${BR}/core/pixelmap)
dr_glob(br_std      ${BR}/core/std)
dr_glob(br_v1db     ${BR}/core/v1db horizon.c ot_trav.c query.c)
dr_glob(br_softrend ${BR}/drivers/softrend)
# prim_*.c, prm_*.c and mmx_*.c are included by match.c, not compiled alone.
file(GLOB br_pentprim ${BR}/drivers/pentprim/*.c)
list(FILTER br_pentprim EXCLUDE REGEX "/(prim_|prm_|mmx_)[^/]*\\.c$")
# The patched copies (patches.cmake) take the place of the originals, with
# the port headers they include next to them.
foreach(f fpsetup.c pfpsetup.c zb8p2lit.c zb8p2unl.c zb8p2ulb.c zb8awtm.c zb8.c fti8_piz.c)
    list(REMOVE_ITEM br_pentprim ${BR}/drivers/pentprim/${f})
    list(APPEND br_pentprim ${GEN}/lib/BRender-v1.3.2/drivers/pentprim/${f})
endforeach()
list(REMOVE_ITEM br_pentprim ${BR}/drivers/pentprim/fti8pizp.c)
list(APPEND br_pentprim ${GEN}/lib/BRender-v1.3.2/drivers/pentprim/fti8pizp.c)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    foreach(h dr_zpt_native.h dr_zpti_native.h dr_zpt.h dr_zpt_fast.h dr_x87_local.h dr_setup_native.h dr_setup_helpers.h
            dr_fpsetup_native.h dr_pfpsetup_native.h dr_pfpsetup_uv_native.h dr_pfpsetup_cheat_native.h
            dr_arbitrary_native.h dr_pow2_native.h dr_p2_addr.h dr_band.h)
        configure_file(${CMAKE_CURRENT_LIST_DIR}/port/${h} ${GEN}/lib/BRender-v1.3.2/drivers/pentprim/${h} COPYONLY)
    endforeach()
endif()
# match.c hands the blocks of its primitive tables to the pipeline
# (port/dr_pipe.c, patches.cmake).
list(REMOVE_ITEM br_pentprim ${BR}/drivers/pentprim/match.c)
list(APPEND br_pentprim ${GEN}/lib/BRender-v1.3.2/drivers/pentprim/match.c ${P}/dr_pipe.c)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    configure_file(${CMAKE_CURRENT_LIST_DIR}/port/dr_pipe_match.h ${GEN}/lib/BRender-v1.3.2/drivers/pentprim/dr_pipe_match.h COPYONLY)
endif()
# The objects the second core has a copy of: the triangle functions of the
# Z-buffered rasterisers (every one a race uses), their set-up files and
# the files that define the state they share.
set(PG ${GEN}/lib/BRender-v1.3.2/drivers/pentprim)
set(c1_draw ${PG}/fti8pizp.c ${PG}/zb8p2lit.c ${PG}/zb8p2unl.c
    ${PG}/zb8awtm.c ${PG}/zb8.c ${PG}/fti8_piz.c)
set(c1_srcs ${c1_draw} ${PG}/fpsetup.c ${PG}/pfpsetup.c ${BR}/drivers/pentprim/work.c
    ${GEN}/lib/BRender-v1.3.2/x86emu/x86emu.c)
dr_glob(br_vfb      ${BR}/drivers/virtual_fb)
# Clearing the depth buffer with memset(): port/dr_memfill.h (patches.cmake).
list(REMOVE_ITEM br_pixelmap ${BR}/core/pixelmap/cmemloops.c)
list(APPEND br_pixelmap ${GEN}/lib/BRender-v1.3.2/core/pixelmap/cmemloops.c)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    configure_file(${CMAKE_CURRENT_LIST_DIR}/port/dr_memfill.h ${GEN}/lib/BRender-v1.3.2/core/pixelmap/dr_memfill.h COPYONLY)
endif()
# A model's face groups in an order of its own, not by material address:
# port/dr_prep_order.h (patches.cmake).
list(REMOVE_ITEM br_v1db ${BR}/core/v1db/prepmesh.c)
list(APPEND br_v1db ${GEN}/lib/BRender-v1.3.2/core/v1db/prepmesh.c)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    configure_file(${CMAKE_CURRENT_LIST_DIR}/port/dr_prep_order.h ${GEN}/lib/BRender-v1.3.2/core/v1db/dr_prep_order.h COPYONLY)
endif()

# Every user includes the header as "x86emu.h" through the include path,
# and x86emu.c as "include/x86emu.h": the patched copies of both, side by
# side in generated/, take the place of the upstream folder.
set(br_x86emu ${GEN}/lib/BRender-v1.3.2/x86emu/x86emu.c)
set(x86emu_inc ${GEN}/lib/BRender-v1.3.2/x86emu/include)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    configure_file(${CMAKE_CURRENT_LIST_DIR}/port/dr_x87.h ${x86emu_inc}/dr_x87.h COPYONLY)
endif()

set(br_common_inc
    ${BR}/core/include ${BR}/core/inc
    ${BR}/core/host/include ${BR}/core/fw/include ${BR}/core/fmt/include
    ${BR}/core/math/include ${BR}/core/pixelmap/include ${BR}/core/v1db/include
    ${BR}/core/host/ddi ${BR}/core/fw/ddi ${BR}/drivers/softrend/ddi
    ${BR}/core/fmt/ddi ${BR}/core/math/ddi ${BR}/core/pixelmap/ddi ${BR}/core/v1db/ddi)
set(br_defs BASED_FLOAT=1 BASED_FIXED=0 PARANOID=1 BR_ENDIAN_LITTLE=1 BR_ENDIAN_BIG=0)

# --- dethrace ------------------------------------------------------------

dr_glob(dr_common ${D}/src/DETHRACE/common)
# The patched copies of allsys.c (DR_REPLAY_BYTES), depth.c (port/dr_depth.h)
# and spark.c (port/dr_spark.h): patches.cmake.
list(REMOVE_ITEM dr_common ${D}/src/DETHRACE/common/spark.c)
list(APPEND dr_common ${GEN}/src/DETHRACE/common/spark.c)
list(REMOVE_ITEM dr_common ${D}/src/DETHRACE/common/depth.c)
list(APPEND dr_common ${GEN}/src/DETHRACE/common/depth.c)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    configure_file(${CMAKE_CURRENT_LIST_DIR}/port/dr_depth.h ${GEN}/src/DETHRACE/common/dr_depth.h COPYONLY)
endif()
# The patched graphics.c: gCosine_array one float longer (port/dr_cosine.h).
list(REMOVE_ITEM dr_common ${D}/src/DETHRACE/common/graphics.c)
list(APPEND dr_common ${GEN}/src/DETHRACE/common/graphics.c)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    configure_file(${CMAKE_CURRENT_LIST_DIR}/port/dr_cosine.h ${GEN}/src/DETHRACE/common/dr_cosine.h COPYONLY)
endif()
# The patched displays.c: DimRectangle() as a job (port/dr_twod.h).
list(REMOVE_ITEM dr_common ${D}/src/DETHRACE/common/displays.c)
list(APPEND dr_common ${GEN}/src/DETHRACE/common/displays.c)
# The patched pedestrn.c and dr_types.h: port/dr_peds.h (from the port
# folder, an include folder of the component).
list(REMOVE_ITEM dr_common ${D}/src/DETHRACE/common/pedestrn.c)
list(APPEND dr_common ${GEN}/src/DETHRACE/common/pedestrn.c)
set(dr_pcall ${GEN}/src/DETHRACE/pc-all/allsys.c ${D}/src/DETHRACE/pc-all/allnet.c)
set(dr_main ${D}/src/DETHRACE/main.c)
dr_glob(dr_s3 ${D}/src/S3)
# The patched s3.c (patches.cmake), with port/dr_s3_rand.h next to it. It
# includes S3's own headers from the folder of the original.
list(REMOVE_ITEM dr_s3 ${D}/src/S3/s3.c)
list(APPEND dr_s3 ${GEN}/src/S3/s3.c)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    configure_file(${CMAKE_CURRENT_LIST_DIR}/port/dr_s3_rand.h ${GEN}/src/S3/dr_s3_rand.h COPYONLY)
endif()
set(dr_smackw32 ${D}/src/smackw32/smackw32.c)
dr_glob(dr_smacker ${D}/lib/libsmacker)
set(dr_inih ${D}/lib/inih/ini.c)
# The harness without its SDL platforms, OS layers and audio backends: the
# port has those (port/dr_platform.c, port/dr_os.c, port/dr_audio.c).
set(dr_harness ${D}/src/harness/harness.c ${D}/src/harness/harness_trace.c)

# version.h comes from version.h.in at upstream's configure step.
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    execute_process(COMMAND git -C ${D} describe --tags --always
        OUTPUT_VARIABLE dr_version OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(dr_version STREQUAL "")
        set(dr_version "unknown")
    endif()
    file(WRITE ${GEN}/harness/version.h.new
        "#ifndef HARNESS_VERSION_H\n#define HARNESS_VERSION_H\n#define DETHRACE_VERSION \"${dr_version} tanmatsu\"\n#endif\n")
    configure_file(${GEN}/harness/version.h.new ${GEN}/harness/version.h COPYONLY)
endif()

# The patched dr_types.h (patches.cmake, port/dr_peds.h) in front of the
# original, for the game and the port.
set(dr_game_inc
    ${GEN}/src/DETHRACE ${D}/src/DETHRACE ${D}/src/DETHRACE/common ${D}/src/DETHRACE/pd
    ${D}/src/smackw32/include ${D}/src/harness/include ${D}/src/S3/include)
set(dr_harness_inc ${D}/src/harness ${D} ${GEN}/harness ${D}/src/harness/include ${D}/lib/inih)

# --- the port ------------------------------------------------------------

set(port_srcs
    ${P}/dr_tanmatsu.c
    ${P}/dr_bench.c
    ${P}/badge_script.c
    ${P}/dr_peds.c
    ${P}/dr_fputest.c
    ${P}/dr_mem.c
    ${P}/dr_platform.c
    ${P}/dr_present.c
    ${P}/dr_input.c
    ${P}/dr_pad.c
    ${P}/dr_sqrt.c
    ${P}/dr_os.c
    ${P}/dr_token.c
    ${P}/dr_audio.c
    ${P}/dr_cd.c
    ${P}/dr_files.c
    ${P}/dr_sdcache.c
    ${P}/dr_ext_data.c
    ${P}/stb_vorbis_impl.c
)

set(engine_srcs
    ${br_fmt} ${br_fw} ${br_host} ${br_math} ${br_nulldev} ${br_pixelmap} ${br_std} ${br_v1db}
    ${br_softrend} ${br_pentprim} ${br_vfb} ${br_x86emu}
    ${dr_common} ${dr_pcall} ${dr_main} ${dr_s3} ${dr_smackw32} ${dr_smacker} ${dr_inih} ${dr_harness})

# Every patched source must be built in place of its original: a patch the
# build leaves out still passes on the PC, whose tree has every patch
# (tools/host/apply_patches.cmake). displays.c was left out once (build 42).
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    get_property(patched GLOBAL PROPERTY DR_PATCHED_FILES)
    foreach(rel ${patched})
        if(rel MATCHES "\\.c$")
            if(NOT "${GEN}/${rel}" IN_LIST engine_srcs OR "${D}/${rel}" IN_LIST engine_srcs)
                message(FATAL_ERROR "${rel} is patched (patches.cmake), but the build uses the original: change its source list")
            endif()
        endif()
    endforeach()
endif()

idf_component_register(
    SRCS ${engine_srcs} ${port_srcs}
    INCLUDE_DIRS port
    PRIV_REQUIRES
        esp_timer esp_app_format esp_driver_ppa esp_lcd fatfs sdmmc lwip
        badge-bsp pax-gfx tpk_display tpk_audio tpk_sdlog tpk_crashlog tpk_badge_hid tpk_profiler
    LDFRAGMENTS linker.lf
)

if(CMAKE_BUILD_EARLY_EXPANSION)
    return()
endif()

# Old C code: as upstream builds it, plus the riscv32 traps of the
# port-game skill (scaffold.md, "Toolchain traps"): signed char as on x86,
# GNU C17, tentative definitions, no strict aliasing.
set(engine_opts -w -std=gnu17 -fcommon -fsigned-char -fno-strict-aliasing -fwrapv
    -fno-aggressive-loop-optimizations -fpermissive -O2
    # lrintf(), sqrtf() and friends as single instructions: the game never
    # reads errno after maths, and the results are the same.
    -fno-math-errno)

# The include folders and defines of each upstream target, per file, so that
# no upstream header name (device.h, driver.h, ...) can shadow another.
function(dr_target files incs defs)
    set(opts ${engine_opts})
    foreach(i ${incs})
        list(APPEND opts "-I${i}")
    endforeach()
    foreach(d ${defs})
        list(APPEND opts "-D${d}")
    endforeach()
    set_source_files_properties(${files} PROPERTIES COMPILE_OPTIONS "${opts}")
endfunction()

dr_target("${br_fmt}"      "${BR}/core/fmt;${br_common_inc}"      "${br_defs}")
dr_target("${br_fw}"       "${BR}/core/fw;${br_common_inc}"       "${br_defs};__BR_V1DB__=0")
dr_target("${br_host}"     "${BR}/core/host;${br_common_inc}"     "${br_defs}")
dr_target("${br_math}"     "${br_common_inc}"                     "${br_defs};__BR_V1DB__=0")
dr_target("${br_nulldev}"  "${br_common_inc}"                     "${br_defs};__BR_V1DB__=0")
dr_target("${br_pixelmap}" "${br_common_inc}"                     "${br_defs};__BR_V1DB__=0")
dr_target("${br_std}"      "${br_common_inc}"                     "${br_defs};__BR_V1DB__=0")
dr_target("${br_v1db}"     "${BR}/core/v1db;${br_common_inc}"     "${br_defs}")
dr_target("${br_softrend}" "${BR}/drivers/softrend/ddi;${br_common_inc};${x86emu_inc}" "${br_defs}")
dr_target("${br_pentprim}" "${BR}/drivers/pentprim;${br_common_inc};${x86emu_inc};${PG}"       "${br_defs};DEFINE_BR_ENTRY_POINT;PARTS=0xffff")
dr_target("${br_vfb}"      "${br_common_inc}"                     "${br_defs}")
# The rasterisers without fused multiply-add: x86 has none, so the host
# tests (the same C on the PC) then check the badge's results bit for bit.
set_property(SOURCE ${br_pentprim} APPEND PROPERTY COMPILE_OPTIONS -ffp-contract=off)
# The same for port/dr_sqrt.c: its float steps as on the PC, where tools/sqrt_test.c
# checks it.
set_property(SOURCE ${P}/dr_sqrt.c APPEND PROPERTY COMPILE_OPTIONS -ffp-contract=off -fno-math-errno)
dr_target("${br_x86emu}"   "${GEN}/lib/BRender-v1.3.2/x86emu"     "BR_ENDIAN_LITTLE=1;BR_ENDIAN_BIG=0")
dr_target("${dr_smacker}"  "${D}/lib/libsmacker"                  "BR_ENDIAN_LITTLE=1;BR_ENDIAN_BIG=0")
dr_target("${dr_inih}"     "${D}/lib/inih"                        "BR_ENDIAN_LITTLE=1;BR_ENDIAN_BIG=0")
dr_target("${dr_harness}"  "${dr_harness_inc};${br_common_inc}"   "${br_defs};DETHRACE_FIX_BUGS;DETHRACE_PLATFORM_SDL2")
dr_target("${dr_s3}"       "${D}/src/S3/include;${D}/src/S3;${br_common_inc};${D}/src/harness/include" "${br_defs};DETHRACE_FIX_BUGS")
dr_target("${dr_smackw32}" "${D}/src/smackw32/include;${D};${D}/src/harness/include;${br_common_inc};${D}/lib/libsmacker" "${br_defs}")
dr_target("${dr_common};${dr_pcall}" "${D}/src/DETHRACE/pc-all;${dr_game_inc};${br_common_inc}" "${br_defs};DETHRACE_FIX_BUGS;DETHRACE_3DFX_PATCH;INSIDE_DETHRACE;DR_REPLAY_BYTES=6000000")
# The game's main() becomes dethrace_main(): the port's game task calls it.
dr_target("${dr_main}" "${dr_game_inc};${br_common_inc}" "${br_defs};DETHRACE_FIX_BUGS;DETHRACE_3DFX_PATCH;INSIDE_DETHRACE;main=dethrace_main")

# Port files that include engine headers are built against them, with the
# port's own warnings.
set(port_inc ${D}/lib/stb/include ${D}/src/harness/include ${D}/src/S3/include ${br_common_inc} ${GEN}/src/DETHRACE ${D}/src/DETHRACE ${D}/src/DETHRACE/common ${D}/src/DETHRACE/pd)
foreach(f ${port_srcs})
    set(opts -std=gnu17 -O2)
    foreach(i ${port_inc})
        list(APPEND opts "-I${i}")
    endforeach()
    foreach(d ${br_defs})
        list(APPEND opts "-D${d}")
    endforeach()
    set_source_files_properties(${f} PROPERTIES COMPILE_OPTIONS "${opts}")
endforeach()
# stb_vorbis is someone else's file: no warnings.
set_property(SOURCE ${P}/stb_vorbis_impl.c APPEND PROPERTY COMPILE_OPTIONS -w)
if(DETHRACE_RELEASE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE DETHRACE_RELEASE=1)
endif()

# --- the engine's initialised data in PSRAM (Kconfig, CONFIG_DR_DATA_IN_PSRAM)

if(CONFIG_DR_DATA_IN_PSRAM)
    # The hole in flash, the room in PSRAM (dr_ext_image.S, a library of its
    # own) and the linker script for .dr_ext.data, written from the archive
    # after it is built (tools/dr_ext_data.py gen).
    idf_build_get_property(python PYTHON)
    set(ext_tool ${CMAKE_CURRENT_LIST_DIR}/../../tools/dr_ext_data.py)
    set(ext_s ${CMAKE_CURRENT_BINARY_DIR}/dr_ext_image.S)
    set(ext_ld ${CMAKE_CURRENT_BINARY_DIR}/dr_ext_data.ld)
    add_custom_command(OUTPUT ${ext_s} ${ext_ld}
        COMMAND ${python} ${ext_tool} gen --objdump ${CMAKE_OBJDUMP} --archive $<TARGET_FILE:${COMPONENT_LIB}>
            --lf ${CMAKE_CURRENT_LIST_DIR}/linker.lf --asm ${ext_s} --ld ${ext_ld}
        DEPENDS ${COMPONENT_LIB} ${CMAKE_CURRENT_LIST_DIR}/linker.lf ${ext_tool}
        VERBATIM)
    add_library(dr_ext_image STATIC ${ext_s})
    target_link_libraries(${COMPONENT_LIB} INTERFACE dr_ext_image)
    # The script names dr_ext_room, which sections.ld places: it must come
    # after sections.ld on the command line, a link option of esp_system.
    idf_component_get_property(sys_lib esp_system COMPONENT_LIB)
    get_target_property(sys_opts ${sys_lib} INTERFACE_LINK_OPTIONS)
    list(FIND sys_opts "SHELL:-T sections.ld" at)
    if(at EQUAL -1)
        message(FATAL_ERROR "dr_ext_data: no -T sections.ld in esp_system's link options: ${sys_opts}")
    endif()
    math(EXPR at "${at} + 1")
    list(INSERT sys_opts ${at} "SHELL:-T ${ext_ld}")
    set_property(TARGET ${sys_lib} PROPERTY INTERFACE_LINK_OPTIONS "${sys_opts}")
    idf_build_set_property(__LINK_DEPENDS ${ext_ld} APPEND)
    # port/dr_ext_data.c does the copy, in a constructor: it must be linked,
    # and dr_ext_image.S with it.
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-u dr_ext_data_copy" "-u dr_ext_image")
    # The negative control of the debug build's check: cmake -DDR_EXT_DATA_NEGATIVE=1.
    if(DR_EXT_DATA_NEGATIVE)
        set_property(SOURCE ${P}/dr_ext_data.c APPEND PROPERTY COMPILE_DEFINITIONS DR_EXT_DATA_NEGATIVE=1)
    endif()
endif()

# --- the second core's drawing objects (port/dr_pipe.c) ------------------

# The lists of set-up and triangle functions, read off the sources.
idf_build_get_property(python PYTHON)
execute_process(COMMAND ${python} ${CMAKE_CURRENT_LIST_DIR}/../../tools/gen_pipe_list.py
        ${PG}/dr_pipe_list.h ${GEN}/dr_pipe_list.cmake
        --setup ${PG}/fpsetup.c ${PG}/pfpsetup.c --draw ${c1_draw}
    RESULT_VARIABLE res OUTPUT_QUIET)
if(NOT res EQUAL 0)
    message(FATAL_ERROR "tools/gen_pipe_list.py failed")
endif()
include(${GEN}/dr_pipe_list.cmake)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/../../tools/gen_pipe_list.py)

# The same sources once more, with the same options (directory-wide and per
# file), then every symbol they define renamed c1_<name>
# (tools/c1_objcopy.py). The renamed objects go into the component's library.
add_library(dr_c1_src OBJECT ${c1_srcs})
set(c1_dir ${CMAKE_CURRENT_BINARY_DIR}/c1)
set(c1_objs)
foreach(f ${c1_srcs})
    get_filename_component(n ${f} NAME)
    list(APPEND c1_objs ${c1_dir}/c1_${n}.obj)
endforeach()
add_custom_command(OUTPUT ${c1_objs}
    COMMAND ${python} ${CMAKE_CURRENT_LIST_DIR}/../../tools/c1_objcopy.py ${CMAKE_OBJCOPY} ${CMAKE_NM} ${c1_dir}
        "$<TARGET_OBJECTS:dr_c1_src>"
    DEPENDS dr_c1_src "$<TARGET_OBJECTS:dr_c1_src>" ${CMAKE_CURRENT_LIST_DIR}/../../tools/c1_objcopy.py
    COMMAND_EXPAND_LISTS VERBATIM)
set_source_files_properties(${c1_objs} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
target_sources(${COMPONENT_LIB} PRIVATE ${c1_objs})

# The game task's half: each set-up stops the triangle function once it is
# done, and the render calls mark where triangles may be queued.
# RenderAFrame, BrPixelmapRectangleFill and BrPixelmapFill: the frame's
# depth clears are queued too. BrPixelmapDoubleBuffer: the swap waits for the
# frame's 2D jobs (port/dr_twod.h). FunkThoseTronics: waits for the
# triangles before it writes the animated textures.
foreach(sym ${dr_pipe_setups} DepthEffect BrZbSceneRenderBegin BrZbSceneRenderAdd BrZbSceneRenderEnd BrZbSceneRender BrZbModelRender BrDbModelRender
        RenderAFrame BrPixelmapRectangleFill BrPixelmapFill BrPixelmapDoubleBuffer BrDevPaletteSetOld
        BrDevPaletteSetEntryOld FunkThoseTronics)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${sym}")
endforeach()

# BRender's pixelmap writers: the game waits there for the conversion of the
# last frame on core 1 (port/dr_present.c). RenderAFrame, BrPixelmapFill and
# BrPixelmapRectangleFill are in the pipe's list above: port/dr_pipe.c wraps
# them and calls port/dr_present.c from there.
foreach(sym BrPixelmapRectangleCopy BrPixelmapCopy BrPixelmapLine BrPixelmapPixelSet BrPixelmapText BrPixelmapTextF
        BrPixelmapFree)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${sym}")
endforeach()

# The badge has no working directory, and exit() must go back to the
# launcher: port/dr_files.c and port/dr_tanmatsu.c. LoadKeyMapping: the
# driving keys on the arrows (port/dr_input.c). fread: the profiler's file
# marks. sdmmc_*: the read cache under FatFS (port/dr_sdcache.c).
# BrTokenType: a cache in front of BRender's token list (port/dr_os.c).
# BrTokenSize: its results in a table (port/dr_token.c).
# DoInterfaceScreen: a menu is on the screen (port/dr_pad.c).
# sqrt: correctly rounded with integer steps, not bit by bit (port/dr_sqrt.c).
# The race start, the frames, the palette fade and the sound state of the
# bench mode (port/dr_bench.c): without a bench they call the original.
foreach(sym exit fopen access stat opendir remove rename mkdir getcwd chdir LoadKeyMapping fread BrTokenType BrTokenSize
        DoInterfaceScreen sqrt
        DoMainMenuScreen DoSelectRace DoGridPosition DoRace CyclePollKeys EnsurePaletteUp
        AudioBackend_PlaySample AudioBackend_SoundIsPlaying AudioBackend_StopSample AudioBackend_CDAIsPlaying
        sdmmc_read_sectors sdmmc_write_sectors sdmmc_erase_sectors)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${sym}")
endforeach()
