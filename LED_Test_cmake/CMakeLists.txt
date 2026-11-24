# file-format: 1.0.0
cmake_minimum_required(VERSION 3.30)

set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)
set(CMAKE_C_COMPILER_FORCED TRUE)
set(CMAKE_CXX_COMPILER_FORCED TRUE)

include(cmake/target.cmake)
include(cmake/${TOOLCHAIN_FILE})

project(LED_Test)
add_executable(LED_Test)
set_property(TARGET LED_Test APPEND PROPERTY LINK_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/user_modifiable/Device/STM32C542CCU6/stm32c542xc_flash.ld")
include(cmake/files.cmake)
include(cmake/flags.cmake)
include(cmake/components.cmake)

# Stubs to be able to add compiler flag overrides, e.g. -Os
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
  tft_test.c
  tft_test.h
  tft_probe.c
  tft_probe.h
  tft_measure.c
  tft_measure.h
)

include(cmake/astra-sources.cmake)

target_sources(${PROJECT_NAME} PRIVATE
  app/console.c app/device.c app/uart_debug.c app/ui.cpp app/ui_lab.cpp app/ui_fonts.c
  third_party/embedded_cli/embedded_cli.c
  ${ASTRA_SOURCES}
)
target_include_directories(${PROJECT_NAME} PRIVATE app)
target_include_directories(${PROJECT_NAME} SYSTEM PRIVATE
  third_party/astra third_party/astra/u8g2 third_party/embedded_cli
)
target_compile_options(${PROJECT_NAME} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-std=gnu++17>)
set_source_files_properties(${ASTRA_SOURCES} app/ui_lab.cpp PROPERTIES COMPILE_OPTIONS "-Os")
set_source_files_properties(app/ui.cpp PROPERTIES COMPILE_OPTIONS "-O2")

target_include_directories(${CMAKE_PROJECT_NAME} PUBLIC
  # Add additional include directories here
)

target_compile_definitions(${CMAKE_PROJECT_NAME} PUBLIC
  # Add additional defined symbols here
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
