#!/usr/bin/env python3
"""
STM32C5 NEKOLAB Factory SN Provisioning & Hardware OTP Lock Tool.

Reads the board's factory 96-bit STM32C542 silicon UID + 64-bit SPI Flash UID,
allocates the next globally unique sequential SN from a local CSV ledger, burns
the 64-byte CRC32 + UID-bound identity record into STM32C542 Hardware OTP Block 0
(0x08FFE000), permanently locks Block 0 via Option Byte OTPBLR, verifies readback,
and appends the immutable record to factory_ledger.csv.

Examples:
  # Safe inspection (read UID / SN / OTP lock status, never writes OTP):
  python3 scripts/provision_sn.py --port /dev/cu.usbmodemb7024c583 --inspect

  # Dry-run (shows the exact SN & command that WOULD be burned):
  python3 scripts/provision_sn.py --port /dev/cu.usbmodemb7024c583 --batch FOUNDERS --hw v1.0 --dry-run

  # Real irreversible factory burn + hardware OTP Block 0 lock:
  python3 scripts/provision_sn.py --port /dev/cu.usbmodemb7024c583 --batch FOUNDERS --hw v1.0 --commit
"""

import argparse
import csv
import datetime
import os
import sys
import time

try:
    import serial
except ImportError:
    print("Missing pyserial. Install with: pip3 install pyserial", file=sys.stderr)
    sys.exit(2)


LEDGER_FIELDS = [
    "sn",
    "mcu_uid",
    "uid_token",
    "flash_uid",
    "hw_rev",
    "batch",
    "mfg_date",
    "fw",
    "provisioned_at",
]


def send_cmd(ser, cmd: str, wait_s: float = 0.6) -> list[str]:
    ser.write((cmd + "\r\n").encode("ascii"))
    ser.flush()
    deadline = time.monotonic() + wait_s
    buf = bytearray()
    while time.monotonic() < deadline:
        chunk = ser.read(256)
        if chunk:
            buf.extend(chunk)
            if b"neko> " in buf and len(buf) > len(cmd) + 6:
                time.sleep(0.05)
                buf.extend(ser.read(256))
                break
        else:
            time.sleep(0.02)
    text = buf.decode("utf-8", errors="replace")
    return [line.strip() for line in text.replace("\r", "\n").splitlines() if line.strip()]


def query_identity(ser) -> dict[str, str]:
    send_cmd(ser, "", wait_s=0.15)
    lines = send_cmd(ser, "id", wait_s=0.8)
    kv: dict[str, str] = {}
    for line in lines:
        if "=" in line:
            k, v = line.split("=", 1)
            k = k.strip()
            if k.isupper() and all(c.isalnum() or c == "_" for c in k):
                kv[k] = v.strip()
    return kv


def load_ledger(path: str) -> list[dict[str, str]]:
    if not os.path.exists(path):
        return []
    with open(path, "r", newline="", encoding="utf-8") as f:
        return list(csv.DictReader(f))


def append_ledger(path: str, row: dict[str, str]) -> None:
    exists = os.path.exists(path)
    parent = os.path.dirname(os.path.abspath(path))
    if parent:
        os.makedirs(parent, exist_ok=True)
    with open(path, "a", newline="", encoding="utf-8") as f:
        writer = csv.DictWriter(f, fieldnames=LEDGER_FIELDS)
        if not exists:
            writer.writeheader()
        writer.writerow(row)


def next_serial(rows: list[dict[str, str]], prefix: str, yymm: str) -> str:
    tag = f"{prefix}-{yymm}-"
    max_seq = 0
    for r in rows:
        sn = r.get("sn", "")
        if sn.startswith(tag):
            tail = sn[len(tag):]
            if tail.isdigit():
                max_seq = max(max_seq, int(tail))
    return f"{tag}{max_seq + 1:04d}"


def main() -> int:
    ap = argparse.ArgumentParser(description="STM32C5 NEKOLAB Hardware OTP SN Provisioner")
    ap.add_argument("--port", required=True, help="Serial port (e.g. /dev/cu.usbmodemb7024c583)")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--prefix", default="NKL", help="SN prefix (default: NKL)")
    ap.add_argument("--sn", default=None, help="Explicit SN override (default: auto-increment from ledger)")
    ap.add_argument("--hw", default="v1.0", help="Hardware revision (default: v1.0)")
    ap.add_argument("--batch", default="FOUNDERS", help="Production/crowdfunding batch (default: FOUNDERS)")
    ap.add_argument("--date", default=datetime.date.today().strftime("%Y%m%d"), help="YYYYMMDD")
    ap.add_argument("--ledger", default="factory_ledger.csv", help="Traceability CSV ledger path")
    ap.add_argument("--inspect", action="store_true", help="Read board identity only (safe, no write)")
    ap.add_argument("--dry-run", action="store_true", help="Show planned SN & burn command without writing OTP")
    ap.add_argument("--commit", action="store_true", help="IRREVERSIBLY burn & hardware-lock OTP Block 0")
    args = ap.parse_args()

    if not (args.inspect or args.dry_run or args.commit):
        print("Specify one of --inspect, --dry-run, or --commit.", file=sys.stderr)
        return 2

    with serial.Serial(args.port, args.baud, timeout=0.05) as ser:
        time.sleep(0.15)
        info = query_identity(ser)
        if "MCU_UID" not in info or "UID_TOKEN" not in info:
            print("ERROR: Failed to query STM32C5 NEKOLAB identity via 'id'.", file=sys.stderr)
            return 1

        print("=== Board Identity ===")
        for k in ("PRODUCT", "FW", "SN", "STATE", "OTP_LOCK", "HW_REV", "BATCH", "MFG_DATE", "MCU_UID", "UID_TOKEN", "FLASH_UID"):
            if k in info:
                print(f"  {k:10s}: {info[k]}")

        if args.inspect:
            return 0

        if info.get("OTP_LOCK") == "LOCKED" or info.get("STATE") == "PROVISIONED":
            print(f"\nBoard is ALREADY provisioned & locked as SN={info.get('SN')}. Refusing to modify.")
            return 0

        rows = load_ledger(args.ledger)
        for r in rows:
            if r.get("mcu_uid") == info["MCU_UID"]:
                print(f"\nERROR: MCU_UID {info['MCU_UID']} already exists in {args.ledger} as SN={r['sn']}!", file=sys.stderr)
                return 1

        yymm = args.date[2:6]
        target_sn = args.sn if args.sn else next_serial(rows, args.prefix, yymm)
        for r in rows:
            if r.get("sn") == target_sn:
                print(f"\nERROR: Duplicate SN {target_sn} already exists in {args.ledger}!", file=sys.stderr)
                return 1

        burn_cmd = f"id burn {target_sn} {args.hw} {args.batch} {args.date} {info['UID_TOKEN']}"
        print("\n=== Provisioning Plan ===")
        print(f"  SN       : {target_sn}")
        print(f"  HW_REV   : {args.hw}")
        print(f"  BATCH    : {args.batch}")
        print(f"  MFG_DATE : {args.date}")
        print(f"  COMMAND  : {burn_cmd}")

        if args.dry_run and not args.commit:
            print("\n[DRY-RUN] No OTP bytes written. Re-run with --commit to permanently burn & lock.")
            return 0

        print("\nBurning STM32C542 Hardware OTP Block 0 + locking OTPBLR...")
        resp = send_cmd(ser, burn_cmd, wait_s=1.5)
        for line in resp:
            print(" ", line)

        if not any(line.startswith("BURN_OK=") for line in resp):
            print("ERROR: OTP burn failed!", file=sys.stderr)
            return 1

        verify = query_identity(ser)
        if verify.get("SN") != target_sn or verify.get("STATE") != "PROVISIONED" or verify.get("OTP_LOCK") != "LOCKED":
            print(f"ERROR: Post-burn verification failed: {verify}", file=sys.stderr)
            return 1

        append_ledger(args.ledger, {
            "sn": verify["SN"],
            "mcu_uid": verify["MCU_UID"],
            "uid_token": verify["UID_TOKEN"],
            "flash_uid": verify.get("FLASH_UID", ""),
            "hw_rev": verify["HW_REV"],
            "batch": verify["BATCH"],
            "mfg_date": verify["MFG_DATE"],
            "fw": verify.get("FW", ""),
            "provisioned_at": datetime.datetime.now().isoformat(timespec="seconds"),
        })
        print(f"\nSUCCESS: {target_sn} permanently locked in silicon OTP & recorded in {args.ledger}!")
        return 0


if __name__ == "__main__":
    sys.exit(main())
