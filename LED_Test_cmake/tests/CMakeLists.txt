cmake_minimum_required(VERSION 3.20)
project(C5UiTests LANGUAGES C CXX)

set(FIRMWARE "${CMAKE_CURRENT_LIST_DIR}/..")
include("${FIRMWARE}/cmake/astra-sources.cmake")
list(TRANSFORM ASTRA_SOURCES PREPEND "${FIRMWARE}/")

enable_testing()
add_executable(ui_navigation_test
  ui_navigation_test.cpp
  "${FIRMWARE}/app/ui_lab.cpp"
  "${FIRMWARE}/app/ui_fonts.c"
  ${ASTRA_SOURCES}
)
target_compile_features(ui_navigation_test PRIVATE cxx_std_17)
target_include_directories(ui_navigation_test PRIVATE
  host "${FIRMWARE}" "${FIRMWARE}/app"
  "${FIRMWARE}/third_party/astra" "${FIRMWARE}/third_party/astra/u8g2"
)
target_compile_options(ui_navigation_test PRIVATE -UNDEBUG -ffunction-sections -fdata-sections)
if(APPLE)
  target_link_options(ui_navigation_test PRIVATE -Wl,-dead_strip)
else()
  target_link_options(ui_navigation_test PRIVATE -Wl,--gc-sections)
endif()
add_test(NAME ui_navigation COMMAND ui_navigation_test)
