cmake_minimum_required(VERSION 3.20)
project(TFT114_Vendor_Test LANGUAGES C)

set(CPU_FLAGS -mcpu=cortex-m33 -mthumb -mfpu=fpv5-sp-d16 -mfloat-abi=hard)
set(LINKER_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/device/stm32c542xc_flash.ld")
add_executable(${PROJECT_NAME}
  src/main.c
  device/startup_stm32c542xx.c
  device/system_stm32c5xx.c
)
target_compile_features(${PROJECT_NAME} PRIVATE c_std_11)
target_compile_definitions(${PROJECT_NAME} PRIVATE STM32C542xx)
target_include_directories(${PROJECT_NAME} PRIVATE device cmsis/Include)
target_compile_options(${PROJECT_NAME} PRIVATE
  ${CPU_FLAGS} -O2 -g -Wall -Wextra -ffunction-sections -fdata-sections
)
target_link_options(${PROJECT_NAME} PRIVATE
  ${CPU_FLAGS} --specs=nano.specs --specs=nosys.specs
  "-T${LINKER_SCRIPT}" -Wl,--gc-sections "-Wl,-Map=${PROJECT_NAME}.map"
)
set_target_properties(${PROJECT_NAME} PROPERTIES SUFFIX ".elf" LINK_DEPENDS "${LINKER_SCRIPT}")
