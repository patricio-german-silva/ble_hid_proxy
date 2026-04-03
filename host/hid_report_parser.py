"""Parser minimalista de HID Report Descriptors.

Extrae la estructura de cada report (id, tipo, usage_page, usages,
tamaño de campos) para saber cómo interpretar los bytes crudos.
"""

from dataclasses import dataclass, field

# Etiquetas HID principales
USAGE_PAGE      = 0x04
USAGE           = 0x08
USAGE_MIN       = 0x18
USAGE_MAX       = 0x28
LOGICAL_MIN     = 0x14
LOGICAL_MAX     = 0x24
PHYSICAL_MIN    = 0x34
PHYSICAL_MAX    = 0x44
REPORT_SIZE     = 0x74
REPORT_COUNT    = 0x94
REPORT_ID       = 0x84
INPUT           = 0x80
OUTPUT          = 0x90
FEATURE         = 0xB0
COLLECTION      = 0xA0
END_COLLECTION  = 0xC0

# Usage Pages
UP_GENERIC_DESKTOP = 0x01
UP_BUTTON          = 0x09

# Generic Desktop Usages
USAGE_MOUSE    = 0x02
USAGE_JOYSTICK = 0x04
USAGE_GAMEPAD  = 0x05
USAGE_X        = 0x30
USAGE_Y        = 0x31
USAGE_Z        = 0x32
USAGE_RX       = 0x33
USAGE_RY       = 0x34
USAGE_RZ       = 0x35
USAGE_WHEEL    = 0x38
USAGE_HAT      = 0x39


@dataclass
class ReportField:
    """Un campo dentro de un reporte HID."""
    usage_page: int = 0
    usages: list = field(default_factory=list)
    usage_min: int = 0
    usage_max: int = 0
    logical_min: int = 0
    logical_max: int = 0
    report_size: int = 0    # bits por campo
    report_count: int = 0   # número de campos
    is_constant: bool = False  # padding

    @property
    def total_bits(self):
        return self.report_size * self.report_count


@dataclass
class ReportDescriptor:
    """Descripción de un report completo."""
    report_id: int = 0
    report_type: str = "input"  # input/output/feature
    fields: list = field(default_factory=list)
    device_type: str = "unknown"  # mouse/gamepad/joystick

    @property
    def byte_length(self):
        total = sum(f.total_bits for f in self.fields)
        return (total + 7) // 8


def _parse_item(data, pos):
    """Parsear un item HID del descriptor. Retorna (tag, value, new_pos)."""
    if pos >= len(data):
        return None, 0, pos

    prefix = data[pos]
    bsize = prefix & 0x03
    btype = prefix & 0x0C  # 0=main, 4=global, 8=local
    btag = prefix & 0xFC

    if bsize == 3:
        bsize = 4

    pos += 1
    if pos + bsize > len(data):
        return None, 0, len(data)

    value = 0
    for i in range(bsize):
        value |= data[pos + i] << (8 * i)

    # Sign-extend para valores negativos
    if bsize > 0 and (data[pos + bsize - 1] & 0x80):
        if bsize == 1:
            value = value - 256
        elif bsize == 2:
            value = value - 65536
        elif bsize == 4:
            value = value - (1 << 32)

    return btag, value, pos + bsize


def parse_report_map(data):
    """Parsear un HID Report Map y retornar lista de ReportDescriptor."""
    if isinstance(data, str):
        data = bytes.fromhex(data)

    reports = []
    pos = 0

    # Estado global
    usage_page = 0
    logical_min = 0
    logical_max = 0
    physical_min = 0
    physical_max = 0
    report_size = 0
    report_count = 0
    report_id = 0

    # Estado local
    usages = []
    usage_min = 0
    usage_max = 0

    # Tipo de dispositivo (del collection Application)
    device_type = "unknown"
    collection_depth = 0

    while pos < len(data):
        tag, value, pos = _parse_item(data, pos)
        if tag is None:
            break

        if tag == USAGE_PAGE:
            usage_page = value
        elif tag == USAGE:
            usages.append(value)
            if collection_depth == 0:
                if value == USAGE_MOUSE:
                    device_type = "mouse"
                elif value == USAGE_GAMEPAD:
                    device_type = "gamepad"
                elif value == USAGE_JOYSTICK:
                    device_type = "joystick"
        elif tag == USAGE_MIN:
            usage_min = value
        elif tag == USAGE_MAX:
            usage_max = value
        elif tag == LOGICAL_MIN:
            logical_min = value
        elif tag == LOGICAL_MAX:
            logical_max = value
        elif tag == PHYSICAL_MIN:
            physical_min = value
        elif tag == PHYSICAL_MAX:
            physical_max = value
        elif tag == REPORT_SIZE:
            report_size = value
        elif tag == REPORT_COUNT:
            report_count = value
        elif tag == REPORT_ID:
            report_id = value
        elif tag == COLLECTION:
            collection_depth += 1
        elif tag == END_COLLECTION:
            collection_depth -= 1
            if collection_depth == 0:
                device_type = "unknown"
        elif tag in (INPUT, OUTPUT, FEATURE):
            is_constant = bool(value & 0x01)
            rtype = {INPUT: "input", OUTPUT: "output", FEATURE: "feature"}[tag]

            f = ReportField(
                usage_page=usage_page,
                usages=list(usages),
                usage_min=usage_min,
                usage_max=usage_max,
                logical_min=logical_min,
                logical_max=logical_max,
                report_size=report_size,
                report_count=report_count,
                is_constant=is_constant,
            )

            # Buscar o crear el report descriptor para este report_id + tipo
            rd = None
            for r in reports:
                if r.report_id == report_id and r.report_type == rtype:
                    rd = r
                    break
            if rd is None:
                rd = ReportDescriptor(
                    report_id=report_id,
                    report_type=rtype,
                    device_type=device_type,
                )
                reports.append(rd)

            # Actualizar device_type si aún no se asignó
            if rd.device_type == "unknown" and device_type != "unknown":
                rd.device_type = device_type

            rd.fields.append(f)

            # Limpiar estado local
            usages = []
            usage_min = 0
            usage_max = 0

    return reports


def describe_reports(reports):
    """Generar descripción legible de los reports."""
    lines = []
    for r in reports:
        if r.report_type != "input":
            continue
        lines.append(f"Report ID {r.report_id}: {r.device_type} "
                     f"({r.byte_length} bytes)")
        bit_offset = 0
        for f in r.fields:
            if f.is_constant:
                lines.append(f"  [{bit_offset}:{bit_offset + f.total_bits}] "
                             f"padding ({f.total_bits} bits)")
            elif f.usage_page == UP_BUTTON:
                lines.append(f"  [{bit_offset}:{bit_offset + f.total_bits}] "
                             f"buttons {f.usage_min}-{f.usage_max} "
                             f"({f.report_count}x{f.report_size}bit)")
            else:
                usage_names = []
                for u in f.usages:
                    name = {
                        USAGE_X: "X", USAGE_Y: "Y", USAGE_Z: "Z",
                        USAGE_RX: "Rx", USAGE_RY: "Ry", USAGE_RZ: "Rz",
                        USAGE_WHEEL: "Wheel", USAGE_HAT: "Hat",
                    }.get(u, f"0x{u:02X}")
                    usage_names.append(name)
                desc = ",".join(usage_names) if usage_names else f"UP={f.usage_page:#x}"
                lines.append(f"  [{bit_offset}:{bit_offset + f.total_bits}] "
                             f"{desc} ({f.report_count}x{f.report_size}bit "
                             f"[{f.logical_min}..{f.logical_max}])")
            bit_offset += f.total_bits
    return "\n".join(lines)
