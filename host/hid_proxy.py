#!/usr/bin/env python3
"""BLE HID Proxy - Host side.

Lee reportes HID del ESP32 por serial y los inyecta como
dispositivos de entrada virtuales via uinput.

Protocolo serial (desde ESP32):
  REPORT_MAP:<len>:<hex>     → HID Report Descriptor
  RPT:<report_id>:<hex>      → Reporte HID crudo

Uso:
  sudo python3 hid_proxy.py [puerto]
  sudo python3 hid_proxy.py /dev/ttyACM0
"""

import sys
import signal
import serial

from hid_report_parser import parse_report_map, describe_reports
from uinput_device import create_device


def main():
    port = sys.argv[1] if len(sys.argv) > 1 else "/dev/ttyACM0"
    baud = 115200

    print(f"Connecting to {port} @ {baud}...")
    ser = serial.Serial(port, baud, timeout=1)

    reports = {}       # report_id → ReportDescriptor
    devices = {}       # report_id → VirtualMouse/VirtualGamepad
    report_map_hex = None

    def cleanup(*_):
        print("\nShutting down...")
        for dev in devices.values():
            dev.close()
        ser.close()
        sys.exit(0)

    signal.signal(signal.SIGINT, cleanup)
    signal.signal(signal.SIGTERM, cleanup)

    print("Waiting for data from ESP32...")
    print("(Power on the BLE controller and wait for connection)\n")

    while True:
        try:
            raw = ser.readline()
        except serial.SerialException as e:
            print(f"Serial error: {e}")
            break

        if not raw:
            continue

        try:
            line = raw.decode("utf-8", errors="replace").strip()
        except Exception:
            continue

        if not line:
            continue

        # REPORT_MAP:<len>:<hex>
        if line.startswith("REPORT_MAP:"):
            parts = line.split(":", 2)
            if len(parts) == 3:
                report_map_hex = parts[2]
                print(f"=== Report Map received ({parts[1]} bytes) ===")
                parsed = parse_report_map(report_map_hex)
                print(describe_reports(parsed))
                print()

                # Crear dispositivos virtuales para cada input report
                for rd in parsed:
                    if rd.report_type != "input":
                        continue
                    reports[rd.report_id] = rd
                    if rd.report_id not in devices:
                        try:
                            devices[rd.report_id] = create_device(rd)
                            print(f"  Report {rd.report_id} → "
                                  f"{rd.device_type} ({rd.byte_length} bytes)")
                        except Exception as e:
                            print(f"  Error creating device for report "
                                  f"{rd.report_id}: {e}")

                print(f"\n=== Ready: {len(devices)} device(s) active ===\n")

        # RPT:<report_id>:<hex>
        elif line.startswith("RPT:"):
            parts = line.split(":", 2)
            if len(parts) == 3:
                try:
                    rpt_id = int(parts[1])
                    data = bytes.fromhex(parts[2])
                except ValueError:
                    continue

                if rpt_id in devices:
                    devices[rpt_id].process(data)
                else:
                    # Dispositivo no creado aún, mostrar raw
                    print(f"RPT {rpt_id} (no device): {data.hex(' ')}")

        # Log lines del ESP32 (mostrar para debug)
        elif "HID_RPT" in line or "HID_SCAN" in line or "HID_CONN" in line:
            print(f"  [esp32] {line}")


if __name__ == "__main__":
    main()
