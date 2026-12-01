#!/usr/bin/env bash
#
# 构建 STM32C5 工程。
#
# 系统 PATH 里的 cmake 是 3.28.1，而 ST 生成的工程要求 3.30 以上，
# 直接跑 cmake --preset 会失败。这里优先使用 CLion 自带的 cmake，
# 并把 STM32CubeCLT 的交叉工具链加进 PATH（toolchain 文件按名字查找
# arm-none-eabi-gcc，依赖 PATH）。
#
# 用法：
#   ./build_c5.sh            # 只构建
#   ./build_c5.sh --flash    # 构建并烧录
set -euo pipefail

cd "$(dirname "$0")"

TOOLCHAIN_BIN=/opt/ST/STM32CubeCLT_1.21.0/GNU-tools-for-STM32/bin
export PATH="${TOOLCHAIN_BIN}:${PATH}"

ELF=build/debug_GCC_STM32C542CCU6/stm32c5_nekolab.elf

# 挑选版本 >= 3.30 的 cmake，CLion 自带的优先
pick_cmake() {
  local candidates=() c ver
  while IFS= read -r c; do
    [[ -n "${c}" ]] && candidates+=("${c}")
  done < <(ls -d /Applications/CLion.app/Contents/bin/cmake/mac/*/bin/cmake 2>/dev/null | sort -Vr)
  if command -v cmake >/dev/null 2>&1; then
    candidates+=("$(command -v cmake)")
  fi
  for c in "${candidates[@]}"; do
    ver="$("$c" --version | head -1 | awk '{print $3}')"
    if [[ "$(printf '%s\n3.30\n' "${ver}" | sort -V | head -1)" == "3.30" ]]; then
      echo "${c}"
      return 0
    fi
  done
  return 1
}

if ! command -v arm-none-eabi-gcc >/dev/null 2>&1; then
  echo "找不到 arm-none-eabi-gcc，检查 ${TOOLCHAIN_BIN}" >&2
  exit 1
fi

CM="$(pick_cmake)" || {
  echo "找不到 3.30 以上的 cmake。可 brew install cmake，或确认 CLion 已安装。" >&2
  exit 1
}
echo "cmake: ${CM} ($("$CM" --version | head -1))"

# 新增源文件后必须重新 configure，否则新文件不会进构建
"$CM" --preset debug_GCC_STM32C542CCU6
"$CM" --build --preset debug_GCC_STM32C542CCU6

symbols="$(arm-none-eabi-nm "${ELF}")"
if [[ "${symbols}" != *" T ui_init"* || "${symbols}" != *" T USART2_IRQHandler"* ]]; then
  echo "Expected Astra UI and USART2 interrupt symbols are missing from the build." >&2
  exit 1
fi
echo "构建完成：$(stat -f '%Sm' "${ELF}")"

if [[ "${1:-}" == "--flash" ]]; then
  ./flash_c5.sh
fi
