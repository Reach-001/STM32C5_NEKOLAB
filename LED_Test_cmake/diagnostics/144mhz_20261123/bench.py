"""实机时钟对照测试；仅改写应用 Flash，不修改选项字节。"""
from pathlib import Path
import argparse
import json
import re
import shutil
import socket
import time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


class Probe:
    def __init__(self):
        self.sock = socket.create_connection(('127.0.0.1', 6666), timeout=90)
        self.events = []

    def command(self, command):
        self.sock.sendall(command.encode() + b'\x1a')
        data = b''
        while not data.endswith(b'\x1a'):
            chunk = self.sock.recv(65536)
            if not chunk:
                raise RuntimeError('OpenOCD disconnected')
            data += chunk
        response = data[:-1].decode(errors='replace')
        self.events.append({'time': time.time(), 'command': command, 'response': response})
        return response

    def memory(self, address, count):
        result = self.command(f'read_memory {address:#x} 32 {count}')
        return [int(x, 0) for x in result.split()]

    def snapshot(self, diag_address=None):
        self.command('halt')
        regs = {}
        for name in ('pc', 'xpsr', 'msp', 'psp', 'lr'):
            response = self.command(f'reg {name}')
            match = re.search(r'0x([0-9a-fA-F]+)', response)
            regs[name] = int(match[1], 16) if match else response
        result = {'registers': regs, 'fault': self.memory(0xe000ed28, 6),
                  'rcc': self.memory(0x44020c00, 12),
                  'flash_acr': self.memory(0x40022000, 1)[0],
                  'icache': self.memory(0x40030400, 8),
                  'gpio_c_odr': self.memory(0x42020814, 1)[0]}
        for key in ('msp', 'psp'):
            addr = regs[key]
            if isinstance(addr, int) and 0x20000000 <= addr <= 0x2000ffc0:
                result[key + '_words'] = self.memory(addr, 16)
        if diag_address:
            result['diag'] = self.memory(diag_address, 24)
        return result


def run_case(name, elf, duration=3, repeats=1, checkpoints=None, diag_address=None):
    case = HERE / name
    case.mkdir(exist_ok=True)
    elf = Path(elf).resolve()
    target = case / 'firmware.elf'
    if elf != target:
        shutil.copy2(elf, target)
    probe = Probe()
    output = {'name': name, 'elf': str(target), 'duration': duration, 'runs': []}
    try:
        probe.command(f'log_output {{{HERE}/openocd.log}}')
        response = probe.command(
            f'set bench_status [catch {{program {{{target}}} verify}} bench_message]; '
            'list $bench_status $bench_message')
        if not response.startswith('0 '):
            raise RuntimeError(response)
        for iteration in range(repeats):
            probe.command('reset run')
            start = time.monotonic()
            samples = []
            for at in checkpoints or [duration]:
                time.sleep(max(0, start + at - time.monotonic()))
                snap = probe.snapshot(diag_address)
                snap['elapsed'] = time.monotonic() - start
                samples.append(snap)
                regs = snap['registers']
                show = lambda value: hex(value) if isinstance(value, int) else str(value)
                print(name, iteration + 1, 'at', round(snap['elapsed'], 2),
                      'pc', show(regs['pc']), 'xpsr', show(regs['xpsr']),
                      'CFSR', hex(snap['fault'][0]), 'HFSR', hex(snap['fault'][1]),
                      'ACR', hex(snap['flash_acr']),
                      'diag', snap.get('diag', [])[:6], flush=True)
                probe.command('resume')
            output['runs'].append(samples)
            (case / 'result.json').write_text(json.dumps(output, indent=2))
    finally:
        (case / 'openocd_commands.json').write_text(json.dumps(probe.events, indent=2))
        probe.sock.close()
    return output


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('name')
    parser.add_argument('elf')
    parser.add_argument('--duration', type=float, default=3)
    parser.add_argument('--repeats', type=int, default=1)
    parser.add_argument('--checkpoints', type=float, nargs='+')
    parser.add_argument('--diag-address', type=lambda v: int(v, 0))
    args = parser.parse_args()
    run_case(args.name, args.elf, args.duration, args.repeats,
             args.checkpoints, args.diag_address)
