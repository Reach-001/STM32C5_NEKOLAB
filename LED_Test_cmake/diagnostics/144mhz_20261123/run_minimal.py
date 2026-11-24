from pathlib import Path
import json
import subprocess
import shutil
from bench import HERE, ROOT, run_case

GCC = '/opt/ST/STM32CubeCLT_1.21.0/GNU-tools-for-STM32/bin/arm-none-eabi-gcc'


def build(name, defines, optimization='-O0'):
    case = HERE / name
    case.mkdir(exist_ok=True)
    shutil.copy2(HERE / 'minimal.c', case / 'minimal.c')
    shutil.copy2(HERE / 'minimal.ld', case / 'minimal.ld')
    command = [GCC, '-mcpu=cortex-m33', '-mthumb', '-mfloat-abi=soft',
               optimization, '-g3', '-ffreestanding', '-fno-builtin', '-nostdlib',
               '-Wall', '-Wextra', '-Werror', '-DSTM32C542xx',
               '-I' + str(ROOT / 'arch/cmsis/CMSIS/Core/Include'),
               '-I' + str(ROOT / 'stm32c5xx_dfp/Include'),
               '-T' + str(case / 'minimal.ld'),
               '-Wl,-Map=' + str(case / 'firmware.map'),
               *['-D' + k + '=' + str(v) for k, v in defines.items()],
               str(case / 'minimal.c'), '-o', str(case / 'firmware.elf')]
    (case / 'build_command.json').write_text(json.dumps(command, indent=2))
    subprocess.run(command, check=True)
    return case / 'firmware.elf'


if __name__ == '__main__':
    cases = [
        ('minimal_flash_100', {'CLOCK_MHZ': 100, 'FLASH_WS': 3}, 3, 2),
        ('minimal_flash_144', {}, 3, 3),
        ('minimal_flash_144_cache', {'ICACHE_ENABLED': 1, 'PREFETCH_ENABLED': 1}, 3, 2),
        ('minimal_flash_144_ws10', {'FLASH_WS': 10}, 3, 2),
        ('minimal_flash_hsi144', {'CLOCK_SOURCE': 0}, 3, 2),
        ('minimal_flash_hse144', {'CLOCK_SOURCE': 2}, 3, 2),
        ('minimal_flash_144_div2', {'AHB_DIV2': 1}, 10, 2),
        ('minimal_sram_144', {'RUN_FROM_RAM': 1}, 30, 2),
    ]
    for name, defines, duration, repeats in cases:
        elf = build(name, defines)
        run_case(name, elf, duration, repeats,
                 [2, duration] if duration > 3 else None,
                 diag_address=0x2000e000)
