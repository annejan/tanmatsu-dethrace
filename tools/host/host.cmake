# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The PC test build's additions to upstream's own CMake build, without a
# change to upstream's CMake files: tools/host/build.sh passes this file as
# CMAKE_PROJECT_dethrace_INCLUDE, so it runs right after project(dethrace)
# in the top CMakeLists.txt, before upstream adds its subfolders.
#
# Cache variables (build.sh sets them):
#   DR_REPO          the tanmatsu-dethrace checkout
#   DR_REPLAY_BYTES  the badge's replay buffer size (patched into allsys.c)
#   DR_HOST_CFLAGS   extra flags for every file (DR_ZPT_CHECK, ...)
#   DR_PIPE_SRC      the copy of port/dr_pipe.c to build (maybe changed by
#                    PIPE_SCAN or HC_NEG)
#   DR_PIPE_CFLAGS   extra flags for that copy only (DR_PIPE_CHECK, ...)

set(DR_PORT ${DR_REPO}/components/dethrace/port)
set(DR_HOST ${DR_REPO}/tools/host)

# The patched files include port headers (dr_x87.h, dr_zpt.h, ...): the
# badge build copies them next to the patched files, here they come from
# the port folder. Every port header name starts with dr_, so none can
# shadow an upstream header.
include_directories(${DR_PORT})
add_compile_definitions(DR_REPLAY_BYTES=${DR_REPLAY_BYTES})
# The badge compiles the engine with these (engine_opts in
# components/dethrace/CMakeLists.txt): the same meaning for overflow,
# aliasing and char here. -ffp-contract=off: the badge has it on the
# rasterisers; on x86-64 GCC fuses nothing anyway without -mfma.
add_compile_options(-fwrapv -fno-strict-aliasing -fno-aggressive-loop-optimizations -fsigned-char
    -fno-math-errno -ffp-contract=off)
if(DR_HOST_CFLAGS)
    separate_arguments(dr_host_cflags UNIX_COMMAND "${DR_HOST_CFLAGS}")
    add_compile_options(${dr_host_cflags})
endif()

# The rest needs upstream's targets: at the end of the top CMakeLists.txt.
# (The arguments of a deferred call are read when it runs: DR_HOST, not
# CMAKE_CURRENT_LIST_DIR.)
cmake_language(DEFER CALL include ${DR_HOST}/host_targets.cmake)
