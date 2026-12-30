#!/usr/bin/env python3
"""Start an sQLux instance and expose it over MCP stdio."""

import argparse
import base64
import json
import os
import re
import shlex
import socket
import struct
import subprocess
import sys
import time
import zlib

VERSIONS = ("2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05")
MODIFIERS = {"alt": 1, "ctrl": 2, "shift": 4}
BUTTONS = {"left": 1, "right": 2, "middle": 4}
(KEY, MEMORY, SCREEN_MEMORY, SCREEN_IMAGE, MOUSE_MOVE, MOUSE_BUTTONS,
 PROFILE_START, PROFILE_DUMP, PROFILE_STOP, KEYROW,
 AY_LOG_START, AY_LOG_READ, AY_LOG_STOP) = range(1, 14)
CLEAR, KEEP, TAKE = range(3)  # after a profile_dump

KEYS = {
    "a": 0x1c, "b": 0x2c, "c": 0x2b, "d": 0x1e, "e": 0x0c, "f": 0x24, "g": 0x26,
    "h": 0x1a, "i": 0x12, "j": 0x1f, "k": 0x22, "l": 0x18, "m": 0x2e, "n": 0x06,
    "o": 0x17, "p": 0x1d, "q": 0x0b, "r": 0x14, "s": 0x23, "t": 0x0e, "u": 0x0f,
    "v": 0x04, "w": 0x11, "x": 0x03, "y": 0x16, "z": 0x29,
    "0": 0x0d, "1": 0x1b, "2": 0x09, "3": 0x19, "4": 0x3e, "5": 0x3a, "6": 0x0a,
    "7": 0x3f, "8": 0x08, "9": 0x10,
    "f1": 0x39, "f2": 0x3b, "f3": 0x3c, "f4": 0x38, "f5": 0x3d,
    "up": 0x32, "down": 0x37, "left": 0x31, "right": 0x34,
    "space": 0x36, "tab": 0x13, "enter": 0x30, "esc": 0x33, "caps": 0x21,
    "lbracket": 0x20, "rbracket": 0x28, "semicolon": 0x27, "comma": 0x07,
    "period": 0x2a, "slash": 0x05, "backslash": 0x35, "quote": 0x2f, "pound": 0x2d,
    "minus": 0x15, "equal": 0x25, "shift": 0x00, "ctrl": 0x01, "alt": 0x02,
}
# Characters that are not the name of their key, in the layout of the English ROMs
CHARS = {
    " ": "space", "\n": "enter", "-": "minus", "=": "equal", "[": "lbracket",
    "]": "rbracket", ";": "semicolon", "'": "quote", ",": "comma", ".": "period",
    "/": "slash", "\\": "backslash", "£": "pound",
    "_": "shift+minus", "+": "shift+equal", "{": "shift+lbracket", "}": "shift+rbracket",
    ":": "shift+semicolon", '"': "shift+quote", "<": "shift+comma", ">": "shift+period",
    "?": "shift+slash", "|": "shift+backslash", "~": "shift+pound",
    **{char: f"shift+{digit}" for digit, char in enumerate(")!@#$%^&*(")},
}


def tool(name, description, properties, required=()):
    return {
        "name": name,
        "description": description,
        "inputSchema": {
            "type": "object",
            "properties": properties,
            "required": list(required),
            "additionalProperties": False,
        },
    }


TOOLS = [
    tool(
        "restart",
        "Close sQLux and start it again, also when it has already ended. The machine "
        "boots from the beginning and what was in its memory is lost. Without "
        "arguments it repeats the last command line.",
        {
            "ini": {
                "type": "string", "minLength": 1,
                "description": "Configuration file (ROM, disks...) to use from now on "
                               "instead of the current one. A relative path starts at "
                               "the working directory of sQLux",
            },
        },
    ),
    tool(
        "press_key",
        "Press and release a mapped SDL key in sQLux. Names include F1, Return, "
        "Space, Left and A. Supply Shift explicitly for uppercase letters.",
        {
            "key": {"type": "string", "minLength": 1, "maxLength": 63},
            "modifiers": {
                "type": "array", "items": {"enum": list(MODIFIERS)},
                "uniqueItems": True, "maxItems": 3,
            },
            "hold_ms": {"type": "integer", "minimum": 20, "maximum": 1000, "default": 100},
        },
        ("key",),
    ),
    tool(
        "type_text",
        "Type a text in sQLux, one key after another. It has ASCII letters, digits, "
        "symbols (not the backquote), £, and newlines, that press ENTER. The keys are "
        "those of the English ROMs, and CAPS LOCK must be off. If some character "
        "cannot be typed it is an error and nothing is typed.",
        {
            "text": {"type": "string", "minLength": 1, "maxLength": 1000},
            "enter": {"type": "boolean", "default": False,
                      "description": "Press ENTER at the end"},
            "hold_ms": {"type": "integer", "minimum": 20, "maximum": 1000, "default": 100,
                        "description": "Time that each key is held"},
            "gap_ms": {"type": "integer", "minimum": 0, "maximum": 1000, "default": 100,
                       "description": "Time between a key and the next one"},
        },
        ("text",),
    ),
    tool(
        "read_memory",
        "Read raw bytes from the emulated QL backing memory, including RAM and ROM. "
        "Accepts a decimal integer or hex string address. Returns base64.",
        {
            "address": {"oneOf": [
                {"type": "integer", "minimum": 0, "maximum": 0xFFFFFF},
                {"type": "string", "pattern": "^0[xX][0-9a-fA-F]{1,6}$"},
            ]},
            "length": {"type": "integer", "minimum": 1, "maximum": 65536},
        },
        ("address", "length"),
    ),
    tool(
        "read_screen_memory",
        "Read the active QL screen buffer, including its address, dimensions, "
        "stride, current display mode and blanking state. Returns base64.",
        {},
    ),
    tool(
        "capture_screen",
        "Return the most recent completed QL video frame as a PNG at native resolution.",
        {},
    ),
    tool(
        "key_event",
        "Press or release one key by its QL key code (8 * (7 - row) + column in the "
        "keyboard matrix; see include/qlkeys.h), without releasing the others. Use it "
        "to hold several keys or modifiers at once; each pressed key stays down until "
        "released with pressed=false.",
        {
            "code": {"type": "integer", "minimum": 0, "maximum": 255},
            "pressed": {"type": "boolean"},
        },
        ("code", "pressed"),
    ),
    tool(
        "mouse_move",
        "Move the emulated mouse (QIMSI, QIMI, ICE or THOR, whichever the "
        "configuration maps) by a relative amount, as if the host mouse moved. "
        "Fails if no mouse is mapped.",
        {
            "dx": {"type": "integer", "minimum": -1000, "maximum": 1000},
            "dy": {"type": "integer", "minimum": -1000, "maximum": 1000},
        },
        ("dx", "dy"),
    ),
    tool(
        "mouse_buttons",
        "Set which buttons of the emulated mouse are held down; they stay in that "
        "state until changed. An empty list releases all of them. The QIMI has no "
        "middle button.",
        {
            "buttons": {
                "type": "array", "items": {"enum": list(BUTTONS)},
                "uniqueItems": True, "maxItems": 3,
            },
        },
        ("buttons",),
    ),
    tool(
        "profile_start",
        "Start counting the 68008 cycles spent at each instruction address, or "
        "reset the counters if already running. With lib_lo and lib_hi (absolute "
        "addresses) the cycles spent inside that range, for example a C library, "
        "are charged to the last address outside it, that is, to its caller. With "
        "lib_relative they are offsets from the address that the guest program "
        "gives in ROM addresses 8 to 11 (see profile_dump), and can be negative.",
        {
            "lib_lo": {"type": "integer", "minimum": -0xFFFFFF, "maximum": 0xFFFFFF},
            "lib_hi": {"type": "integer", "minimum": -0xFFFFFF, "maximum": 0xFFFFFF},
            "lib_relative": {"type": "boolean", "default": False},
        },
    ),
    tool(
        "profile_dump",
        "Return the busiest instruction addresses since profile_start or the "
        "previous dump, then clear everything (unless clear is false, for example "
        "to wait for a mark). Each entry has the address and "
        "its cycles. While the profiler runs, the guest program can also write "
        "bytes to ROM addresses 4 to 11, which a real QL ignores: address 4 records "
        "a mark (value and cycles since profile_start, returned in marks), address 5 "
        "closes a section (the counters are saved with the written value, section_top "
        "addresses are returned "
        "in sections, and the counters restart), addresses 8 to 11 give the address "
        "where the program is loaded, high byte first (returned in base, 0 = none; a new one restarts the counters).",
        {
            "top": {"type": "integer", "minimum": 0, "maximum": 0x80000, "default": 100},
            "section_top": {"type": "integer", "minimum": 0, "maximum": 0x80000,
                            "default": 32},
            "clear": {"type": "boolean", "default": True},
            "take_events": {
                "type": "boolean", "default": False,
                "description": "With clear false: remove the returned marks and "
                               "sections, to read them little by little (up to "
                               "4096 marks and 64 sections fit; lost counts the rest)",
            },
        },
    ),
    tool(
        "profile_stop",
        "Stop the profiler and free its counters.",
        {},
    ),
    tool(
        "ay_log_start",
        "Start recording the writes to the AY sound chip registers (QSound or "
        "QLIONT), or empty the log if already recording. It needs an audio device; "
        "SDL_AUDIODRIVER=dummy is enough.",
        {},
    ),
    tool(
        "ay_log_read",
        "Return the AY register writes since ay_log_start or the previous read and "
        "empty the log. Each write is [cycles since ay_log_start, register, value]; "
        "up to 65536 fit, lost counts the rest.",
        {},
    ),
    tool("ay_log_stop", "Stop recording the AY register writes.", {}),
]


def key_codes(name):
    """The code of each key in a name such as a, shift+a or 0x36."""
    codes = []
    for part in name.lower().split("+"):
        # "5" is the key with that digit, not a code
        code = KEYS.get(part)
        if code is None:
            try:
                code = int(part, 0)
            except ValueError:
                raise ValueError(f"unknown key: {part}") from None
        codes.append(code)
    return codes


def text_codes(text):
    """The codes to press together for each character of a text."""
    keys, unknown = [], []
    for char in text:
        if char in CHARS:
            keys.append(key_codes(CHARS[char]))
        elif char.isascii() and char.isalnum():
            keys.append(key_codes("shift+" + char if char.isupper() else char))
        elif char not in unknown:
            unknown.append(char)
    if unknown:
        raise ValueError("These characters cannot be typed: " + " ".join(map(repr, unknown)))
    return keys


def receive(channel, length):
    data = bytearray(length)
    remaining = memoryview(data)
    while remaining:
        count = channel.recv_into(remaining)
        if not count:
            raise ConnectionError("sQLux closed the connection")
        remaining = remaining[count:]
    return data


INVALID = {
    KEY: "Unknown or unsupported key",
    KEYROW: "code must be 0-255 and pressed a boolean",
    MOUSE_MOVE: "Mouse movement out of range",
    MOUSE_BUTTONS: "Invalid mouse buttons",
    PROFILE_START: "lib_lo must not be above lib_hi",
}
UNAVAILABLE = {
    MOUSE_MOVE: "No mouse is mapped in this sQLux configuration",
    MOUSE_BUTTONS: "No mouse is mapped in this sQLux configuration",
    PROFILE_START: "Could not allocate the profile counters",
    PROFILE_DUMP: "The profiler is not running. Call profile_start first",
    AY_LOG_START: "Could not allocate the AY log",
    AY_LOG_READ: "The AY log is not running. Call ay_log_start first",
}


class Emulator:
    def __init__(self, command, cwd):
        self.base = self.command = command
        self.cwd = cwd
        self.launch()

    def launch(self):
        self.channel, child = socket.socketpair()
        try:
            with child:
                self.process = subprocess.Popen(
                    self.command,
                    cwd=self.cwd,
                    env={**os.environ, "SQLUX_MCP_FD": str(child.fileno())},
                    pass_fds=(child.fileno(),),
                    stdin=subprocess.DEVNULL,
                    stdout=sys.stderr,
                )
        except OSError:
            self.channel.close()
            raise
        self.channel.settimeout(15)

    def restart(self, ini=None):
        command = self.command
        if ini is not None:
            if not os.path.isfile(os.path.join(self.cwd or "", ini)):
                raise ValueError(f"There is no configuration file {ini}")
            command = [*self.base, "-f", ini]  # the last -f is the one that counts
        self.close()
        self.command = command
        try:
            self.launch()
        except OSError as error:
            raise ValueError(f"Could not launch sQLux: {error}") from error
        # Answered when the QL is running: a wrong configuration ends before
        self.request(MEMORY, 0, 1)

    def close(self):
        self.channel.close()
        try:
            self.process.wait(timeout=2)
        except subprocess.TimeoutExpired:
            self.process.terminate()
            try:
                self.process.wait(timeout=2)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()

    def request(self, operation, a=0, b=0, key=b""):
        try:
            self.channel.sendall(struct.pack("!III64s", operation, a, b, key))
            status, length = struct.unpack("!II", receive(self.channel, 8))
            if length > 64 * 1024 * 1024 + 24:
                raise ConnectionError("Invalid response from sQLux")
            data = receive(self.channel, length)
        except OSError as error:
            self.channel.close()
            try:
                code = self.process.wait(timeout=2)
            except subprocess.TimeoutExpired:
                message = f"sQLux connection failed: {error}"
            else:
                message = f"sQLux has ended (exit code {code})"
            raise ValueError(message + ". Call restart to start it again") from error
        if status == 1:
            raise ValueError(INVALID.get(operation, "Memory range is outside the emulated backing store"))
        if status:
            raise ValueError(UNAVAILABLE.get(
                operation, "Capture unavailable. The emulator may still be starting."))
        return data


def encode(data):
    return base64.b64encode(data).decode("ascii")


def png_chunk(name, data):
    return (struct.pack("!I", len(data)) + name + data
            + struct.pack("!I", zlib.crc32(name + data)))


def screenshot(data):
    width, height = struct.unpack_from("!II", data)
    stride = width * 4
    pixels = memoryview(data)[8:]
    compressor = zlib.compressobj()
    rows = bytearray()
    for offset in range(0, stride * height, stride):
        rows.extend(compressor.compress(b"\0"))
        rows.extend(compressor.compress(pixels[offset:offset + stride]))
    rows.extend(compressor.flush())
    return (b"\x89PNG\r\n\x1a\n"
            + png_chunk(b"IHDR", struct.pack("!IIBBBBB", width, height, 8, 6, 0, 0, 0))
            + png_chunk(b"IDAT", rows) + png_chunk(b"IEND", b""))


def integer(value, minimum, maximum, label):
    if type(value) is not int or not minimum <= value <= maximum:
        raise ValueError(f"{label} must be an integer from {minimum} to {maximum}")
    return value


def boolean(value, label):
    if type(value) is not bool:
        raise ValueError(f"{label} must be true or false")
    return value


def text_result(value, error=False):
    return {"content": [{"type": "text", "text": value}], "isError": error}


def call_tool(emulator, name, args):
    schema = next(definition["inputSchema"] for definition in TOOLS
                  if definition["name"] == name)
    if (not isinstance(args, dict) or args.keys() - schema["properties"].keys()
            or set(schema["required"]) - args.keys()):
        raise ValueError("Invalid tool arguments")

    if name == "restart":
        ini = args.get("ini")
        if "ini" in args and (not isinstance(ini, str) or not ini or "\0" in ini):
            raise ValueError("ini must be the path of a file")
        emulator.restart(ini)
        return text_result("sQLux started: " + shlex.join(emulator.command))

    if name == "type_text":
        text = args["text"]
        if not isinstance(text, str) or not 1 <= len(text) <= 1000:
            raise ValueError("text must have from 1 to 1000 characters")
        enter = boolean(args.get("enter", False), "enter")
        hold = integer(args.get("hold_ms", 100), 20, 1000, "hold_ms") / 1000
        gap = integer(args.get("gap_ms", 100), 0, 1000, "gap_ms") / 1000
        keys = text_codes(text + "\n" if enter else text)
        for codes in keys:
            for code in codes:
                emulator.request(KEYROW, code, 1)
            time.sleep(hold)
            for code in reversed(codes):
                emulator.request(KEYROW, code, 0)
            time.sleep(gap)
        return text_result(f"Typed {len(keys)} keys")

    if name == "press_key":
        key = args["key"]
        if not isinstance(key, str) or not key or "\0" in key or len(key.encode()) > 63:
            raise ValueError("key must be a nonempty SDL key name of up to 63 UTF-8 bytes")
        mods = args.get("modifiers", [])
        if (not isinstance(mods, list) or
                any(not isinstance(mod, str) or mod not in MODIFIERS for mod in mods)
                or len(set(mods)) != len(mods)):
            raise ValueError("modifiers must contain unique alt, ctrl or shift entries")
        duration = integer(args.get("hold_ms", 100), 20, 1000, "hold_ms")
        emulator.request(KEY, duration, sum(MODIFIERS[mod] for mod in mods), key.encode())
        return text_result(f"Pressed and released {key}")

    if name == "read_memory":
        address = args["address"]
        if isinstance(address, str) and re.fullmatch(r"0[xX][0-9a-fA-F]{1,6}", address):
            address = int(address, 16)
        address = integer(address, 0, 0xFFFFFF, "address")
        length = integer(args["length"], 1, 65536, "length")
        data = emulator.request(MEMORY, address, length)
        result = {"address": address, "length": length, "data": encode(data)}
    elif name == "key_event":
        code = integer(args["code"], 0, 255, "code")
        if type(args["pressed"]) is not bool:
            raise ValueError("pressed must be a boolean")
        emulator.request(KEYROW, code, int(args["pressed"]))
        return text_result(f"QL key {code} {'pressed' if args['pressed'] else 'released'}")
    elif name == "mouse_move":
        dx = integer(args["dx"], -1000, 1000, "dx")
        dy = integer(args["dy"], -1000, 1000, "dy")
        emulator.request(MOUSE_MOVE, dx & 0xFFFFFFFF, dy & 0xFFFFFFFF)
        return text_result(f"Moved the mouse by {dx},{dy}")
    elif name == "mouse_buttons":
        buttons = args["buttons"]
        if (not isinstance(buttons, list)
                or any(not isinstance(item, str) or item not in BUTTONS for item in buttons)
                or len(set(buttons)) != len(buttons)):
            raise ValueError("buttons must contain unique left, right or middle entries")
        emulator.request(MOUSE_BUTTONS, sum(BUTTONS[item] for item in buttons))
        return text_result("Mouse buttons held: " + (", ".join(buttons) or "none"))
    elif name == "profile_start":
        relative = boolean(args.get("lib_relative", False), "lib_relative")
        lowest = -0xFFFFFF if relative else 0
        low = integer(args.get("lib_lo", 0), lowest, 0xFFFFFF, "lib_lo")
        high = integer(args.get("lib_hi", 0), lowest, 0xFFFFFF, "lib_hi")
        emulator.request(PROFILE_START, low & 0xFFFFFFFF, high & 0xFFFFFFFF,
                         bytes([relative]))
        return text_result("Profiler running")
    elif name == "profile_dump":
        top = integer(args.get("top", 100), 0, 0x80000, "top")
        section_top = integer(args.get("section_top", 32), 0, 0x80000, "section_top")
        clear = boolean(args.get("clear", True), "clear")
        take_events = boolean(args.get("take_events", False), "take_events")
        after = CLEAR if clear else TAKE if take_events else KEEP
        data = emulator.request(PROFILE_DUMP, top, section_top, bytes([after]))
        cycles_hi, cycles_lo, distinct, count, nmarks, nsections, base, lost = (
            struct.unpack_from("!8I", data))
        words = struct.unpack_from(f"!{(len(data) - 32) // 4}I", data, 32)
        position = 0

        def take(n):
            nonlocal position
            chunk = words[position:position + n]
            position += n
            return chunk

        def rows(n):
            flat = take(2 * n)
            return [{"address": flat[i], "cycles": flat[i + 1]} for i in range(0, len(flat), 2)]

        entries = rows(count)
        marks = []
        for _ in range(nmarks):
            kind, value, hi, lo = take(4)
            marks.append({"value": value, "cycles": (hi << 32) | lo})
        sections = []
        for _ in range(nsections):
            value, hi, lo, end_hi, end_lo, section_distinct, n = take(7)
            sections.append({
                "value": value, "elapsed_cycles": (hi << 32) | lo,
                "cycles": (end_hi << 32) | end_lo,
                "distinct_addresses": section_distinct, "entries": rows(n),
            })
        result = {
            "elapsed_cycles": (cycles_hi << 32) | cycles_lo,
            "distinct_addresses": distinct, "entries": entries,
            "marks": marks, "sections": sections, "base": base, "lost": lost,
        }
        return {**text_result(json.dumps(result)), "structuredContent": result}
    elif name == "profile_stop":
        emulator.request(PROFILE_STOP)
        return text_result("Profiler stopped")
    elif name == "ay_log_start":
        emulator.request(AY_LOG_START)
        return text_result("Recording the AY register writes")
    elif name == "ay_log_read":
        data = emulator.request(AY_LOG_READ)
        count, lost = struct.unpack_from("!2I", data)
        result = {
            "writes": [[(hi << 32) | lo, both >> 8, both & 255]
                       for both, hi, lo in struct.iter_unpack("!3I", data[8:])],
            "lost": lost,
        }
        return {**text_result(json.dumps(result)), "structuredContent": result}
    elif name == "ay_log_stop":
        emulator.request(AY_LOG_STOP)
        return text_result("AY log stopped")
    elif name == "read_screen_memory":
        data = emulator.request(SCREEN_MEMORY)
        address, width, height, stride, mode, blank = struct.unpack_from("!6I", data)
        result = {
            "address": address, "width": width, "height": height, "stride": stride,
            "mode": mode, "blank": bool(blank), "length": len(data) - 24,
            "data": encode(data[24:]),
        }
    else:
        data = encode(screenshot(emulator.request(SCREEN_IMAGE)))
        return {"content": [{"type": "image", "mimeType": "image/png", "data": data}]}

    result["encoding"] = "base64"
    return {**text_result(json.dumps(result)), "structuredContent": result}


def dispatch(emulator, request):
    if not isinstance(request, dict) or request.get("jsonrpc") != "2.0":
        return rpc_error(None, -32600, "Invalid request")
    method = request.get("method")
    if not isinstance(method, str):
        return rpc_error(request.get("id"), -32600, "Invalid request")
    if "id" not in request:
        return None

    request_id = request["id"]
    params = request.get("params", {})
    if not isinstance(params, dict):
        return rpc_error(request_id, -32602, "Invalid params")
    if method == "initialize":
        version = params.get("protocolVersion")
        result = {
            "protocolVersion": version if version in VERSIONS else VERSIONS[0],
            "capabilities": {"tools": {}},
            "serverInfo": {"name": "sQLux", "version": "1.0.0"},
        }
    elif method == "ping":
        result = {}
    elif method == "tools/list":
        result = {"tools": TOOLS}
    elif method == "tools/call":
        name = params.get("name")
        if not any(name == definition["name"] for definition in TOOLS):
            return rpc_error(request_id, -32602, "Unknown tool")
        try:
            result = call_tool(emulator, name, params.get("arguments", {}))
        except ValueError as error:
            result = text_result(str(error), error=True)
    else:
        return rpc_error(request_id, -32601, "Method not found")
    return {"jsonrpc": "2.0", "id": request_id, "result": result}


def rpc_error(request_id, code, message):
    return {"jsonrpc": "2.0", "id": request_id, "error": {"code": code, "message": message}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cwd", help="working directory for sQLux")
    parser.add_argument("command", nargs=argparse.REMAINDER, help="sQLux executable and arguments")
    args = parser.parse_args()
    command = args.command or ["sqlux"]
    try:
        emulator = Emulator(command, args.cwd)
    except OSError as error:
        parser.exit(1, f"Could not launch sQLux: {error}\n")

    try:
        for line in sys.stdin.buffer:
            try:
                request = json.loads(line)
            except (ValueError, UnicodeError):
                response = rpc_error(None, -32700, "Parse error")
            else:
                response = dispatch(emulator, request)
            if response is not None:
                print(json.dumps(response), flush=True)
    except BrokenPipeError:
        pass
    finally:
        emulator.close()


if __name__ == "__main__":
    main()
