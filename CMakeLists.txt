#############################################################[Overview]###################################################################
# AiPi-MagicV1 Power board firmware (CH32V203G6U6, FreeRTOS).
#
# The RISC-V toolchain comes in as the git submodule `tools/toolchain`
# (https://github.com/Ai-Thinker-AIoT/Ai-Thinker-WCH-Toolchain.git), so no
# MounRiver Studio installation is required.
#
#   git submodule update --init --recursive      # first time only
#   cmake -B build -G "Unix Makefiles"
#   cmake --build build -j
#
# Override the toolchain location / prefix when needed:
#   cmake -B build -DTOOLCHAIN_DIR=/opt/riscv-none-elf -DTOOLCHAIN_PREFIX=riscv-none-elf-
##########################################################################################################################################

cmake_minimum_required(VERSION 3.16)

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR riscv)

# Skip compiler probe runs (bare-metal target, nothing can be executed)
set(CMAKE_C_COMPILER_WORKS TRUE)
set(CMAKE_CXX_COMPILER_WORKS TRUE)
set(CMAKE_ASM_COMPILER_WORKS TRUE)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ---------------------------------------------------------------------------
# Toolchain
# ---------------------------------------------------------------------------
set(TOOLCHAIN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tools/toolchain" CACHE PATH
    "Directory of the RISC-V toolchain (default: tools/toolchain submodule)")
set(TOOLCHAIN_PREFIX "riscv-none-elf-" CACHE STRING "Toolchain executable prefix")

if(EXISTS "${TOOLCHAIN_DIR}/bin/${TOOLCHAIN_PREFIX}gcc")
    set(_TC_BIN "${TOOLCHAIN_DIR}/bin")
else()
    # Fall back to a toolchain that is already on PATH
    find_program(_TC_GCC NAMES "${TOOLCHAIN_PREFIX}gcc")
    if(NOT _TC_GCC)
        message(FATAL_ERROR
            "No RISC-V toolchain found.\n"
            "  expected: ${TOOLCHAIN_DIR}/bin/${TOOLCHAIN_PREFIX}gcc\n"
            "  Run:      git submodule update --init --recursive\n"
            "  or set -DTOOLCHAIN_DIR=<toolchain root>")
    endif()
    get_filename_component(_TC_BIN "${_TC_GCC}" DIRECTORY)
endif()

set(CMAKE_C_COMPILER   "${_TC_BIN}/${TOOLCHAIN_PREFIX}gcc")
set(CMAKE_CXX_COMPILER "${_TC_BIN}/${TOOLCHAIN_PREFIX}g++")
set(CMAKE_ASM_COMPILER "${_TC_BIN}/${TOOLCHAIN_PREFIX}gcc")
set(CMAKE_OBJCOPY      "${_TC_BIN}/${TOOLCHAIN_PREFIX}objcopy")
set(CMAKE_OBJDUMP      "${_TC_BIN}/${TOOLCHAIN_PREFIX}objdump")
set(CMAKE_SIZE         "${_TC_BIN}/${TOOLCHAIN_PREFIX}size")
set(CMAKE_AR           "${_TC_BIN}/${TOOLCHAIN_PREFIX}ar")

set(CMAKE_C_OUTPUT_EXTENSION .o)
set(CMAKE_CXX_OUTPUT_EXTENSION .o)

# ---------------------------------------------------------------------------
# Project
# ---------------------------------------------------------------------------
set(PROJECT_NAME "AiPi-MagicV1-Power")
set(TARGET_ARTIFACT "${PROJECT_NAME}.elf")

project("${PROJECT_NAME}" LANGUAGES C ASM CXX)

# Keep __FILE__ paths relative to the source tree
add_compile_options(-fmacro-prefix-map=${CMAKE_SOURCE_DIR}=..)

# ---------------------------------------------------------------------------
# Sources
# ---------------------------------------------------------------------------
set(SRC_FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/User/main.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/User/axk_clock.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/User/axk_power_ch.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/User/axk_power_adc.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/User/axk_power_math.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/User/axk_power_current.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/User/axk_power_plug.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/User/axk_ddcp_line.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/User/axk_power_ddcp.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ddcp/src/axk_ddcp.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ddcp/src/axk_ddcp_plugin.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/User/axk_console.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/User/ch32v20x_it.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/User/system_ch32v20x.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Startup/startup_ch32v20x_D6.S"
    "${CMAKE_CURRENT_SOURCE_DIR}/Debug/debug.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Core/core_riscv.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Peripheral/src/ch32v20x_adc.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Peripheral/src/ch32v20x_bkp.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Peripheral/src/ch32v20x_can.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Peripheral/src/ch32v20x_crc.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Peripheral/src/ch32v20x_dbgmcu.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Peripheral/src/ch32v20x_dma.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Peripheral/src/ch32v20x_exti.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Peripheral/src/ch32v20x_flash.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Peripheral/src/ch32v20x_gpio.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Peripheral/src/ch32v20x_i2c.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Peripheral/src/ch32v20x_iwdg.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Peripheral/src/ch32v20x_misc.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Peripheral/src/ch32v20x_opa.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Peripheral/src/ch32v20x_pwr.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Peripheral/src/ch32v20x_rcc.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Peripheral/src/ch32v20x_rtc.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Peripheral/src/ch32v20x_spi.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Peripheral/src/ch32v20x_tim.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Peripheral/src/ch32v20x_usart.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Peripheral/src/ch32v20x_wwdg.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/FreeRTOS/croutine.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/FreeRTOS/event_groups.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/FreeRTOS/list.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/FreeRTOS/queue.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/FreeRTOS/stream_buffer.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/FreeRTOS/tasks.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/FreeRTOS/portable/GCC/RISC-V/port.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/FreeRTOS/portable/GCC/RISC-V/portASM.S"
    "${CMAKE_CURRENT_SOURCE_DIR}/FreeRTOS/portable/MemMang/heap_4.c"
)

# RV32IMAC for CH32V203. The upstream MounRiver project also carried the WCH
# vendor extension (`rv32imacxw`); the xPack toolchain in this submodule does
# not implement it and this firmware does not need it, so it is dropped.
set(MARCH "rv32imac_zicsr_zifencei" CACHE STRING "RISC-V ISA string")
set(MABI  "ilp32"    CACHE STRING "RISC-V ABI")

set(COMMON_FLAGS " -march=${MARCH} -mabi=${MABI} -msmall-data-limit=8 -msave-restore -fmax-errors=20 -Os -fmessage-length=0 -fsigned-char -ffunction-sections -fdata-sections -fno-common -Wunused -flto -g")

set(CMAKE_C_FLAGS   "${COMMON_FLAGS} -std=gnu99")
set(CMAKE_CXX_FLAGS "${COMMON_FLAGS} -std=gnu++11 -fabi-version=0")
set(CMAKE_ASM_FLAGS "${COMMON_FLAGS} -x assembler-with-cpp")

# 正式固件默认关闭台架 ASCII 命令台与联调 trace（省 RAM 且保证 USART2 只出现 JSON）。
option(AXK_POWER_BENCH_CONSOLE "启用台架 ASCII 命令台（会与 DDCP 共用 USART2）" OFF)
option(AXK_POWER_DEBUG_TRACE "启用 USART1 的最近一收一发 32 B trace" OFF)
option(AXK_POWER_BENCH_CALIBRATION "启用仅本测试板有效的四点台架校准系数（通用发布必须OFF）" OFF)

add_executable("${TARGET_ARTIFACT}" ${SRC_FILES})
# DDCP v1.6.1+ 分页栈scratch上限：Power最多每页3条，避免在任务栈上放完整 tools[8](784 B)；
# 剩余行宽不足时插件仍会自动减到2/1条，不改变公开API或线格式。
target_compile_definitions("${TARGET_ARTIFACT}" PRIVATE AXK_DDCP_PLUGIN_PAGE_MAX=3U)
# DDCP v1.6.3新增manifest/get通用构造/解析，实测其代码+8字段静态manifest需更多Flash；
# Power 32KB当前仅余约2.4KB，关闭manifest应答（未知方法-32601，设备按generic），保留tools/元数据/NC能力。
target_compile_definitions("${TARGET_ARTIFACT}" PRIVATE AXK_DDCP_PLUGIN_ENABLE_MANIFEST=0U)
# 采样批大小/去极值个数（默认在 User/axk_power_adc.h；这里仅允许对比实测时覆盖）
set(AXK_ADC_SAMPLES "" CACHE STRING "每路ADC批量采样次数（空=头文件默认）")
set(AXK_ADC_TRIM_DROP "" CACHE STRING "每端去极值个数0/2（空=头文件默认）")
set(AXK_POWER_BOOT_ON_MASK "0" CACHE STRING "上电校准完成后自动导通的通道掩码 bit0~5；0=全关(默认/正式)，63=六路全开(独立校准台)")
if(NOT AXK_ADC_SAMPLES STREQUAL "")
    target_compile_definitions("${TARGET_ARTIFACT}" PRIVATE AXK_ADC_OVERSAMPLE_CNT=${AXK_ADC_SAMPLES}U)
endif()
if(NOT AXK_ADC_TRIM_DROP STREQUAL "")
    target_compile_definitions("${TARGET_ARTIFACT}" PRIVATE AXK_ADC_TRIM_DROP_CNT=${AXK_ADC_TRIM_DROP}U)
endif()
target_compile_definitions("${TARGET_ARTIFACT}" PRIVATE AXK_POWER_BOOT_ON_MASK=${AXK_POWER_BOOT_ON_MASK}U)

if(AXK_POWER_BENCH_CONSOLE)
    target_compile_definitions("${TARGET_ARTIFACT}" PRIVATE AXK_CONSOLE_ENABLE=1U)
    message(STATUS "AXK: bench console ENABLED on USART2 (not a release configuration)")
endif()
if(AXK_POWER_DEBUG_TRACE)
    target_compile_definitions("${TARGET_ARTIFACT}" PRIVATE AXK_DEBUG_TRACE=1U)
    message(STATUS "AXK: debug trace ENABLED in USART1 log")
endif()
if(AXK_POWER_BENCH_CALIBRATION)
    target_compile_definitions("${TARGET_ARTIFACT}" PRIVATE AXK_POWER_BENCH_CALIBRATION=1U)
    message(STATUS "AXK: per-board BENCH calibration coefficients ENABLED (not generic release)")
endif()

target_include_directories("${TARGET_ARTIFACT}" PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/Debug"
    "${CMAKE_CURRENT_SOURCE_DIR}/Core"
    "${CMAKE_CURRENT_SOURCE_DIR}/User"
    "${CMAKE_CURRENT_SOURCE_DIR}/Peripheral/inc"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ddcp/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ddcp/config"
    "${CMAKE_CURRENT_SOURCE_DIR}/FreeRTOS"
    "${CMAKE_CURRENT_SOURCE_DIR}/FreeRTOS/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/FreeRTOS/portable"
    "${CMAKE_CURRENT_SOURCE_DIR}/FreeRTOS/portable/Common"
    "${CMAKE_CURRENT_SOURCE_DIR}/FreeRTOS/portable/GCC/RISC-V"
    "${CMAKE_CURRENT_SOURCE_DIR}/FreeRTOS/portable/GCC/RISC-V/chip_specific_extensions/RV32I_PFIC_no_extensions"
    "${CMAKE_CURRENT_SOURCE_DIR}/FreeRTOS/portable/MemMang"
)

set_target_properties("${TARGET_ARTIFACT}" PROPERTIES LINK_FLAGS
    " -march=${MARCH} -mabi=${MABI} -msmall-data-limit=8 -msave-restore -fmax-errors=20 -Os -fsigned-char -ffunction-sections -fdata-sections -fno-common -Wunused -flto -g -T ${CMAKE_CURRENT_SOURCE_DIR}/Ld/Link.ld -nostartfiles -Xlinker --gc-sections -Wl,-Map,${PROJECT_NAME}.map --specs=nano.specs --specs=nosys.specs")

target_link_libraries("${TARGET_ARTIFACT}" )

add_custom_command(TARGET "${TARGET_ARTIFACT}" POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} ARGS -O ihex   "${TARGET_ARTIFACT}" "${PROJECT_NAME}.hex"
    COMMAND ${CMAKE_OBJCOPY} ARGS -O binary "${TARGET_ARTIFACT}" "${PROJECT_NAME}.bin"
    COMMAND sh -c "${CMAKE_OBJDUMP} --all-headers --demangle --disassemble ${TARGET_ARTIFACT} > ${PROJECT_NAME}.lst"
    COMMAND ${CMAKE_SIZE} ARGS --format=berkeley "${TARGET_ARTIFACT}"
    BYPRODUCTS "${PROJECT_NAME}.hex" "${PROJECT_NAME}.bin" "${PROJECT_NAME}.lst"
    VERBATIM
)

# ---------------------------------------------------------------------------
# 烧录 / 调试（WCH-LinkE + WCH 定制版 OpenOCD）
# ---------------------------------------------------------------------------
find_program(OPENOCD_BIN openocd)
if(OPENOCD_BIN)
    add_custom_target(flash
        COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tools/flash.sh" "$<TARGET_FILE:${TARGET_ARTIFACT}>"
        DEPENDS "${TARGET_ARTIFACT}"
        USES_TERMINAL
        COMMENT "Flash ${PROJECT_NAME} via WCH-LinkE")

    add_custom_target(gdbserver
        COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tools/gdbserver.sh"
        DEPENDS "${TARGET_ARTIFACT}"
        USES_TERMINAL
        COMMENT "OpenOCD GDB server on :3333")
else()
    message(STATUS "openocd not found: 'flash' / 'gdbserver' targets disabled")
endif()
