"""Translator between the Python GUI window and the C client (--machine mode).

Role:   Converts GUI actions into safe text command lines for the C client,
        and reads complete reply/event blocks back from the C client pipe.
Input:  - Outgoing: command name + dictionary of key/value fields from ui.py.
        - Incoming: raw byte chunks from the C client pipe (may arrive split,
          even in the middle of a UTF-8 character).
Output: - Outgoing: one quoted UTF-8 command line ending with newline.
        - Incoming: ("RES", number, code, fields) or ("EVT", name, None, fields).

Limits must match common/common.h: max field value < 512 bytes (MAX_VALUE),
max payload size = 65536 bytes (MAX_FRAME).
"""

import re

# Matches escape sequences printed by client.c (\n, \\, or \xHH).
_ESCAPE = re.compile(r"\\(n|\\|x[0-9a-fA-F]{2})")


def encode_command(command, fields):
    """Build one safe command line for the C client command parser.

    Logic:
      1. Check that the command name is uppercase letters/digits/underscore
         and there are at most 32 fields.
      2. For each field: check key name, reject zero bytes or values >= 512
         UTF-8 bytes, escape backslashes/newlines/quotes, and wrap in quotes.
    Input:  command name and dictionary of field values.
    Output: UTF-8 bytes ending with a newline, or raises ValueError if invalid.
    """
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
    """Turn one escaped token back into its real character (\n, \\, or hex byte)."""
    token = match[1]
    if token.startswith("x"):
        return chr(int(token[1:], 16))
    return "\n" if token == "n" else "\\"


class Decoder:
    """Rebuilds full reply/event blocks from split pipe reads.

    Logic:
      - Keeps partial bytes in memory until a blank line ("\n\n") arrives.
      - Skips the standalone "CONNECTED" line sent after a successful ping.
      - Splits the block into a header line plus key=value lines and unescapes
        each value before yielding it to the GUI.
    """

    def __init__(self):
        self.buffer = bytearray()

    def feed(self, data):
        """Accept a new chunk of bytes and yield every complete message found.

        Input:  raw bytes read from the C client output pipe.
        Output: yields ("RES", seq, code, fields) or ("EVT", name, None, fields).
                Raises ValueError if output grows too big or format is invalid.
        """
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
