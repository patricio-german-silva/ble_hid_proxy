"""Crea dispositivos uinput (mouse y gamepad) basados en el Report Map parseado."""

import evdev
from evdev import UInput, AbsInfo, ecodes

from hid_report_parser import (
    ReportDescriptor, UP_BUTTON, UP_GENERIC_DESKTOP,
    USAGE_X, USAGE_Y, USAGE_Z, USAGE_RX, USAGE_RY, USAGE_RZ,
    USAGE_WHEEL, USAGE_HAT,
)


def extract_signed(data, bit_offset, bit_size):
    """Extraer un valor con signo de un stream de bits."""
    byte_offset = bit_offset // 8
    bit_shift = bit_offset % 8

    # Leer suficientes bytes
    num_bytes = (bit_shift + bit_size + 7) // 8
    raw = 0
    for i in range(num_bytes):
        if byte_offset + i < len(data):
            raw |= data[byte_offset + i] << (8 * i)

    raw >>= bit_shift
    mask = (1 << bit_size) - 1
    value = raw & mask

    # Sign extend
    if bit_size > 1 and (value & (1 << (bit_size - 1))):
        value -= (1 << bit_size)

    return value


def extract_unsigned(data, bit_offset, bit_size):
    """Extraer un valor sin signo de un stream de bits."""
    byte_offset = bit_offset // 8
    bit_shift = bit_offset % 8

    num_bytes = (bit_shift + bit_size + 7) // 8
    raw = 0
    for i in range(num_bytes):
        if byte_offset + i < len(data):
            raw |= data[byte_offset + i] << (8 * i)

    raw >>= bit_shift
    mask = (1 << bit_size) - 1
    return raw & mask


class VirtualMouse:
    """Mouse virtual via uinput."""

    def __init__(self, report_desc):
        self.report_desc = report_desc
        cap = {
            ecodes.EV_REL: [
                ecodes.REL_X, ecodes.REL_Y, ecodes.REL_WHEEL,
            ],
            ecodes.EV_KEY: [
                ecodes.BTN_LEFT, ecodes.BTN_RIGHT, ecodes.BTN_MIDDLE,
                ecodes.BTN_SIDE, ecodes.BTN_EXTRA,
            ],
        }
        self.ui = UInput(cap, name="BLE HID Proxy Mouse")
        print(f"[mouse] uinput device created: {self.ui.device.path}")

    def process(self, data):
        """Procesar un reporte crudo de mouse."""
        bit_offset = 0
        for field in self.report_desc.fields:
            if field.is_constant:
                bit_offset += field.total_bits
                continue

            if field.usage_page == UP_BUTTON:
                btn_map = [
                    ecodes.BTN_LEFT, ecodes.BTN_RIGHT, ecodes.BTN_MIDDLE,
                    ecodes.BTN_SIDE, ecodes.BTN_EXTRA,
                ]
                for i in range(field.report_count):
                    val = extract_unsigned(data, bit_offset, field.report_size)
                    if i < len(btn_map):
                        self.ui.write(ecodes.EV_KEY, btn_map[i], val)
                    bit_offset += field.report_size

            elif field.usage_page == UP_GENERIC_DESKTOP:
                for i in range(field.report_count):
                    usage = field.usages[i] if i < len(field.usages) else 0
                    val = extract_signed(data, bit_offset, field.report_size)

                    rel_map = {
                        USAGE_X: ecodes.REL_X,
                        USAGE_Y: ecodes.REL_Y,
                        USAGE_WHEEL: ecodes.REL_WHEEL,
                    }
                    if usage in rel_map:
                        self.ui.write(ecodes.EV_REL, rel_map[usage], val)

                    bit_offset += field.report_size
            else:
                bit_offset += field.total_bits

        self.ui.syn()

    def close(self):
        self.ui.close()


class VirtualGamepad:
    """Gamepad virtual via uinput."""

    def __init__(self, report_desc):
        self.report_desc = report_desc

        # Mapear usages a ejes absolutos
        self.axis_map = {}
        self.btn_count = 0
        abs_caps = []
        btn_caps = []

        axis_codes = {
            USAGE_X:  ecodes.ABS_X,
            USAGE_Y:  ecodes.ABS_Y,
            USAGE_Z:  ecodes.ABS_Z,
            USAGE_RX: ecodes.ABS_RX,
            USAGE_RY: ecodes.ABS_RY,
            USAGE_RZ: ecodes.ABS_RZ,
            USAGE_HAT: ecodes.ABS_HAT0X,
        }

        for field in report_desc.fields:
            if field.is_constant:
                continue
            if field.usage_page == UP_BUTTON:
                self.btn_count = field.report_count
                for i in range(min(field.report_count, 16)):
                    btn_caps.append(ecodes.BTN_GAMEPAD + i)
            elif field.usage_page == UP_GENERIC_DESKTOP:
                for i, usage in enumerate(field.usages):
                    if usage in axis_codes:
                        code = axis_codes[usage]
                        if usage == USAGE_HAT:
                            # Hat switch: generar ABS_HAT0X y ABS_HAT0Y
                            abs_caps.append((ecodes.ABS_HAT0X,
                                             AbsInfo(0, -1, 1, 0, 0, 0)))
                            abs_caps.append((ecodes.ABS_HAT0Y,
                                             AbsInfo(0, -1, 1, 0, 0, 0)))
                        else:
                            abs_caps.append((code,
                                             AbsInfo(0, field.logical_min,
                                                     field.logical_max,
                                                     0, 0, 0)))
                        self.axis_map[usage] = code

        if not btn_caps:
            btn_caps = [ecodes.BTN_GAMEPAD + i for i in range(4)]

        cap = {}
        if abs_caps:
            cap[ecodes.EV_ABS] = abs_caps
        if btn_caps:
            cap[ecodes.EV_KEY] = btn_caps

        self.ui = UInput(cap, name="BLE HID Proxy Gamepad")
        print(f"[gamepad] uinput device created: {self.ui.device.path}")

    # Hat switch (4 bits) → (x, y)
    HAT_MAP = {
        0: (0, -1),   # N
        1: (1, -1),   # NE
        2: (1, 0),    # E
        3: (1, 1),    # SE
        4: (0, 1),    # S
        5: (-1, 1),   # SW
        6: (-1, 0),   # W
        7: (-1, -1),  # NW
    }

    def process(self, data):
        """Procesar un reporte crudo de gamepad."""
        bit_offset = 0
        for field in self.report_desc.fields:
            if field.is_constant:
                bit_offset += field.total_bits
                continue

            if field.usage_page == UP_BUTTON:
                for i in range(field.report_count):
                    val = extract_unsigned(data, bit_offset, field.report_size)
                    if i < 16:
                        self.ui.write(ecodes.EV_KEY,
                                      ecodes.BTN_GAMEPAD + i, val)
                    bit_offset += field.report_size

            elif field.usage_page == UP_GENERIC_DESKTOP:
                for i in range(field.report_count):
                    usage = field.usages[i] if i < len(field.usages) else 0
                    val = extract_signed(data, bit_offset, field.report_size)

                    if usage == USAGE_HAT:
                        val_u = extract_unsigned(data, bit_offset,
                                                 field.report_size)
                        hx, hy = self.HAT_MAP.get(val_u, (0, 0))
                        self.ui.write(ecodes.EV_ABS, ecodes.ABS_HAT0X, hx)
                        self.ui.write(ecodes.EV_ABS, ecodes.ABS_HAT0Y, hy)
                    elif usage in self.axis_map:
                        self.ui.write(ecodes.EV_ABS,
                                      self.axis_map[usage], val)

                    bit_offset += field.report_size
            else:
                bit_offset += field.total_bits

        self.ui.syn()

    def close(self):
        self.ui.close()


def create_device(report_desc):
    """Factory: crea el dispositivo virtual apropiado según el tipo."""
    if report_desc.device_type == "mouse":
        return VirtualMouse(report_desc)
    elif report_desc.device_type in ("gamepad", "joystick"):
        return VirtualGamepad(report_desc)
    else:
        print(f"[warn] unknown device type '{report_desc.device_type}' "
              f"for report {report_desc.report_id}, treating as gamepad")
        return VirtualGamepad(report_desc)
