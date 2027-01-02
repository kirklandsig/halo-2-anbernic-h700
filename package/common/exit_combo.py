"""exit_combo.py <pid>: ends the game (SIGTERM) when FN (Menu) and Start are held together on the handheld's own
controls; exits by itself when the game does."""
import fcntl
import os
import select
import signal
import struct
import sys
import time

BTN_START, BTN_FN = 311, 312   # of the H700 handhelds' driver
DPAD = (16, 17)                # its axes
EV_KEY = 1
EVENT = struct.Struct("llHHi")
BITS = struct.calcsize("l") * 8   # the kernel's words as this Python sees them
KEYS = 96   # bytes for the state of all keys, a bit each
EVIOCGKEY = 0x80004518 | KEYS << 16
INPUTS = "/sys/class/input"
PATIENCE = 25   # seconds a game may take to end by itself: it may be saving


def text(path):
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            return f.read().strip()
    except OSError:
        return ""


def has(event, kind, codes):
    """Whether the device has all of these, from its bitmap: words, the highest first."""
    words = [int(w, 16) for w in text(f"{INPUTS}/{event}/device/capabilities/{kind}").split()][::-1]
    return all(code // BITS < len(words) and words[code // BITS] >> code % BITS & 1 for code in codes)


def controller():
    """The built-in controls' event device. They are on the chip's own pins (bus 0x19, a "gpio-keys" device), which no
    controller of another player is. Of several the one with the D-pad is meant, as in pad.py."""
    built_in, found = [], []
    for event in sorted((n for n in os.listdir(INPUTS) if n.startswith("event")), key=lambda n: int(n[5:])):
        if not has(event, "key", (BTN_START, BTN_FN)):
            continue
        place = os.path.realpath(f"{INPUTS}/{event}/device")
        if "gpio" in place or text(f"{INPUTS}/{event}/device/id/bustype") == "0019":
            built_in.append((not has(event, "abs", DPAD), len(built_in), f"/dev/input/{event}"))
        elif "/usb" not in place and "bluetooth" not in place and "/virtual/" not in place:
            found.append(f"/dev/input/{event}")
    return min(built_in)[2] if built_in else found[0] if found else None


def held(device):
    """Whether both are down now. The kernel is asked: added up from the events, a release that was lost while nobody read
    them (the sticks send many) would leave FN held, and Start alone would quit the game."""
    state = bytearray(KEYS)
    fcntl.ioctl(device, EVIOCGKEY, state)
    return all(state[code // 8] >> code % 8 & 1 for code in (BTN_START, BTN_FN))


def end(pid):
    """Games take SIGTERM as a normal end. One that hangs is stopped after a while: nothing else would bring the menu back."""
    os.kill(pid, signal.SIGTERM)
    for _ in range(PATIENCE):
        time.sleep(1)
        os.kill(pid, 0)
    os.kill(pid, signal.SIGKILL)


def main():
    pid = int(sys.argv[1])
    path = controller()
    if path is None:
        print("exit_combo: no built-in controls found, FN + Start will not quit the game")
        return
    device = os.open(path, os.O_RDONLY | os.O_NONBLOCK)
    try:
        while True:
            os.kill(pid, 0)
            ready, _, _ = select.select([device], [], [], 1.0)
            if not ready:
                continue
            try:
                data = os.read(device, EVENT.size * 64)
            except BlockingIOError:
                continue
            events = EVENT.iter_unpack(data[:len(data) - len(data) % EVENT.size])
            if any(kind == EV_KEY and value and code in (BTN_START, BTN_FN) for _, _, kind, code, value in events) and held(device):
                end(pid)
                return
    except ProcessLookupError:
        pass    # the game has ended


main()
