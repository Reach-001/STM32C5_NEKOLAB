# file-format: 1.0.0
cmake_minimum_required(VERSION 3.30)

set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)
set(CMAKE_C_COMPILER_FORCED TRUE)
set(CMAKE_CXX_COMPILER_FORCED TRUE)

include(cmake/target.cmake)
include(cmake/${TOOLCHAIN_FILE})

project(stm32c5_nekolab)
add_executable(stm32c5_nekolab)
set_property(TARGET stm32c5_nekolab APPEND PROPERTY LINK_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/user_modifiable/Device/STM32C542CCU6/stm32c542xc_flash.ld")
include(cmake/files.cmake)
include(cmake/flags.cmake)
include(cmake/components.cmake)

target_sources(${CMAKE_PROJECT_NAME} PRIVATE
  tft_test.c
  tft_test.h
)

include(cmake/astra-sources.cmake)

target_sources(${PROJECT_NAME} PRIVATE
  app/console.c app/device.c app/ext_flash.c app/ext_font.c app/identity.c app/scheduler.c app/settings.c app/uart_debug.c app/ui.c app/ui_fonts.c
  third_party/embedded_cli/embedded_cli.c
  ${ASTRA_SOURCES}
)
target_include_directories(${PROJECT_NAME} PRIVATE app)
target_include_directories(${PROJECT_NAME} SYSTEM PRIVATE
  third_party/astra_lite third_party/u8g2 third_party/embedded_cli
)
set_source_files_properties(${ASTRA_SOURCES} app/ui.c PROPERTIES COMPILE_OPTIONS "-O2")
set_source_files_properties(app/console.c app/identity.c PROPERTIES COMPILE_OPTIONS "-Os")

execute_process(
  COMMAND git rev-parse --short HEAD
  WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
  OUTPUT_VARIABLE NEKOLAB_GIT_HASH_RAW
  OUTPUT_STRIP_TRAILING_WHITESPACE
  ERROR_QUIET
)
if(NOT NEKOLAB_GIT_HASH_RAW)
  set(NEKOLAB_GIT_HASH_RAW "dev")
endif()

target_include_directories(${CMAKE_PROJECT_NAME} PUBLIC
  # Add additional include directories here
)

target_compile_definitions(${CMAKE_PROJECT_NAME} PUBLIC
  NEKOLAB_FW_VERSION="v1.0.0"
  NEKOLAB_GIT_HASH="${NEKOLAB_GIT_HASH_RAW}"
)

target_compile_options(${CMAKE_PROJECT_NAME} PUBLIC
  # Add additional compiler flags here
)

target_link_options(${CMAKE_PROJECT_NAME} PUBLIC
  # Add additional linker flags here
)

target_link_directories(${CMAKE_PROJECT_NAME} PUBLIC
  # Add additional linker search directories here
)

target_link_libraries(${CMAKE_PROJECT_NAME} PUBLIC
  # Add additional linker libraries here
)
