# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The port's changes to upstream source files: find-and-replace pairs, one
# dr_patched_copy(<file in dethrace/> <from> <to> ...) call for each file.
# Two builds include this file, and each defines dr_patched_copy() first:
#  - the badge build, components/dethrace/CMakeLists.txt: patched copies in
#    the build folder, which then take the place of the originals;
#  - the PC test build, tools/host/apply_patches.cmake: the same pairs on
#    its own copy of the dethrace tree (tools/host/README.md).
# So the PC tests run the badge's patched code. Only calls go here.
#
# Rules for the texts (from tanmatsu-shadowwarrior's sw_patched_copy()):
#  - no semicolon: CMake would take the text for two;
#  - square brackets only in pairs, for the same reason;
#  - all on one line: some upstream files have DOS line ends;
#  - one call for a file, with all its pairs.
# A text must be found exactly once; a text that starts with ALL: may be
# found more than once (at least once), and every place gets the new text.

# --- BRender ---------------------------------------------------------------

# The perspective texture mappers, native: port/dr_zpt_native.h and
# port/dr_zpti_native.h (made by tools/gen_zpt_native.py) and port/dr_zpt.h,
# around the originals. The trapezium code around them with local
# registers (port/dr_x87_local.h): it sets each one before it reads it, also
# after a scan line, and its callers set them again after it; the native
# scan lines do not touch the global ones.
dr_patched_copy(lib/BRender-v1.3.2/drivers/pentprim/fti8pizp.c
    "#include \"x86emu.h\"" "#include \"x86emu.h\"\n#include \"dr_x87_local.h\"\n#define DR_BAND_DEFINE\n#include \"dr_band.h\""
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
# (zb8awtm.c, three of them) and without a texture (zb8.c). A scan line
# outside the band of port/dr_band.h skips its pixels (DR_BAND_JG_D).
dr_patched_copy(lib/BRender-v1.3.2/drivers/pentprim/zb8awtm.c
    "#include \"common.h\"" "#include \"common.h\"\n#include \"dr_p2_addr.h\"\n#include \"dr_band.h\""
    "ALL:JG_D(ecx.int_val, lineDrawn, direction)" "DR_BAND_JG_D(ecx.int_val, lineDrawn, direction)"
    "ALL:FILD(WORK_COLOUR_BASE)" "DR_ADDR_OPEN(WORK_COLOUR_BASE, WORK_DEPTH_BASE)\n    FILD(WORK_COLOUR_BASE)"
    "ALL:FSTP64(&workspace.depthAddress_double)" "FSTP64(&workspace.depthAddress_double)\n    DR_ADDR_CLOSE")
dr_patched_copy(lib/BRender-v1.3.2/drivers/pentprim/zb8.c
    "#include \"common.h\"" "#include \"common.h\"\n#include \"dr_p2_addr.h\"\n#include \"dr_band.h\""
    "JG_D(ecx.int_val, lineDrawn, direction)" "DR_BAND_JG_D(ecx.int_val, lineDrawn, direction)"
    "// fild work.colour.base" "DR_ADDR_OPEN(0, 0)\n    // fild work.colour.base"
    "ALL:FSTP64(&workspace.depthAddress_double)" "FSTP64(&workspace.depthAddress_double)\n    DR_ADDR_CLOSE")

# The same band test in the lit triangles without a texture.
dr_patched_copy(lib/BRender-v1.3.2/drivers/pentprim/fti8_piz.c
    "#include \"common.h\"" "#include \"common.h\"\n#include \"dr_band.h\""
    "JG_D(ebp.int_val, no_pixels, dirn)" "DR_BAND_JG_D(ebp.int_val, no_pixels, dirn)")

# Triangles drawn on the second core (port/dr_pipe.c): match.c hands the
# blocks of its primitive tables to the pipeline.
dr_patched_copy(lib/BRender-v1.3.2/drivers/pentprim/match.c
    "void BR_ASM_CALL TriangleRenderNull(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2)"
    "#include \"dr_pipe_match.h\"\nvoid BR_ASM_CALL TriangleRenderNull(brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2)")

# Clearing the depth buffer with memset(): port/dr_memfill.h.
dr_patched_copy(lib/BRender-v1.3.2/core/pixelmap/cmemloops.c
    "static br_uint_16 *MemFill16(br_uint_16 *dest, br_uint_16 value, br_uint_32 num)"
    "#include \"dr_memfill.h\"\nstatic br_uint_16 *MemFill16_upstream(br_uint_16 *dest, br_uint_16 value, br_uint_32 num)")

# A model's faces in groups by the first face of each material, not by the
# material's address: port/dr_prep_order.h. The pictures no longer follow
# the heap layout.
dr_patched_copy(lib/BRender-v1.3.2/core/v1db/prepmesh.c
    "#include \"formats.h\"" "#include \"formats.h\"\n#include \"dr_prep_order.h\""
    "if(f1->material > f2->material)" "if(DR_FACE_RANK(f1) > DR_FACE_RANK(f2))"
    "if(f1->material < f2->material)" "if(DR_FACE_RANK(f1) < DR_FACE_RANK(f2))"
    "ALL:if(compareModel->faces[tv1->f].material > compareModel->faces[tv2->f].material)"
    "if(DR_FACE_RANK_I(tv1->f) > DR_FACE_RANK_I(tv2->f))"
    "ALL:if(compareModel->faces[tv1->f].material < compareModel->faces[tv2->f].material)"
    "if(DR_FACE_RANK_I(tv1->f) < DR_FACE_RANK_I(tv2->f))"
    "\tcompareModel = model" "\tDR_PREP_RANK(model)\n\tcompareModel = model")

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

# --- dethrace -------------------------------------------------------------

# allsys.c: the action replay buffer is 15 MB less the screen, sized for a
# 1997 PC with 16 MB that swapped. In a race the game uses about 22 MB
# besides (measured natively with heaptrack); the badge has about 28 MB of
# PSRAM free. DR_REPLAY_BYTES (6 MB) gives replays of about 40% the length.
dr_patched_copy(src/DETHRACE/pc-all/allsys.c
    "lba = 15000000" "lba = DR_REPLAY_BYTES")

# The fog pass with locals: port/dr_depth.h.
# DoHorizon() needs no wait: it adds the sky model to the scene and draws
# nothing itself (it waited from build 23 to 30: 14 ms a frame).
dr_patched_copy(src/DETHRACE/common/depth.c
    "void DoDepthByShadeTable(br_pixelmap* pRender_buffer, br_pixelmap* pDepth_buffer, br_pixelmap* pShade_table, int pShade_table_power, int pStart, int pEnd) {"
    "#include \"dr_depth.h\"\nvoid DoDepthByShadeTable_upstream(br_pixelmap* pRender_buffer, br_pixelmap* pDepth_buffer, br_pixelmap* pShade_table, int pShade_table_power, int pStart, int pEnd) {")

# The game's own drawing inside a scene, smoke and the 3D lines, as jobs for
# the second core: port/dr_spark.h. DrawLine3D() queues its DrawLine2D().
# SmokeCircle() becomes SmokeCircle_upstream(), whose lines are kept and
# queued by the new SmokeCircle() in dr_spark.h. Where no job can be queued
# they wait for the second core (port/dr_pipe_sync.h): SmokeCircle() (also
# behind DrawTheGlow()) only past its early returns, so a smoke circle off
# the screen costs no wait.
dr_patched_copy(src/DETHRACE/common/spark.c
    "#include <stdlib.h>" "#include <stdlib.h>\n#include \"dr_spark.h\""
    "    return DrawLine2D(&o, &p, pScreen, pDepth_buffer, 1.0, shade_table);"
    "    return dr_line2d(&o, &p, pScreen, pDepth_buffer, 1.0, shade_table);"
    "void SmokeCircle(br_vector3* o, br_scalar r, br_scalar extra_z, br_scalar strength, br_scalar pAspect, br_pixelmap* pRender_screen, br_pixelmap* pDepth_buffer, br_pixelmap* pShade_table) {"
    "void SmokeCircle_upstream(br_vector3* o, br_scalar r, br_scalar extra_z, br_scalar strength, br_scalar pAspect, br_pixelmap* pRender_screen, br_pixelmap* pDepth_buffer, br_pixelmap* pShade_table) {"
    "        line = SmokeLine;" "        line = DR_SMOKE_LINE;"
    "    shade_ptr = (tU8*)pShade_table->pixels + pShade_table->row_bytes * (pShade_table->base_y + 1)"
    "    DR_SMOKE_SYNC\n    shade_ptr = (tU8*)pShade_table->pixels + pShade_table->row_bytes * (pShade_table->base_y + 1)")

# gCosine_array one float longer: an angle of exactly pi/2 reads element 64,
# past the end (port/dr_cosine.h). It stays 0, cos(pi/2).
# The car shadows' scenes do not wait for the second core at their end: the
# main scene comes right after them (port/dr_pipe_sync.h, DR_PIPE_LAZY).
# The 2D drawing after the scenes: the masked and on-screen copies and the
# cockpit image queue jobs (port/dr_twod.h); the sheared, scaled and doubled
# copies wait for the queued jobs first.
dr_patched_copy(src/DETHRACE/common/graphics.c
    "float gCosine_array[64]" "#include \"dr_cosine.h\"\nextern float gCosine_array[64] DR_COSINE_65"
    "#include \"graphics.h\"" "#include \"graphics.h\"\n#include \"dr_pipe_sync.h\""
    "        RenderShadows(gUniverse_actor, &gProgram_state.track_spec, gCamera, &gCamera_to_world)"
    "        DR_PIPE_LAZY(RenderShadows(gUniverse_actor, &gProgram_state.track_spec, gCamera, &gCamera_to_world))"
    "#include <math.h>" "#include <math.h>\n#define DR_TWOD_GRAPHICS\n#include \"dr_twod.h\""
    "void DRPixelmapRectangleMaskedCopy(br_pixelmap* pDest," "void DRPixelmapRectangleMaskedCopy_upstream(br_pixelmap* pDest,"
    "void DRPixelmapRectangleOnscreenCopy(br_pixelmap* pDest," "void DRPixelmapRectangleOnscreenCopy_upstream(br_pixelmap* pDest,"
    "void CopyStripImage(br_pixelmap* pDest," "void CopyStripImage_upstream(br_pixelmap* pDest,"
    "void DRPixelmapRectangleShearedCopy(br_pixelmap* pDest, br_int_16 pDest_x, br_int_16 pDest_y, br_pixelmap* pSource, br_int_16 pSource_x, br_int_16 pSource_y, br_int_16 pWidth, br_int_16 pHeight, tX1616 pShear) {" "void DRPixelmapRectangleShearedCopy(br_pixelmap* pDest, br_int_16 pDest_x, br_int_16 pDest_y, br_pixelmap* pSource, br_int_16 pSource_x, br_int_16 pSource_y, br_int_16 pWidth, br_int_16 pHeight, tX1616 pShear) {\n    DR_TWOD_SYNC(pDest->pixels);"
    "void DRPixelmapRectangleVScaledCopy(br_pixelmap* pDest, br_int_16 pDest_x, br_int_16 pDest_y, br_pixelmap* pSource, br_int_16 pSource_x, br_int_16 pSource_y, br_int_16 pWidth, br_int_16 pHeight) {" "void DRPixelmapRectangleVScaledCopy(br_pixelmap* pDest, br_int_16 pDest_x, br_int_16 pDest_y, br_pixelmap* pSource, br_int_16 pSource_x, br_int_16 pSource_y, br_int_16 pWidth, br_int_16 pHeight) {\n    DR_TWOD_SYNC(pDest->pixels);"
    "void DRPixelmapDoubledCopy(br_pixelmap* pDestn, br_pixelmap* pSource, int pSource_width, int pSource_height, int pX_offset, int pY_offset) {" "void DRPixelmapDoubledCopy(br_pixelmap* pDestn, br_pixelmap* pSource, int pSource_width, int pSource_height, int pX_offset, int pY_offset) {\n    DR_TWOD_SYNC(pDestn->pixels);")

# The frame's 2D drawing on the second core (port/dr_twod.h): DimRectangle()
# queues a job in a 2D frame.
dr_patched_copy(src/DETHRACE/common/displays.c
    "#include <stdlib.h>" "#include <stdlib.h>\n#define DR_TWOD_DISPLAYS\n#include \"dr_twod.h\""
    "void DimRectangle(br_pixelmap* pPixelmap," "void DimRectangle_upstream(br_pixelmap* pPixelmap,")

# MungePedestrians() with fewer cache lines (port/dr_peds.h): a
# pedestrian's position next to its actor pointer, and a far pedestrian's
# active flag written only when it changes (bench option inactive=). The
# check mode DR_PEDS_CHECK hashes the pedestrians at DR_PEDS_FRAME().
dr_patched_copy(src/DETHRACE/dr_types.h
    "#include \"brender.h\"" "#include \"brender.h\"\n#include \"dr_peds.h\""
    "// @0x48\n    tPlayer_ID murderer" "// @0x48\n    DR_PED_POS\n    tPlayer_ID murderer"
    "// @0x90\n    br_vector3 pos" "// @0x90\n    DR_PED_OLD_POS")
dr_patched_copy(src/DETHRACE/common/pedestrn.c
    "max_distance)) {\n                the_pedestrian->active = 0"
    "max_distance)) {\n                DR_PED_FAR(the_pedestrian)"
    "    gVesuvians_last_time = gVesuvians_this_time"
    "    DR_PEDS_FRAME() gVesuvians_last_time = gVesuvians_this_time")

# --- S3 (sound) -------------------------------------------------------------

# S3's random numbers through dr_s3_rand() (port/dr_s3_rand.h): rand() as
# upstream, but a generator of its own in a bench race (port/dr_bench.c), so
# sounds take no numbers from the game's rand().
dr_patched_copy(src/S3/s3.c
    "#include \"s3.h\"" "#include \"s3.h\"\n#include \"dr_s3_rand.h\""
    "return rand() %" "return dr_s3_rand() %"
    "return (double)rand() *" "return (double)dr_s3_rand() *")
