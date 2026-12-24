#!/usr/bin/env python3
"""Run a program in sQLux from a script: keys, mouse, screen dumps and cycle profile.

It starts its own emulator through the MCP launcher (sqlux-mcp), without a window
or sound, does the steps in order and closes it.

  sqlux-run.py [options] -f sqlux.ini STEP...

Steps (times in seconds):
  wait:T             wait
  until:T            wait until T seconds after the start of the emulator
  key:K[:HOLD[:GAP]] press and release a key (0.25 down, 0.4 after it)
  down:K  up:K       press or release a key
  type:TEXT          type letters, digits, spaces and . , _ - ; ends without ENTER
  move:DX,DY         move the mouse
  buttons:B          hold mouse buttons: left,right,middle (empty = none)
  shot:FILE.png      the screen as an image
  dump:FILE          the screen memory as it is (32K in the standard modes)
  mem:ADDR:LEN:FILE  any memory
  mark:N[:T]         wait until the program writes mark N (needs --prof)
  sections:N[:T]     wait until N profile sections are in the file (needs --prof)
  grep:T:TEXT:FILE   wait until the host file has the text, up to T seconds
  exit[:T]           wait until the emulator ends by itself

K is a QL key: a-z 0-9 f1-f5 up down left right space enter esc tab minus equal quote
comma period slash semicolon backslash lbracket rbracket pound caps shift ctrl alt, a
code of include/qlkeys.h (0x36 or 54), or several with + (shift+a).

A step that waits for something ends with an error after T seconds (120 by default).
With --stdin the steps are read from the standard input, one in each line, and each
one is answered with "ok" or "error ...": for shell scripts, with coproc.

Exit code: 0; 1 = a step failed or timed out; 2 = wrong usage; 3 = sQLux ended early.

The program can write bytes to ROM addresses 4 to 11 while --prof is in use (see
profile_dump in the README). FILE gets, as they come:
  MARK value cycles
  DUMP value base cycles / address cycles (one line each) / END
"""

import argparse
import base64
import importlib.machinery
import importlib.util
import os
import shutil
import signal
import sys
import threading
import time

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
CHARS = {" ": "space", ".": "period", ",": "comma", "-": "minus", "_": "shift+minus",
         "=": "equal", ";": "semicolon", "/": "slash", "'": "quote", '"': "shift+quote"}
HERE = os.path.dirname(os.path.realpath(__file__))
POLL = 0.2
ALL = 0x80000


class Ended(Exception):
    """sQLux is not running any more."""


def load_launcher():
    for name in ("sqlux-mcp.py", "sqlux-mcp"):
        path = os.path.join(HERE, name)
        if os.path.exists(path):
            loader = importlib.machinery.SourceFileLoader("sqlux_mcp", path)
            module = importlib.util.module_from_spec(
                importlib.util.spec_from_loader("sqlux_mcp", loader))
            sys.dont_write_bytecode = True
            loader.exec_module(module)
            return module
    raise FileNotFoundError("sqlux-mcp.py is not next to sqlux-run.py")


def default_sqlux():
    for path in (os.environ.get("SQLUX"), os.path.join(HERE, "../build/sqlux"),
                 os.path.join(HERE, "sqlux"), shutil.which("sqlux")):
        if path and os.path.exists(path):
            return os.path.abspath(path)
    raise FileNotFoundError("sqlux not found; give it with --sqlux or SQLUX")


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


def mouse_script(text):
    """ "ms:dx,dy,buttons;..." -> [(seconds, dx, dy, buttons)]"""
    events = []
    for item in filter(None, (part.strip() for part in text.split(";"))):
        when, _, rest = item.partition(":")
        dx, dy, buttons = (int(value) for value in rest.split(","))
        events.append((int(when) / 1000, dx, dy, buttons))
    return events


class Run:
    """An emulator with its profile, AY log and mouse script in the background."""

    def __init__(self, args, sqlux=None, cwd=None, log=None, window=False,
                 prof=None, prof_lib=None, skip0=False, ay_log=None, mouse=""):
        self.mcp = load_launcher()
        self.lock = threading.Lock()
        self.stopping = threading.Event()
        self.events = threading.Condition()
        self.marks, self.sections, self.error = [], [], None
        self.skip0 = skip0
        mouse = mouse_script(mouse)
        lib = [int(value, 0) for value in prof_lib.split()] if prof_lib else []
        if len(lib) not in (0, 2):
            raise ValueError("--prof-lib needs two numbers")
        if not window:
            os.environ["SDL_VIDEODRIVER"] = "dummy"
            os.environ.setdefault("SDL_AUDIODRIVER", "dummy")
        # The launcher sends the output of sQLux to stderr
        saved = os.dup(2)
        if log:
            out = os.open(log, os.O_WRONLY | os.O_CREAT | os.O_TRUNC | os.O_APPEND, 0o666)
            os.dup2(out, 2)
            os.close(out)
        try:
            self.start = time.monotonic()
            self.emulator = self.mcp.Emulator([sqlux or default_sqlux(), *args], cwd)
        finally:
            os.dup2(saved, 2)
            os.close(saved)
        self.threads = []
        self.prof = open(prof, "w") if prof else None
        self.ay = open(ay_log, "a" if ay_log == log else "w") if ay_log else None
        try:
            if self.prof:
                self.call("profile_start", **(
                    {"lib_lo": lib[0], "lib_hi": lib[1], "lib_relative": True} if lib else {}))
            if self.ay:
                self.call("ay_log_start")
        except BaseException:
            self.close()
            raise
        if self.prof or self.ay:
            self.background(self.poll)
        if mouse:
            self.background(self.play_mouse, mouse)

    def background(self, function, *args):
        def body():
            try:
                function(*args)
            except (Ended, ValueError) as error:
                if not self.stopping.is_set():
                    with self.events:
                        self.error = error
                        self.events.notify_all()
        thread = threading.Thread(target=body, daemon=True)
        thread.start()
        self.threads.append(thread)

    def call(self, name, **args):
        """Call a tool of the MCP server."""
        with self.lock:
            try:
                return self.mcp.call_tool(self.emulator, name, args)
            except ValueError as error:
                if isinstance(error.__cause__, OSError):
                    raise Ended("sQLux ended") from error
                raise

    def data(self, name, **args):
        return base64.b64decode(self.call(name, **args)["structuredContent"]["data"])

    # Background

    def collect(self):
        if self.prof:
            got = self.call("profile_dump", top=0, section_top=ALL, clear=False,
                            take_events=True)["structuredContent"]
            if got["lost"]:
                print(f"sqlux-run: {got['lost']} marks or sections lost", file=sys.stderr)
            items = got["marks"] + got["sections"]
            for item in sorted(items, key=lambda item: item["cycles"]):
                if "entries" not in item:
                    self.prof.write(f"MARK {item['value']} {item['cycles']}\n")
                    continue
                if self.skip0 and not item["value"]:
                    continue
                rows = sorted((row["address"], row["cycles"]) for row in item["entries"])
                self.prof.write(f"DUMP {item['value']} {got['base']} {item['elapsed_cycles']}\n"
                                + "".join(f"{a} {c}\n" for a, c in rows) + "END\n")
            self.prof.flush()
            if items:
                with self.events:
                    self.marks += [item["value"] for item in got["marks"]]
                    self.sections += [item["value"] for item in got["sections"]
                                      if item["value"] or not self.skip0]
                    self.events.notify_all()
        if self.ay:
            got = self.call("ay_log_read")["structuredContent"]
            if got["lost"]:
                print(f"sqlux-run: {got['lost']} AY writes lost", file=sys.stderr)
            self.ay.write("".join(f"QS {reg} {value} {cycles}\n"
                                  for cycles, reg, value in got["writes"]))
            self.ay.flush()

    def poll(self):
        while not self.stopping.wait(POLL):
            self.collect()

    def play_mouse(self, events):
        held = 0
        for when, dx, dy, buttons in events:
            if self.stopping.wait(max(0, self.start + when - time.monotonic())):
                return
            while dx or dy:
                x, y = (max(-1000, min(1000, value)) for value in (dx, dy))
                self.call("mouse_move", dx=x, dy=y)
                dx, dy = dx - x, dy - y
            if buttons != held:
                self.call("mouse_buttons", buttons=[
                    name for name, bit in self.mcp.BUTTONS.items() if buttons & bit])
                held = buttons

    # Steps

    def alive(self):
        if self.emulator.process.poll() is not None:
            raise Ended(f"sQLux ended (code {self.emulator.process.returncode})")
        if self.error:
            raise self.error

    def wait(self, seconds):
        end = time.monotonic() + seconds
        while (left := end - time.monotonic()) > 0:
            self.alive()
            time.sleep(min(left, POLL))
        self.alive()

    def wait_for(self, ready, limit, what):
        end = time.monotonic() + limit
        with self.events:
            while not ready():
                self.alive()
                left = end - time.monotonic()
                if left <= 0:
                    raise TimeoutError(f"no {what} after {limit:g} s")
                self.events.wait(min(left, POLL))

    def down(self, name):
        for code in key_codes(name):
            self.call("key_event", code=code, pressed=True)

    def up(self, name):
        for code in reversed(key_codes(name)):
            self.call("key_event", code=code, pressed=False)

    def key(self, name, hold=0.25, gap=0.4):
        self.down(name)
        self.wait(hold)
        self.up(name)
        self.wait(gap)

    def step(self, text):
        what, _, arg = text.partition(":")
        fields = arg.split(":")
        if what == "wait":
            self.wait(float(arg))
        elif what == "until":
            self.wait(self.start + float(arg) - time.monotonic())
        elif what == "key":
            self.key(fields[0], *map(float, fields[1:3]))
        elif what == "down":
            self.down(arg)
        elif what == "up":
            self.up(arg)
        elif what == "type":
            for char in arg:
                name = CHARS.get(char, char)
                self.key("shift+" + name if name.isupper() else name, 0.1, 0.1)
        elif what == "move":
            dx, dy = map(int, arg.split(","))
            self.call("mouse_move", dx=dx, dy=dy)
        elif what == "buttons":
            self.call("mouse_buttons", buttons=[b for b in arg.split(",") if b])
        elif what == "shot":
            content = self.call("capture_screen")["content"]
            save(arg, base64.b64decode(content[0]["data"]))
        elif what == "dump":
            save(arg, self.data("read_screen_memory"))
        elif what == "mem":
            address, length, path = arg.split(":", 2)
            address, length = int(address, 0), int(length, 0)
            save(path, b"".join(
                self.data("read_memory", address=address + at, length=min(65536, length - at))
                for at in range(0, length, 65536)))
        elif what in ("mark", "sections"):
            if not self.prof:
                raise ValueError(f"{what} needs --prof")
            number, limit = int(fields[0], 0), float(fields[1]) if arg.count(":") else 120
            if what == "mark":
                self.wait_for(lambda: number in self.marks, limit, f"mark {number}")
            else:
                self.wait_for(lambda: len(self.sections) >= number, limit,
                              f"{number} sections")
        elif what == "grep":
            limit, wanted, path = arg.split(":", 2)
            self.wait_for(lambda: file_has(path, wanted), float(limit), f"{wanted!r} in {path}")
        elif what == "exit":
            try:
                self.emulator.process.wait(float(arg or 120))
            except Exception:
                raise TimeoutError("sQLux did not end") from None
        else:
            raise ValueError(f"unknown step: {text}")

    def close(self):
        """Save what is left of the profile and the log and end the emulator."""
        self.stopping.set()
        for thread in self.threads:
            thread.join()
        try:
            self.collect()
        except (Ended, ValueError):
            pass  # the emulator ended by itself
        self.emulator.close()
        for file in (self.prof, self.ay):
            if file:
                file.close()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()


def save(path, data):
    # complete or not there at all: other programs wait for the file
    with open(path + ".part", "wb") as file:
        file.write(data)
    os.replace(path + ".part", path)


def file_has(path, text):
    try:
        with open(path, "rb") as file:
            return text.encode() in file.read()
    except OSError:
        return False


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("-f", "--ini", help="configuration of sQLux")
    parser.add_argument("-x", "--arg", action="append", default=[], metavar="ARG",
                        help="another argument for sQLux: -x=--ramtop -x=640")
    parser.add_argument("--sqlux", help="emulator (default: SQLUX, or the build of this tree)")
    parser.add_argument("--cwd", help="working directory for sQLux")
    parser.add_argument("--log", help="file for the output of sQLux")
    parser.add_argument("--window", action="store_true", help="show the window, with sound")
    parser.add_argument("--prof", metavar="FILE", help="profile and marks of the program")
    parser.add_argument("--prof-lib", metavar="'LO HI'",
                        help="charge this range, from the base of the program, to its caller")
    parser.add_argument("--prof-skip0", action="store_true",
                        help="do not write the sections with value 0")
    parser.add_argument("--ay-log", metavar="FILE", help="writes to the AY (QSound, QLIONT) as "
                        "'QS register value cycles'; sQLux needs SOUND other than 0")
    parser.add_argument("--mouse", default="", metavar="'MS:DX,DY,B;...'",
                        help="mouse script: ms from the start, movement and buttons (1 left, 2 right)")
    parser.add_argument("-k", "--keep-going", action="store_true",
                        help="after a failed step do the rest, for example a last dump")
    parser.add_argument("--stdin", action="store_true", help="read the steps from stdin")
    parser.add_argument("steps", nargs="*", metavar="STEP")
    args = parser.parse_args()
    if args.stdin and args.steps:
        parser.error("--stdin and steps together")

    def ended(*_):
        raise SystemExit(1)
    signal.signal(signal.SIGTERM, ended)
    signal.signal(signal.SIGINT, ended)
    command = (["-f", args.ini] if args.ini else []) + args.arg
    try:
        run = Run(command, args.sqlux, args.cwd, args.log, args.window, args.prof,
                  args.prof_lib, args.prof_skip0, args.ay_log, args.mouse)
    except (OSError, ValueError) as error:
        parser.exit(2, f"sqlux-run: {error}\n")
    except Ended as error:
        parser.exit(3, f"sqlux-run: {error}\n")

    result = 0
    with run:
        for text in (map(str.strip, sys.stdin) if args.stdin else args.steps):
            if not text:
                continue
            code, answer = 0, "ok"
            try:
                run.step(text)
            except Ended as error:
                code, answer = 3, f"error {error}"
            except (OSError, ValueError, TypeError) as error:
                code, answer = 1, f"error {text}: {error}"
            if args.stdin:
                try:
                    print(answer, flush=True)
                except BrokenPipeError:
                    return 1
                if code == 3:
                    return code
            elif code:
                print("sqlux-run: " + answer, file=sys.stderr)
                if code == 3 or not args.keep_going:
                    return code
                result = code
    return result


if __name__ == "__main__":
    sys.exit(main())
