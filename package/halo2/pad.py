#!/usr/bin/env python3
"""Prints the SDL mapping (SDL_GAMECONTROLLERCONFIG) of an H700 handheld's own controls, by place: SDL's "a" is the bottom one of
the four face buttons, whatever is printed on it.

All these handhelds' kernels give the buttons the same codes. The mapping numbers them as SDL's own source does, which the games
bring with them; a firmware's SDL, and with it the mapping a launcher is given, may count differently. Where the handheld is
another one, the mapping the launcher was given is printed as it is.

With --steer-with-pad a handheld without analog sticks (ANALOG_STICKS=0, or none among its axes) has its D-pad as the left stick.
"""

import os
import struct
import sys

INPUTS = "/sys/class/input"
BUTTONS = {
    "a": 305, "b": 304, "x": 306, "y": 307, "leftshoulder": 308, "rightshoulder": 309, "back": 310, "start": 311, "guide": 312,
    "leftstick": 313, "lefttrigger": 314, "righttrigger": 315, "rightstick": 316,
}
NEEDED = set(range(304, 313)) | {314, 315}
STICKS = ("leftx", "lefty", "rightx", "righty")
PAD = {"dpup": "h0.1", "dpright": "h0.2", "dpdown": "h0.4", "dpleft": "h0.8"}
PAD_AS_STICK = {"-lefty": "h0.1", "+leftx": "h0.2", "+lefty": "h0.4", "-leftx": "h0.8"}
FIRST_BUTTON = 288    # (SDL counts from here, and what is below at the end)
HATS = range(16, 24)
DPAD = {16, 17}
BITS = struct.calcsize("l") * 8    # the kernel's words as this Python sees them


def text(path):
    try:
        with open(path, encoding="utf-8", errors="replace") as file:
            return file.read().strip()
    except OSError:
        return ""


def codes(device, kind):
    """The codes a device has, from its bitmap: words, the highest first."""
    words = text(f"{device}/capabilities/{kind}").split()
    return [index * BITS + bit for index, word in enumerate(reversed(words)) for bit in range(BITS) if int(word, 16) >> bit & 1]


def built_in():
    """The handheld's own controls: on the chip's own pins (bus 0x19), where no controller of another player is."""
    for name in sorted(name for name in os.listdir(INPUTS) if name.startswith("event")):
        device = f"{INPUTS}/{name}/device"
        if text(f"{device}/id/bustype") == "0019" and NEEDED <= set(codes(device, "key")) and DPAD <= set(codes(device, "abs")):
            return device
    return None


def mapping(device, steer_with_pad):
    keys = codes(device, "key")
    order = [code for code in keys if code >= FIRST_BUTTON] + [code for code in keys if code < FIRST_BUTTON]
    fields = {name: f"b{order.index(code)}" for name, code in BUTTONS.items() if code in order}
    axes = [code for code in codes(device, "abs") if code not in HATS]
    if steer_with_pad and (os.environ.get("ANALOG_STICKS") == "0" or len(axes) < 2):
        fields.update(PAD_AS_STICK)
    else:
        fields.update(PAD)
        fields.update({name: f"a{index}" for index, name in enumerate(STICKS[:len(axes)])})
    # (bus, maker, product and version, the low byte first, each with two bytes of nothing behind it)
    numbers = [text(f"{device}/id/{name}") for name in ("bustype", "vendor", "product", "version")]
    guid = "".join(number[2:] + number[:2] + "0000" for number in numbers)
    return ",".join([guid, text(f"{device}/name"), *(f"{name}:{source}" for name, source in fields.items()), "platform:Linux", ""])


def main():
    device = built_in()
    if device:
        print(mapping(device, "--steer-with-pad" in sys.argv))
    else:
        print(os.environ.get("SDL_GAMECONTROLLERCONFIG", ""))


main()
