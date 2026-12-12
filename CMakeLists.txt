# SPDX-FileCopyrightText: 2024 Nicolai Electronics
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: CC0-1.0
cmake_minimum_required(VERSION 3.10)
# The port kit's components, from the submodule at port-kit/.
set(EXTRA_COMPONENT_DIRS ${CMAKE_CURRENT_LIST_DIR}/port-kit/components)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(application)

# The engine's initialised data in PSRAM (components/dethrace/Kconfig): after
# the link its start values go into their hole in flash, and after elf2image
# the app image is checked (tools/dr_ext_data.py).
if(CONFIG_DR_DATA_IN_PSRAM)
    idf_build_get_property(dr_elf EXECUTABLE)
    idf_build_get_property(dr_python PYTHON)
    idf_build_get_property(dr_build BUILD_DIR)
    add_custom_command(TARGET ${dr_elf} POST_BUILD
        COMMAND ${dr_python} ${CMAKE_CURRENT_LIST_DIR}/tools/dr_ext_data.py postlink $<TARGET_FILE:${dr_elf}>
        VERBATIM)
    add_custom_target(dr_ext_data_verify ALL
        COMMAND ${dr_python} ${CMAKE_CURRENT_LIST_DIR}/tools/dr_ext_data.py verify
            $<TARGET_FILE:${dr_elf}> ${dr_build}/${CMAKE_PROJECT_NAME}.bin ${dr_build}/${CMAKE_PROJECT_NAME}.map
        DEPENDS gen_project_binary
        VERBATIM)
endif()
