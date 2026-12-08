cmake_minimum_required(VERSION 3.24)
project(sentinel VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(CTest)
find_program(VERILATOR_EXECUTABLE verilator REQUIRED)

add_executable(sentinel-host software/main.cpp)
target_include_directories(sentinel-host PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(sentinel-host PRIVATE -Wall -Wextra -Wpedantic -Werror)
install(TARGETS sentinel-host RUNTIME DESTINATION bin)
install(FILES README.md LICENSE DESTINATION share/doc/sentinel)

set(SENTINEL_RTL ${CMAKE_CURRENT_SOURCE_DIR}/hardware/ethernet_echo.sv)
set(VERILATOR_COMMON_ARGS
    --cc
    --exe
    --build
    --top-module ethernet_echo
    --language 1800-2017
    -Wall)

set(RTL_TEST_DIR ${CMAKE_CURRENT_BINARY_DIR}/rtl_test)
set(RTL_TEST_BINARY ${RTL_TEST_DIR}/sentinel-rtl-tests)
add_custom_command(
    OUTPUT ${RTL_TEST_BINARY}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${RTL_TEST_DIR}
    COMMAND ${VERILATOR_EXECUTABLE}
            ${VERILATOR_COMMON_ARGS}
            --Mdir ${RTL_TEST_DIR}
            -CFLAGS "-std=c++20 -I${CMAKE_CURRENT_SOURCE_DIR}/include"
            -o sentinel-rtl-tests
            ${SENTINEL_RTL}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/rtl_test.cpp
    DEPENDS
            ${SENTINEL_RTL}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/rtl_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/include/sentinel/frame.hpp
    VERBATIM)
add_custom_target(sentinel-rtl-tests ALL DEPENDS ${RTL_TEST_BINARY})

set(SIM_DIR ${CMAKE_CURRENT_BINARY_DIR}/sim)
set(SIM_BINARY ${SIM_DIR}/sentinel-sim)
add_custom_command(
    OUTPUT ${SIM_BINARY}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${SIM_DIR}
    COMMAND ${VERILATOR_EXECUTABLE}
            ${VERILATOR_COMMON_ARGS}
            --Mdir ${SIM_DIR}
            -CFLAGS "-std=c++20 -I${CMAKE_CURRENT_SOURCE_DIR}/include"
            -o sentinel-sim
            ${SENTINEL_RTL}
            ${CMAKE_CURRENT_SOURCE_DIR}/simulation/tap_harness.cpp
    DEPENDS
            ${SENTINEL_RTL}
            ${CMAKE_CURRENT_SOURCE_DIR}/simulation/tap_harness.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/include/sentinel/frame.hpp
    VERBATIM)
add_custom_target(sentinel-sim ALL DEPENDS ${SIM_BINARY})

if(BUILD_TESTING)
    add_test(
        NAME sentinel-rtl-lint
        COMMAND ${VERILATOR_EXECUTABLE}
                --lint-only
                --Wall
                --top-module ethernet_echo
                --language 1800-2017
                ${SENTINEL_RTL})
    add_test(NAME sentinel-rtl COMMAND ${RTL_TEST_BINARY})
endif()

# V3 FPGA synthesis packaging. Explicit target only: it is not part of ALL,
# so the default simulation/test build is unchanged.
set(FPGA_PART "xc7a100tcsg324-1" CACHE STRING "Xilinx part used by fpga-synth")
set(FPGA_SYNTH_DIR ${CMAKE_CURRENT_BINARY_DIR}/fpga)
find_program(VIVADO_EXECUTABLE vivado)
if(VIVADO_EXECUTABLE)
    add_custom_target(fpga-synth
        COMMAND ${CMAKE_COMMAND} -E make_directory ${FPGA_SYNTH_DIR}
        COMMAND ${VIVADO_EXECUTABLE} -mode batch -notrace
                -source ${CMAKE_CURRENT_SOURCE_DIR}/scripts/synth.tcl
                -tclargs -part ${FPGA_PART} -top sentinel_top -out ${FPGA_SYNTH_DIR}
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Synthesizing sentinel_top with Vivado"
        VERBATIM)
else()
    add_custom_target(fpga-synth
        COMMAND ${CMAKE_COMMAND} -E echo
                "Vivado not found; fpga-synth requires Vivado (see README)."
        COMMAND ${CMAKE_COMMAND} -E false
        VERBATIM)
endif()
