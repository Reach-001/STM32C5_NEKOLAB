from pathlib import Path
import argparse, json, subprocess
ROOT=Path(__file__).resolve().parent
p=argparse.ArgumentParser()
p.add_argument('--toolchain-bin',type=Path,default=Path(''))
a=p.parse_args()
compiler=str(a.toolchain_bin/'arm-none-eabi-gcc') if str(a.toolchain_bin)!='.' else 'arm-none-eabi-gcc'
objcopy=str(a.toolchain_bin/'arm-none-eabi-objcopy') if str(a.toolchain_bin)!='.' else 'arm-none-eabi-objcopy'
for case in sorted((ROOT/'cases').iterdir()):
 defs=json.loads((case/'defines.json').read_text())
 args=[compiler,'-mcpu=cortex-m33','-mthumb','-mfloat-abi=soft','-O0','-g3','-ffreestanding','-fno-builtin','-nostdlib','-Wall','-Wextra','-Werror','-DSTM32C542xx','-I'+str(ROOT/'include/cmsis'),'-I'+str(ROOT/'include/device'),'-T'+str(case/'minimal.ld'),'-Wl,-Map='+str(case/'rebuilt.map'),*['-D'+k+'='+str(v) for k,v in defs.items()],str(case/'minimal.c'),'-o',str(case/'rebuilt.elf')]
 subprocess.run(args,check=True)
 subprocess.run([objcopy,'-O','binary',str(case/'rebuilt.elf'),str(case/'rebuilt.bin')],check=True)
 match=(case/'firmware.bin').read_bytes()==(case/'rebuilt.bin').read_bytes()
 print(case.name,'matches recorded firmware binary:',match)
 if not match:raise SystemExit('Binary mismatch: toolchain version or source differs')
