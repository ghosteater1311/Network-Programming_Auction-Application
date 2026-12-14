"""Line protocol between the Qt window and auction_client --machine."""

import re

_ESCAPE = re.compile(r"\\(n|\\|x[0-9a-fA-F]{2})")


def encode_command(command, fields):
    """Quote every argument for cli.c, including empty values and spaces."""
    if not re.fullmatch(r"[A-Z0-9_]{1,31}", command) or len(fields) > 32:
        raise ValueError("Invalid command")
    parts = [command]
    for key, value in fields.items():
        text = str(value)
        if not re.fullmatch(r"[a-z0-9_]{1,31}", key):
            raise ValueError("Invalid field name")
        if "\0" in text or len(text.encode()) >= 512:
            raise ValueError(f"{key} must be under 512 bytes without NUL characters")
        text = text.replace("\\", "\\\\").replace("\n", "\\n").replace('"', '\\"')
        parts.append(f'{key}="{text}"')
    return (" ".join(parts) + "\n").encode()


def _unescape(match):
    token = match[1]
    if token.startswith("x"):
        return chr(int(token[1:], 16))
    return "\n" if token == "n" else "\\"


class Decoder:
    """Keep incomplete bytes until a full blank-line-terminated frame arrives."""

    def __init__(self):
        self.buffer = bytearray()

    def feed(self, data):
        self.buffer.extend(data)
        while True:
            if self.buffer.startswith(b"CONNECTED\n"):
                del self.buffer[:10]
                continue
            end = self.buffer.find(b"\n\n")
            if end < 0:
                if len(self.buffer) > 4 * 65536:
                    raise ValueError("Oversized client output")
                return
            lines = self.buffer[:end].decode().split("\n")
            del self.buffer[:end + 2]
            header = lines[0].split()
            fields = {}
            for line in lines[1:]:
                key, value = line.lstrip().split("=", 1)
                fields[key] = _ESCAPE.sub(_unescape, value)
            if len(header) == 3 and header[0] == "RES":
                yield "RES", int(header[1]), int(header[2]), fields
            elif len(header) == 2 and header[0] == "EVT":
                yield "EVT", header[1], None, fields
            else:
                raise ValueError("Invalid client output")
