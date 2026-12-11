# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The badge's source patches (components/dethrace/patches.cmake) on the PC
# test build's copy of the dethrace tree. tools/host/build.sh runs it twice:
#
#   cmake -DMODE=list  -DUPSTREAM=<dethrace submodule> -DTREE=<copy> -DLIST=<file> -P apply_patches.cmake
#       writes the patched files' names to LIST, as rsync patterns
#       ("/lib/.../fpsetup.c"): the copy step leaves them alone;
#   cmake -DMODE=apply -DUPSTREAM=<dethrace submodule> -DTREE=<copy> -P apply_patches.cmake
#       reads each file from UPSTREAM (never changed), patches it and writes
#       it into TREE, only when the result differs from what is there (so an
#       unchanged file keeps its time and is not built again).
#
# Same rules as the badge's dr_patched_copy() (components/dethrace/
# CMakeLists.txt): pairs of texts, each found exactly once, or with "ALL:"
# at least once; one call for a file.

cmake_minimum_required(VERSION 3.20)

foreach(v MODE UPSTREAM TREE)
    if(NOT DEFINED ${v})
        message(FATAL_ERROR "apply_patches.cmake: -D${v}=... is missing")
    endif()
endforeach()
get_filename_component(PATCHES ${CMAKE_CURRENT_LIST_DIR}/../../components/dethrace/patches.cmake ABSOLUTE)

function(dr_patched_copy rel)
    get_property(done GLOBAL PROPERTY DR_PATCHED_FILES)
    if(rel IN_LIST done)
        message(FATAL_ERROR "${rel} is patched twice: put all its pairs in one dr_patched_copy()")
    endif()
    set_property(GLOBAL APPEND PROPERTY DR_PATCHED_FILES ${rel})
    if(MODE STREQUAL "list")
        return()
    endif()
    file(READ ${UPSTREAM}/${rel} text)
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
            message(FATAL_ERROR "${rel} changed upstream: \"${from}\" is gone. Check the patch in ${PATCHES}")
        endif()
        string(FIND "${text}" "${from}" rat REVERSE)
        if(NOT all AND NOT rat EQUAL at)
            message(FATAL_ERROR "${rel}: \"${from}\" is there more than once. Make the text longer.")
        endif()
        string(REPLACE "${from}" "${to}" text "${text}")
    endforeach()
    file(WRITE ${TREE}/${rel}.new "${text}")
    configure_file(${TREE}/${rel}.new ${TREE}/${rel} COPYONLY)
    file(REMOVE ${TREE}/${rel}.new)
endfunction()

include(${PATCHES})

get_property(done GLOBAL PROPERTY DR_PATCHED_FILES)
if(MODE STREQUAL "list")
    set(out "")
    foreach(rel ${done})
        string(APPEND out "/${rel}\n")
    endforeach()
    file(WRITE ${LIST} "${out}")
else()
    list(LENGTH done n)
    message(STATUS "apply_patches: ${n} files patched from ${PATCHES}")
endif()
