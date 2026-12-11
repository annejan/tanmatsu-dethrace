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
# dethrace/). The other arguments are pairs of text to find and text to put
# in its place. A text must be found exactly once, or the configure step
# stops: an upstream change cannot drop a patch without a message.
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
# The perspective texture mappers, native: port/dr_zpt_native.h and
# port/dr_zpti_native.h (made by tools/gen_zpt_native.py) and port/dr_zpt.h,
# around the originals. The trapezium code around them with local
# registers (port/dr_x87_local.h): it sets each one before it reads it, also
# after a scan line, and its callers set them again after it; the native
# scan lines do not touch the global ones.
dr_patched_copy(lib/BRender-v1.3.2/drivers/pentprim/fti8pizp.c
    "#include \"x86emu.h\"" "#include \"x86emu.h\"\n#include \"dr_x87_local.h\""
    "static inline void TrapeziumRender_ZPT_I8_D16(int dirn, tSize_specific_params *sized_params, tFog_enabled fogging, tBlend_enabled blend) {"
    "static inline void TrapeziumRender_ZPT_I8_D16(int dirn, tSize_specific_params *sized_params, tFog_enabled fogging, tBlend_enabled blend) {\n    DR_REGS_IN"
    "static inline void TrapeziumRender_ZPTI_I8_D16(int dirn, tSize_specific_params *sized_params, tFog_enabled fog, tBlend_enabled blend) {"
    "static inline void TrapeziumRender_ZPTI_I8_D16(int dirn, tSize_specific_params *sized_params, tFog_enabled fog, tBlend_enabled blend) {\n    DR_REGS_IN"
    "static inline void ScanlineRender_ZPT_I8_D16(int dirn,"
    "#include \"dr_zpt_native.h\"\nstatic inline void ScanlineRender_ZPT_I8_D16_emulated(int dirn,"
    "static inline void ScanlineRender_ZPTI_I8_D16(int dirn,"
    "#include \"dr_zpti_native.h\"\n#include \"dr_zpt.h\"\nstatic inline void ScanlineRender_ZPTI_I8_D16_emulated(int dirn,")
# Triangle set-up with local registers: port/dr_x87_local.h. The set-up
# native: port/dr_setup_native.h and port/dr_arbitrary_native.h (by hand),
# port/dr_*setup*_native.h
# (tools/gen_setup_native.py); the originals stay, renamed *_emulated.
dr_patched_copy(lib/BRender-v1.3.2/drivers/pentprim/fpsetup.c
    "#include \"x86emu.h\"" "#include \"x86emu.h\"\n#include \"dr_x87_local.h\""
    "static int SETUP_FLOAT(brp_vertex *v0, brp_vertex *v1, brp_vertex *v2)\n{"
    "#include \"dr_fpsetup_native.h\"\nstatic int SETUP_FLOAT_emulated(brp_vertex *v0, brp_vertex *v1, brp_vertex *v2)\n{\n    DR_REGS_IN"
    "return FPSETUP_EMPTY_TRIANGLE" "return DR_REGS_OUT, FPSETUP_EMPTY_TRIANGLE"
    "return FPSETUP_SUCCESS" "return DR_REGS_OUT, FPSETUP_SUCCESS"
    "void SETUP_FLOAT_PARAM(int comp, char *param /*unused*/, fp64_t *s_p, fp64_t *d_p_x, uint32_t conv, int is_unsigned)\n{"
    "#include \"dr_setup_native.h\"\nvoid SETUP_FLOAT_PARAM_emulated(int comp, char *param /*unused*/, fp64_t *s_p, fp64_t *d_p_x, uint32_t conv, int is_unsigned)\n{\n    DR_REGS_IN"
    "}\n\n// SETUP_FLAGS macro" "DR_REGS_OUT_STMT\n}\n\n// SETUP_FLAGS macro"
    "static void ARBITRARY_SETUP()\n{"
    "#include \"dr_arbitrary_native.h\"\nstatic void ARBITRARY_SETUP_emulated(void)\n{")
dr_patched_copy(lib/BRender-v1.3.2/drivers/pentprim/pfpsetup.c
    "#include \"x86emu.h\"" "#include \"x86emu.h\"\n#include \"dr_x87_local.h\""
    "static int SETUP_FLOAT(brp_vertex *v0, brp_vertex *v1, brp_vertex *v2)\n{"
    "#include \"dr_pfpsetup_native.h\"\nstatic int SETUP_FLOAT_emulated(brp_vertex *v0, brp_vertex *v1, brp_vertex *v2)\n{\n    DR_REGS_IN"
    "return FPSETUP_EMPTY_TRIANGLE" "return DR_REGS_OUT, FPSETUP_EMPTY_TRIANGLE"
    "return FPSETUP_SUCCESS" "return DR_REGS_OUT, FPSETUP_SUCCESS"
    "void SETUP_FLOAT_UV_PERSPECTIVE() {" "#include \"dr_pfpsetup_uv_native.h\"\nvoid SETUP_FLOAT_UV_PERSPECTIVE_emulated() {\n    DR_REGS_IN"
    "}\n\nvoid TriangleSetup_ZPT(" "DR_REGS_OUT_STMT\n}\n\nvoid TriangleSetup_ZPT("
    "int SETUP_FLOAT_CHECK_PERSPECTIVE_CHEAT() {"
    "#include \"dr_pfpsetup_cheat_native.h\"\nint SETUP_FLOAT_CHECK_PERSPECTIVE_CHEAT_emulated() {")
# The lit and unlit power-of-two rasterisers set every register before they
# read it, and their caller reads none after: local registers, no copy back.
# In front of them their native versions: port/dr_pow2_native.h.
dr_patched_copy(lib/BRender-v1.3.2/drivers/pentprim/zb8p2lit.c
    "#include \"x86emu.h\"" "#include \"x86emu.h\"\n#include \"dr_x87_local.h\""
    "void DRAW_ZTI_I8_D16_POW2(uint32_t *minorX, uint32_t *d_minorX, char direction, int32_t *halfCount, int pow2) {"
    "#include \"dr_pow2_native.h\"\n#include \"dr_p2_addr.h\"\nDR_POW2_DEFINE(DRAW_ZTI_I8_D16_POW2, 1)\nvoid DRAW_ZTI_I8_D16_POW2_emulated(uint32_t *minorX, uint32_t *d_minorX, char direction, int32_t *halfCount, int pow2) {\n    DR_REGS_IN"
    "intptr_t cb = 0" "DR_P2_BEGIN\n\tintptr_t cb = 0"
    "FSTP64(&workspace.depthAddress_double)" "FSTP64(&workspace.depthAddress_double)\n\tDR_P2_END")
dr_patched_copy(lib/BRender-v1.3.2/drivers/pentprim/zb8p2unl.c
    "#include \"x86emu.h\"" "#include \"x86emu.h\"\n#include \"dr_x87_local.h\""
    "void DRAW_ZT_I8_D16_POW2(uint32_t *minorX, uint32_t *d_minorX, char direction, int32_t *halfCount, int pow2) {"
    "#include \"dr_pow2_native.h\"\n#include \"dr_p2_addr.h\"\nDR_POW2_DEFINE(DRAW_ZT_I8_D16_POW2, 0)\nvoid DRAW_ZT_I8_D16_POW2_emulated(uint32_t *minorX, uint32_t *d_minorX, char direction, int32_t *halfCount, int pow2) {\n    DR_REGS_IN"
    "intptr_t cb = 0" "DR_P2_BEGIN\n\tintptr_t cb = 0"
    "FSTP64(&workspace.depthAddress_double)" "FSTP64(&workspace.depthAddress_double)\n\tDR_P2_END")
# The start of the power-of-two triangle functions without the x87 stack:
# port/dr_p2_addr.h. The blended one (zb8p2ulb.c) has the same code. No
# semicolons in the patch texts: CMake would split the argument there.
dr_patched_copy(lib/BRender-v1.3.2/drivers/pentprim/zb8p2ulb.c
    "void BR_ASM_CALL TriangleRender_ZTB_I8_D16_POW2(" "#include \"dr_p2_addr.h\"\nvoid BR_ASM_CALL TriangleRender_ZTB_I8_D16_POW2("
    "intptr_t cb = 0" "DR_P2_BEGIN\n\tintptr_t cb = 0"
    "FSTP64(&workspace.depthAddress_double)" "FSTP64(&workspace.depthAddress_double)\n\tDR_P2_END")
# The same start in the triangle functions for textures of any width
# (zb8awtm.c, three of them) and without a texture (zb8.c).
dr_patched_copy(lib/BRender-v1.3.2/drivers/pentprim/zb8awtm.c
    "#include \"common.h\"" "#include \"common.h\"\n#include \"dr_p2_addr.h\""
    "ALL:FILD(WORK_COLOUR_BASE)" "DR_ADDR_OPEN(WORK_COLOUR_BASE, WORK_DEPTH_BASE)\n    FILD(WORK_COLOUR_BASE)"
    "ALL:FSTP64(&workspace.depthAddress_double)" "FSTP64(&workspace.depthAddress_double)\n    DR_ADDR_CLOSE")
dr_patched_copy(lib/BRender-v1.3.2/drivers/pentprim/zb8.c
    "#include \"common.h\"" "#include \"common.h\"\n#include \"dr_p2_addr.h\""
    "// fild work.colour.base" "DR_ADDR_OPEN(0, 0)\n    // fild work.colour.base"
    "ALL:FSTP64(&workspace.depthAddress_double)" "FSTP64(&workspace.depthAddress_double)\n    DR_ADDR_CLOSE")
foreach(f fpsetup.c pfpsetup.c zb8p2lit.c zb8p2unl.c zb8p2ulb.c zb8awtm.c zb8.c)
    list(REMOVE_ITEM br_pentprim ${BR}/drivers/pentprim/${f})
    list(APPEND br_pentprim ${GEN}/lib/BRender-v1.3.2/drivers/pentprim/${f})
endforeach()
list(REMOVE_ITEM br_pentprim ${BR}/drivers/pentprim/fti8pizp.c)
list(APPEND br_pentprim ${GEN}/lib/BRender-v1.3.2/drivers/pentprim/fti8pizp.c)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    foreach(h dr_zpt_native.h dr_zpti_native.h dr_zpt.h dr_x87_local.h dr_setup_native.h dr_setup_helpers.h
            dr_fpsetup_native.h dr_pfpsetup_native.h dr_pfpsetup_uv_native.h dr_pfpsetup_cheat_native.h
            dr_arbitrary_native.h dr_pow2_native.h dr_p2_addr.h)
        configure_file(${CMAKE_CURRENT_LIST_DIR}/port/${h} ${GEN}/lib/BRender-v1.3.2/drivers/pentprim/${h} COPYONLY)
    endforeach()
endif()
# Triangles drawn on the second core (port/dr_pipe.c): match.c hands the
# blocks of its primitive tables to the pipeline.
dr_patched_copy(lib/BRender-v1.3.2/drivers/pentprim/match.c
    "void BR_ASM_CALL TriangleRenderNull(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2)"
    "#include \"dr_pipe_match.h\"\nvoid BR_ASM_CALL TriangleRenderNull(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2)")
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
    ${PG}/zb8awtm.c ${PG}/zb8.c ${BR}/drivers/pentprim/fti8_piz.c)
set(c1_srcs ${c1_draw} ${PG}/fpsetup.c ${PG}/pfpsetup.c ${BR}/drivers/pentprim/work.c
    ${GEN}/lib/BRender-v1.3.2/x86emu/x86emu.c)
dr_glob(br_vfb      ${BR}/drivers/virtual_fb)
# Clearing the depth buffer with memset(): port/dr_memfill.h.
dr_patched_copy(lib/BRender-v1.3.2/core/pixelmap/cmemloops.c
    "static br_uint_16 *MemFill16(br_uint_16 *dest, br_uint_16 value, br_uint_32 num)"
    "#include \"dr_memfill.h\"\nstatic br_uint_16 *MemFill16_upstream(br_uint_16 *dest, br_uint_16 value, br_uint_32 num)")
list(REMOVE_ITEM br_pixelmap ${BR}/core/pixelmap/cmemloops.c)
list(APPEND br_pixelmap ${GEN}/lib/BRender-v1.3.2/core/pixelmap/cmemloops.c)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    configure_file(${CMAKE_CURRENT_LIST_DIR}/port/dr_memfill.h ${GEN}/lib/BRender-v1.3.2/core/pixelmap/dr_memfill.h COPYONLY)
endif()

# x86emu holds the x87 FPU stack of the pentprim rasterisers, which are
# x86 assembly turned into C. Upstream declares it long double: 80 bits on
# x86, but 128-bit software floating point on riscv32 (__addtf3, __multf3
# for every triangle set-up). The code sets the FPU to 53-bit precision
# (fp_double_cw in fpsetup.c) and converts with double magic numbers, so
# double gives the same results. float would not.
#
# Every user includes the header as "x86emu.h" through the include path,
# and x86emu.c as "include/x86emu.h": the patched copies of both, side by
# side in generated/, take the place of the upstream folder.
# The x87 stack in single precision: port/dr_x87.h replaces the state
# struct and the FPU macros (upstream: long double, software on the P4).
dr_patched_copy(lib/BRender-v1.3.2/x86emu/include/x86emu.h
    "typedef struct x86emu_state_t {" "#include \"dr_x87.h\"\n#if 0 /* port/dr_x87.h */\ntypedef struct x86emu_state_t {"
    "#define CMP(val1, val2)" "#endif /* port/dr_x87.h */\n#define CMP(val1, val2)")
dr_patched_copy(lib/BRender-v1.3.2/x86emu/x86emu.c
    "#include \"include/x86emu.h\"" "#include \"include/x86emu.h\" /* the patched copy */")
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
# allsys.c: the action replay buffer is 15 MB less the screen, sized for a
# 1997 PC with 16 MB that swapped. In a race the game uses about 22 MB
# besides (measured natively with heaptrack); the badge has about 28 MB of
# PSRAM free. DR_REPLAY_BYTES (6 MB) gives replays of about 40% the length.
dr_patched_copy(src/DETHRACE/pc-all/allsys.c
    "lba = 15000000" "lba = DR_REPLAY_BYTES")
# The fog pass with locals: port/dr_depth.h.
dr_patched_copy(src/DETHRACE/common/depth.c
    "#include \"depth.h\"" "#include \"depth.h\"\n#include \"dr_pipe_sync.h\""
    "void DoHorizon(br_pixelmap* pRender_buffer, br_pixelmap* pDepth_buffer, br_actor* pCamera, br_matrix34* pCamera_to_world) {"
    "void DoHorizon(br_pixelmap* pRender_buffer, br_pixelmap* pDepth_buffer, br_actor* pCamera, br_matrix34* pCamera_to_world) {\n    DR_PIPE_SYNC"
    "void DepthEffect(br_pixelmap* pRender_buffer, br_pixelmap* pDepth_buffer, br_actor* pCamera, br_matrix34* pCamera_to_world) {"
    "void DepthEffect(br_pixelmap* pRender_buffer, br_pixelmap* pDepth_buffer, br_actor* pCamera, br_matrix34* pCamera_to_world) {\n    DR_PIPE_SYNC"
    "void DoDepthByShadeTable(br_pixelmap* pRender_buffer, br_pixelmap* pDepth_buffer, br_pixelmap* pShade_table, int pShade_table_power, int pStart, int pEnd) {"
    "#include \"dr_depth.h\"\nvoid DoDepthByShadeTable_upstream(br_pixelmap* pRender_buffer, br_pixelmap* pDepth_buffer, br_pixelmap* pShade_table, int pShade_table_power, int pStart, int pEnd) {")
# The game's own drawing inside a scene waits for the second core:
# port/dr_pipe_sync.h.
dr_patched_copy(src/DETHRACE/common/spark.c
    "#include \"spark.h\"" "#include \"spark.h\"\n#include \"dr_pipe_sync.h\""
    "int DrawLine3D(br_vector3* start, br_vector3* end, br_pixelmap* pScreen, br_pixelmap* pDepth_buffer, br_pixelmap* shade_table) {"
    "int DrawLine3D(br_vector3* start, br_vector3* end, br_pixelmap* pScreen, br_pixelmap* pDepth_buffer, br_pixelmap* shade_table) {\n    DR_PIPE_SYNC"
    "void SmokeCircle(br_vector3* o, br_scalar r, br_scalar extra_z, br_scalar strength, br_scalar pAspect, br_pixelmap* pRender_screen, br_pixelmap* pDepth_buffer, br_pixelmap* pShade_table) {"
    "void SmokeCircle(br_vector3* o, br_scalar r, br_scalar extra_z, br_scalar strength, br_scalar pAspect, br_pixelmap* pRender_screen, br_pixelmap* pDepth_buffer, br_pixelmap* pShade_table) {\n    DR_PIPE_SYNC"
    "void DrawTheGlow(br_pixelmap* pRender_screen, br_pixelmap* pDepth_buffer, br_actor* pCamera) {"
    "void DrawTheGlow(br_pixelmap* pRender_screen, br_pixelmap* pDepth_buffer, br_actor* pCamera) {\n    DR_PIPE_SYNC")
list(REMOVE_ITEM dr_common ${D}/src/DETHRACE/common/spark.c)
list(APPEND dr_common ${GEN}/src/DETHRACE/common/spark.c)
list(REMOVE_ITEM dr_common ${D}/src/DETHRACE/common/depth.c)
list(APPEND dr_common ${GEN}/src/DETHRACE/common/depth.c)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    configure_file(${CMAKE_CURRENT_LIST_DIR}/port/dr_depth.h ${GEN}/src/DETHRACE/common/dr_depth.h COPYONLY)
endif()
set(dr_pcall ${GEN}/src/DETHRACE/pc-all/allsys.c ${D}/src/DETHRACE/pc-all/allnet.c)
set(dr_main ${D}/src/DETHRACE/main.c)
dr_glob(dr_s3 ${D}/src/S3)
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

set(dr_game_inc
    ${D}/src/DETHRACE ${D}/src/DETHRACE/common ${D}/src/DETHRACE/pd
    ${D}/src/smackw32/include ${D}/src/harness/include ${D}/src/S3/include)
set(dr_harness_inc ${D}/src/harness ${D} ${GEN}/harness ${D}/src/harness/include ${D}/lib/inih)

# --- the port ------------------------------------------------------------

set(port_srcs
    ${P}/dr_tanmatsu.c
    ${P}/dr_platform.c
    ${P}/dr_input.c
    ${P}/dr_pad.c
    ${P}/dr_sqrt.c
    ${P}/dr_os.c
    ${P}/dr_audio.c
    ${P}/dr_cd.c
    ${P}/dr_files.c
    ${P}/dr_sdcache.c
    ${P}/stb_vorbis_impl.c
)

set(engine_srcs
    ${br_fmt} ${br_fw} ${br_host} ${br_math} ${br_nulldev} ${br_pixelmap} ${br_std} ${br_v1db}
    ${br_softrend} ${br_pentprim} ${br_vfb} ${br_x86emu}
    ${dr_common} ${dr_pcall} ${dr_main} ${dr_s3} ${dr_smackw32} ${dr_smacker} ${dr_inih} ${dr_harness})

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
dr_target("${dr_s3}"       "${D}/src/S3/include;${br_common_inc};${D}/src/harness/include" "${br_defs};DETHRACE_FIX_BUGS")
dr_target("${dr_smackw32}" "${D}/src/smackw32/include;${D};${D}/src/harness/include;${br_common_inc};${D}/lib/libsmacker" "${br_defs}")
dr_target("${dr_common};${dr_pcall}" "${D}/src/DETHRACE/pc-all;${dr_game_inc};${br_common_inc}" "${br_defs};DETHRACE_FIX_BUGS;DETHRACE_3DFX_PATCH;INSIDE_DETHRACE;DR_REPLAY_BYTES=6000000")
# The game's main() becomes dethrace_main(): the port's game task calls it.
dr_target("${dr_main}" "${dr_game_inc};${br_common_inc}" "${br_defs};DETHRACE_FIX_BUGS;DETHRACE_3DFX_PATCH;INSIDE_DETHRACE;main=dethrace_main")

# Port files that include engine headers are built against them, with the
# port's own warnings.
set(port_inc ${D}/lib/stb/include ${D}/src/harness/include ${D}/src/S3/include ${br_common_inc} ${D}/src/DETHRACE ${D}/src/DETHRACE/common ${D}/src/DETHRACE/pd)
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
foreach(sym ${dr_pipe_setups} BrZbSceneRenderBegin BrZbSceneRenderAdd BrZbSceneRenderEnd BrZbSceneRender BrZbModelRender BrDbModelRender)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${sym}")
endforeach()

# The badge has no working directory, and exit() must go back to the
# launcher: port/dr_files.c and port/dr_tanmatsu.c. LoadKeyMapping: the
# driving keys on the arrows (port/dr_input.c). fread: the profiler's file
# marks. sdmmc_*: the read cache under FatFS (port/dr_sdcache.c).
# BrTokenType: a cache in front of BRender's token list (port/dr_os.c).
# DoInterfaceScreen: a menu is on the screen (port/dr_pad.c).
# sqrt: correctly rounded with integer steps, not bit by bit (port/dr_sqrt.c).
foreach(sym exit fopen access stat opendir remove rename mkdir getcwd chdir LoadKeyMapping fread BrTokenType
        DoInterfaceScreen sqrt
        sdmmc_read_sectors sdmmc_write_sectors sdmmc_erase_sectors)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${sym}")
endforeach()
