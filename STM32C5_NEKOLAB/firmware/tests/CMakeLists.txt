cmake_minimum_required(VERSION 3.20)
project(C5UiTests LANGUAGES C)

set(FIRMWARE "${CMAKE_CURRENT_LIST_DIR}/..")
include("${FIRMWARE}/cmake/astra-sources.cmake")
list(TRANSFORM ASTRA_SOURCES PREPEND "${FIRMWARE}/")

enable_testing()
add_executable(ui_navigation_test
  ui_navigation_test.c
  "${FIRMWARE}/app/identity.c"
  "${FIRMWARE}/app/ui_fonts.c"
  ${ASTRA_SOURCES}
)
target_compile_definitions(ui_navigation_test PRIVATE HOST_IDENTITY_TEST)
target_compile_features(ui_navigation_test PRIVATE c_std_11)
target_include_directories(ui_navigation_test PRIVATE
  host "${FIRMWARE}" "${FIRMWARE}/app"
  "${FIRMWARE}/third_party/astra_lite" "${FIRMWARE}/third_party/u8g2"
)
target_compile_options(ui_navigation_test PRIVATE -Wall -Wextra -UNDEBUG -ffunction-sections -fdata-sections)
if(APPLE)
  target_link_options(ui_navigation_test PRIVATE -Wl,-dead_strip)
else()
  target_link_options(ui_navigation_test PRIVATE -Wl,--gc-sections)
endif()
if(NOT APPLE)
  target_link_libraries(ui_navigation_test PRIVATE m)
endif()
add_test(NAME ui_navigation COMMAND ui_navigation_test)
