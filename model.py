"""Write the block matching model that the motion worker runs on the NPU."""
from pathlib import Path
import struct

# These sizes must match app/src/main/jni/match.h.
WIDTH, HEIGHT, BLOCK, REACH = 96, 48, 8, 4
SIDE = 2 * REACH + 1
STEPS = SIDE * SIDE


class Builder:
    """Write FlatBuffers objects front to back. A field given as a function is written after its table."""

    def __init__(self, tag):
        self.data = bytearray(4) + tag

    def align(self, size, extra=0):
        while (len(self.data) + extra) % size:
            self.data.append(0)

    def vector(self, raw, count, size=4):
        self.align(size, 4)
        start = len(self.data)
        self.data += struct.pack("<I", count) + raw
        return start

    def text(self, value):
        start = self.vector(value.encode(), len(value))
        self.data.append(0)
        return start

    def ints(self, values):
        return self.vector(struct.pack("<%di" % len(values), *values), len(values))

    def point(self, at, target):
        struct.pack_into("<I", self.data, at, target - at)

    def refs(self, writers):
        start = self.vector(bytes(4 * len(writers)), len(writers))
        for i, write in enumerate(writers):
            at = start + 4 + 4 * i
            self.point(at, write())
        return start

    def table(self, fields):
        """Fields map a schema slot to an integer format and value, or to a function that writes an object."""
        slots = max(fields, default=-1) + 1
        self.align(4)
        layout = len(self.data)
        self.data += bytes(4 + 2 * slots)
        self.align(4)
        start = len(self.data)
        self.data += struct.pack("<i", start - layout)
        later = []
        size_of = lambda field: 4 if callable(field) else struct.calcsize(field[0])
        for slot, field in sorted(fields.items(), key=lambda item: -size_of(item[1])):
            self.align(size_of(field))
            at = len(self.data)
            struct.pack_into("<H", self.data, layout + 4 + 2 * slot, at - start)
            if callable(field):
                self.data += bytes(4)
                later.append((at, field))
            else:
                self.data += struct.pack("<" + field[0], field[1])
        struct.pack_into("<HH", self.data, layout, 4 + 2 * slots, len(self.data) - start)
        for at, write in later:
            self.point(at, write())
        return start


def build():
    # A one-hot square kernel copies every shift of the padded image into its own channel.
    # On Hexagon V81, kernels that were long in only one direction returned zeros.
    taps = [float(step == SIDE * y + x) for step in range(STEPS) for y in range(SIDE) for x in range(SIDE)]
    weights = [b"", struct.pack("<%df" % len(taps), *taps), bytes(4 * STEPS)]
    wide = [1, HEIGHT, WIDTH, STEPS]
    tensors = [
        ("older", [1, HEIGHT, WIDTH, 1], 0),
        ("newer", [1, HEIGHT + 2 * REACH, WIDTH + 2 * REACH, 1], 0),
        ("taps", [STEPS, SIDE, SIDE, 1], 1),
        ("bias", [STEPS], 2),
        ("moved", wide, 0),
        ("diff", wide, 0),
        ("dist", wide, 0),
        ("costs", [1, HEIGHT // BLOCK, WIDTH // BLOCK, STEPS], 0),
    ]
    # Each node lists its TFLite operator code, options type, options, inputs and outputs. Padding type 1 is VALID.
    nodes = [
        (3, 1, {0: ("b", 1), 1: ("i", 1), 2: ("i", 1)}, [1, 2, 3], [4]),
        (41, 28, {}, [4, 0], [5]),
        (101, 78, {}, [5], [6]),
        (1, 5, {0: ("b", 1), **{slot: ("i", BLOCK) for slot in range(1, 5)}}, [6], [7]),
    ]
    out = Builder(b"TFL3")

    def write_tensor(name, shape, buffer):
        return lambda: out.table({0: lambda: out.ints(shape), 1: ("b", 0), 2: ("I", buffer), 3: lambda: out.text(name)})

    def write_node(index, kind, options, inputs, outputs):
        return lambda: out.table({0: ("I", index), 1: lambda: out.ints(inputs), 2: lambda: out.ints(outputs),
                                  3: ("B", kind), 4: lambda: out.table(options)})

    def write_code(code):
        return lambda: out.table({0: ("b", code), 2: ("i", 1), 3: ("i", code)})

    def write_buffer(raw):
        return lambda: out.table({0: lambda: out.vector(raw, len(raw), 16)} if raw else {})

    def write_graph():
        return out.table({
            0: lambda: out.refs([write_tensor(*tensor) for tensor in tensors]),
            1: lambda: out.ints([0, 1]),
            2: lambda: out.ints([7]),
            3: lambda: out.refs([write_node(i, *node[1:]) for i, node in enumerate(nodes)]),
            4: lambda: out.text("Block matching"),
        })

    about = "%d by %d displacements, mean absolute difference over %d pixel blocks" % (SIDE, SIDE, BLOCK)
    root = out.table({
        0: ("I", 3),
        1: lambda: out.refs([write_code(node[0]) for node in nodes]),
        2: lambda: out.refs([write_graph]),
        3: lambda: out.text(about),
        4: lambda: out.refs([write_buffer(raw) for raw in weights]),
    })
    out.point(0, root)
    return bytes(out.data)


path = Path(__file__).resolve().parent / "app/src/main/assets/motion.tflite"
path.write_bytes(build())
print(path)
