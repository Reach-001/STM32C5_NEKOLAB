#!/usr/bin/env bash
set -euo pipefail

script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
elf_path="${1:-${script_dir}/build/debug_GCC_STM32C542CCU6/stm32c5_nekolab.elf}"

# STM32C5 needs OpenOCD's ST 'stldr' flash driver. Prefer the OpenOCD bundled
# with STM32CubeIDE because the Homebrew build does not provide that driver.
cubeide_openocd=()
for candidate in /Applications/STM32CubeIDE.app/Contents/Eclipse/plugins/com.st.stm32cube.ide.mcu.externaltools.openocd.*/tools/bin/openocd; do
  [[ -x "${candidate}" ]] && cubeide_openocd+=("${candidate}")
done

if [[ -n "${OPENOCD_BIN:-}" ]]; then
  openocd_bin="${OPENOCD_BIN}"
elif (( ${#cubeide_openocd[@]} > 0 )); then
  openocd_bin="${cubeide_openocd[${#cubeide_openocd[@]} - 1]}"
elif command -v openocd >/dev/null 2>&1; then
  openocd_bin="$(command -v openocd)"
else
  echo "OpenOCD with the ST 'stldr' driver was not found." >&2
  echo "Set OPENOCD_BIN to the OpenOCD executable bundled with STM32CubeIDE." >&2
  exit 1
fi

if [[ ! -f "${elf_path}" ]]; then
  echo "ELF not found: ${elf_path}" >&2
  echo "Build the project first or pass an ELF path as the first argument." >&2
  exit 1
fi

"${openocd_bin}" \
  -s "${script_dir}/openocd" \
  -f "${script_dir}/openocd.cfg" \
  -c "program {${elf_path}} verify reset exit"
