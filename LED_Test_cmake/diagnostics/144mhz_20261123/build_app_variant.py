"""复用工程编译参数，生成独立测试固件，不覆盖工程源文件。"""
import json
from pathlib import Path
import shlex
import subprocess
from bench import HERE, ROOT

BUILD = ROOT / 'build/debug_GCC_STM32C542CCU6'
ENTRIES = json.loads((BUILD / 'compile_commands.json').read_text())


def build_app(name, sources=None, linker=None):
    case = HERE / name
    case.mkdir(exist_ok=True)
    replacements = {}
    commands = []
    baseline_sources = {
        'generated/hal/mx_system.c': (HERE / 'original/generated/hal/mx_system.c').read_text(),
        'generated/hal/mx_rcc.c': (HERE / 'app_144_corrected/mx_rcc.c').read_text(),
    }
    baseline_sources.update(sources or {})
    for suffix, source in baseline_sources.items():
        entry = next(e for e in ENTRIES if e['file'].endswith(suffix))
        copied = case / Path(entry['file']).name
        copied.write_text(source)
        obj = case / (copied.name + '.obj')
        args = shlex.split(entry['command'])
        args[args.index('-c') + 1] = str(copied)
        args[args.index('-o') + 1] = str(obj)
        commands.append(args)
        subprocess.run(args, cwd=BUILD, check=True, capture_output=True, text=True)
        replacements[str(Path(entry['output']).relative_to(BUILD))] = str(obj)
    link = shlex.split((HERE / 'original/link_command.txt').read_text())
    # Ninja 用 shell 空命令包裹链接器；这里只执行实际链接命令。
    link = link[2:-2]
    for i, arg in enumerate(link):
        if arg in replacements:
            link[i] = replacements[arg]
        elif arg.startswith('-Wl,-Map='):
            link[i] = '-Wl,-Map=' + str(case / 'firmware.map')
        elif arg.startswith('-T') and linker:
            script = case / 'firmware.ld'
            script.write_text(linker)
            link[i] = '-T' + str(script)
    link[link.index('-o') + 1] = str(case / 'firmware.elf')
    commands.append(link)
    (case / 'build_commands.json').write_text(json.dumps(commands, indent=2))
    subprocess.run(link, cwd=BUILD, check=True, capture_output=True, text=True)
    return case / 'firmware.elf'


def sram_sources():
    startup_path = 'user_modifiable/Device/STM32C542CCU6/startup_stm32c542xx.c'
    startup = (HERE / 'original' / startup_path).read_text()
    startup = startup.replace(
        '__WEAK __NO_RETURN void Reset_Handler(void)\n{',
        '''extern uint32_t __ramtext_start, __ramtext_end, __ramtext_load;
extern uint32_t __ram_vectors;

__WEAK __NO_RETURN void Reset_Handler(void)
{
  /* 升频前在默认 48 MHz 下搬迁代码；SystemInit 及运行库也在 SRAM。 */
  for (uint32_t *dst = &__ramtext_start, *src = &__ramtext_load;
       dst < &__ramtext_end;)
  {
    *dst++ = *src++;
  }
  __DSB();
  __ISB();''')
    startup = startup.replace(
        '  SystemInit();         /* CMSIS System Initialization */',
        '''  SystemInit();
  /* 向量值已指向 SRAM；同时搬迁向量表，避免异常入口访问 Flash。 */
  for (uint32_t i = 0; i < sizeof(__VECTOR_TABLE) / sizeof(__VECTOR_TABLE[0]); ++i)
  {
    (&__ram_vectors)[i] = (uint32_t)__VECTOR_TABLE[i];
  }
  SCB->VTOR = (uint32_t)&__ram_vectors;
  __DSB();
  __ISB();''')
    linker = (HERE / 'original/user_modifiable/Device/STM32C542CCU6/stm32c542xc_flash.ld').read_text()
    linker = linker.replace('  .text :\n', '''  .flash_startup :
  {
    KEEP(*(.text.Reset_Handler));
  } > ROM

  .text :
''')
    linker = linker.replace('    *(.text);', '    __ramtext_start = .;\n    *(.text);')
    linker = linker.replace('    _etext = .;\n  } > ROM', '''    _etext = .;
    __ramtext_end = .;
  } > RAM AT> ROM
  __ramtext_load = LOADADDR(.text);

  .ram_vectors (NOLOAD) :
  {
    . = ALIGN(512);
    __ram_vectors = .;
    . += SIZEOF(.vectors);
    . = ALIGN(8);
  } > RAM''')
    return {startup_path: startup}, linker


if __name__ == '__main__':
    sources, linker = sram_sources()
    sources['generated/hal/mx_rcc.c'] = (ROOT / 'generated/hal/mx_rcc.c').read_text()
    elf = build_app('app_sram_144', sources, linker)
    print(elf)
