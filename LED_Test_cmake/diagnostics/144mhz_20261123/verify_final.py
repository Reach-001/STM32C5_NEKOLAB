"""验证默认 100 MHz 固件的重复启动、串口交互和持续运行。"""
import json
import threading
import time
import serial
from bench import HERE, ROOT, Probe, run_case

serial_port = serial.Serial('/dev/cu.usbmodemb7024c583', 115200, timeout=0.05)
received = []
stop = threading.Event()


def receive():
    while not stop.is_set():
        data = serial_port.read(4096)
        if data:
            received.append({'time': time.time(), 'text': data.decode(errors='replace')})


reader = threading.Thread(target=receive)
reader.start()
probe = None
result = {'resets': 20, 'soak_seconds': 180, 'commands': [], 'snapshots': []}
try:
    boots = run_case('app_100_final', ROOT / 'build/debug_GCC_STM32C542CCU6/LED_Test.elf',
                     duration=1, repeats=20)
    for number, run in enumerate(boots['runs'], 1):
        snap = run[-1]
        if (snap['fault'][0] or snap['fault'][1]
                or ((snap['rcc'][7] >> 3) & 3) != 3
                or snap['flash_acr'] != 0x113):
            raise RuntimeError(f'Boot {number} did not reach the expected clock configuration')
    probe = Probe()
    probe.command('reset run')
    time.sleep(1)
    # 顺序发命令，留出 TFT 刷屏及 ADC 转换的处理时间。
    for command, wait in [('h', 0.5), ('f', 0.5), ('a', 0.5), ('r', 0.5),
                          ('b', 0.5), ('p', 0.5), ('p', 0.5), ('t', 5)]:
        before = len(received)
        serial_port.write(command.encode())
        time.sleep(wait)
        output = ''.join(x['text'] for x in received[before:])
        result['commands'].append({'command': command, 'response': output})
        print('UART', command, repr(output), flush=True)
    start = time.monotonic()
    for checkpoint in (0, 30, 60, 90, 120, 150, 180):
        while time.monotonic() - start < checkpoint:
            serial_port.write(b'hfa')
            time.sleep(min(5, max(0, start + checkpoint - time.monotonic())))
        snap = probe.snapshot()
        snap['elapsed'] = time.monotonic() - start
        result['snapshots'].append(snap)
        probe.command('resume')
        print('SOAK', checkpoint, 'pc', hex(snap['registers']['pc']),
              'CFSR', hex(snap['fault'][0]), 'HFSR', hex(snap['fault'][1]), flush=True)
        if snap['fault'][0] or snap['fault'][1] or ((snap['rcc'][7] >> 3) & 3) != 3:
            raise RuntimeError('Soak fault or unexpected system clock')
        (HERE / 'final_validation.json').write_text(json.dumps(result, indent=2))
finally:
    stop.set()
    reader.join(timeout=1)
    serial_port.close()
    (HERE / 'final_uart.json').write_text(json.dumps(received, indent=2, ensure_ascii=False))
    (HERE / 'final_uart.log').write_text(''.join(x['text'] for x in received))
    (HERE / 'final_validation.json').write_text(json.dumps(result, indent=2, ensure_ascii=False))
    if probe:
        (HERE / 'final_openocd_commands.json').write_text(json.dumps(probe.events, indent=2))
        probe.sock.close()
