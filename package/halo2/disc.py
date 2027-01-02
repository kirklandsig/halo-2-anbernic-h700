#!/usr/bin/env python3
"""Copies what the port needs out of an Xbox disc image of Halo 2 (an XISO, or a full disc image):

    disc.py [--screen] <destination folder> <disc image ...>

That is the game's executable, which the port reads some of its tables from, and the maps folder with the fonts:
3.9 GB. Of several images the first that is Halo 2 is taken. It reads the Xbox file system (XDVDFS) with Python's standard library only, so that it runs on the handheld.
The disc image is only read. What a copy of the same image that was stopped finished is kept. With --screen it shows
its progress, and what went wrong, on the handheld's screen (screen.py).
"""

import hashlib
import os
import re
import shutil
import struct
import sys

SECTOR = 2048
MAGIC = b"MICROSOFT*XBOX*MEDIA"
# where the game's file system starts: an XISO, then the full disc images of the first Xbox discs and of later ones
PARTITIONS = [0, 0x18300000, 0xFD90000, 0x2080000]
CHUNK = 4 * 1024 * 1024
# a file's name as the disc gives it: a plain name, never a path (a name from the image must not reach outside)
NAME = re.compile(r"[A-Za-z0-9_][A-Za-z0-9_.-]{0,63}")
EXECUTABLE = "default.xbe"
# the retail disc's: the port is made for exactly this version
EXECUTABLE_SHA256 = "03215919bb7163259257d361f4c7bf802a7ab12aa85e2689436369b5c427935d"
REQUIRED = {"maps/mainmenu.map", "maps/shared.map", "maps/single_player_shared.map", "maps/00a_introduction.map",
            "maps/fonts/font_table.txt"}
# the last file to be copied: the launcher takes it as the sign that everything is there
LAST = "maps/mainmenu.map"
# a folder's listing larger than any of the game's disc's
DIRECTORY_LIMIT = 1024 * 1024
# the room to leave on the card besides: saved games and finished shaders
SPARE = 200 * 1024 * 1024
INCOMPLETE = "The disc image is incomplete: it ends too soon. Copy it to the SD card again."
# while files are copied: which image they come from, then each file once it is whole
MARKER = ".copying"


class Failure(Exception):
    """what went wrong, in words for the player; near: how close a file is to the disc image that is needed (of several, the
    player hears about the closest)"""

    def __init__(self, text, near=3):
        super().__init__(text)
        self.near = near


def log(text):
    """a line of the launcher's log, if it can be written (a full card must not keep the screen from saying so)"""
    try:
        print(text, flush=True)
    except OSError:
        pass


class Image:
    def __init__(self, file):
        self.file = file
        self.base = next((base for base in PARTITIONS if self.read(base + 32 * SECTOR, len(MAGIC)) == MAGIC), None)
        if self.base is None:
            raise Failure("This file is not an Xbox disc image. The port needs the disc image of the Xbox game (an .iso "
                          "file): the PC version's files do not work.", 0)
        file.seek(0, os.SEEK_END)
        self.size = file.tell()
        descriptor = self.read(self.base + 32 * SECTOR + len(MAGIC), 16)
        if len(descriptor) < 16:
            raise Failure(INCOMPLETE)
        # (the root folder, and when the image was mastered)
        self.root_sector, self.root_size, self.created = struct.unpack("<IIQ", descriptor)

    def read(self, offset, size):
        self.file.seek(offset)
        return self.file.read(size)

    def folder(self, sector, size):
        """the entries of a folder: name -> (sector, size, is it a folder)"""
        if size > DIRECTORY_LIMIT:
            raise Failure("The disc image is damaged: a folder in it is far larger than the game's. Copy it to the SD "
                          "card again.")
        data = self.read(self.base + sector * SECTOR, size)
        if len(data) < size:
            raise Failure(INCOMPLETE)
        entries, pending, seen = {}, [0], set()
        while pending:
            offset = pending.pop()
            if offset in seen or offset + 14 > len(data):
                continue
            seen.add(offset)
            left, right, start, length, attributes, name_length = struct.unpack_from("<HHIIBB", data, offset)
            if left == 0xFFFF and right == 0xFFFF:
                continue
            name = data[offset + 14:offset + 14 + name_length].decode("latin-1")
            entries[name] = (start, length, bool(attributes & 0x10))
            pending += [branch * 4 for branch in (left, right) if branch]
        return entries

    def files(self, path, sector, size, depth=0):
        """every file under a folder: path -> (offset in the image, size)"""
        found = {}
        for name, (start, length, is_folder) in self.folder(sector, size).items():
            if not NAME.fullmatch(name):
                raise Failure(f"The disc image has a file with an unexpected name in {path}: {name!r}.")
            if is_folder:
                if depth < 4 and length:
                    found.update(self.files(f"{path}/{name}", start, length, depth + 1))
                continue
            offset = self.base + start * SECTOR
            if offset + length > self.size:
                raise Failure(INCOMPLETE)
            found[f"{path}/{name}"] = (offset, length)
        return found


def wanted(image):
    root = {name.lower(): entry for name, entry in image.folder(image.root_sector, image.root_size).items()}
    maps, executable = root.get("maps"), root.get(EXECUTABLE)
    if not maps or not maps[2] or not executable or executable[2]:
        raise Failure("This is the disc image of another Xbox game.", 1)
    files = image.files("maps", maps[0], maps[1])
    if not REQUIRED <= {name.lower() for name, (_, length) in files.items() if length}:
        raise Failure("This Xbox disc image is not a whole copy of Halo 2: maps are missing.")
    offset, length = image.base + executable[0] * SECTOR, executable[1]
    if offset + length > image.size:
        raise Failure(INCOMPLETE)
    if hashlib.sha256(image.read(offset, length)).hexdigest() != EXECUTABLE_SHA256:
        raise Failure("This is another version of Halo 2 than the one the port was made for, the retail disc of 2004. "
                      "A disc whose default.xbe was changed (a mod) does not work either.", 2)
    files[EXECUTABLE] = (offset, length)
    return files


def problem(path):
    """what is wrong with a disc image, or nothing"""
    try:
        with open(path, "rb") as file:
            wanted(Image(file))
    except Failure as failure:
        return failure
    except OSError as error:
        return Failure(f"It cannot be read: {error.strerror or error}.")
    return None


def copy(image_path, destination, progress):
    """progress is given the fraction copied as the copy goes"""
    with open(image_path, "rb") as file:
        image = Image(file)
        files = wanted(image)
        if os.path.islink(destination):
            raise Failure("The folder for the game's files is a link: remove it, then start Halo 2 again.")
        os.makedirs(destination, exist_ok=True)

        # what a copy of this image that was stopped finished: each file is written whole under another name first and
        # then named in the marker; with another image's marker, or none, none counts as finished
        marker = os.path.join(destination, MARKER)
        identity = f"{image.size} {image.base} {image.created} {image.root_sector}"
        try:
            with open(marker, errors="replace") as mark:
                lines = mark.read().splitlines()
        except OSError:
            lines = []
        finished = set(lines[1:]) if lines[:1] == [identity] else set()
        kept, pending = [], []
        for name, (offset, length) in files.items():
            path = os.path.join(destination, name)
            if os.path.lexists(path + ".part"):
                os.remove(path + ".part")
            whole = name in finished and os.path.isfile(path) and os.path.getsize(path) == length
            (kept if whole else pending).append(name)
        # (whole or not at all: a marker cut short would forget what is there)
        with open(marker + ".new", "w") as mark:
            mark.write("".join(f"{line}\n" for line in [identity] + kept))
            mark.flush()
            os.fsync(mark.fileno())
        os.replace(marker + ".new", marker)
        os.sync()

        total = sum(length for _, length in files.values()) or 1
        left = sum(files[name][1] for name in pending)
        # (what is copied again replaces what is there)
        there = [os.path.join(destination, name) for name in pending]
        free = shutil.disk_usage(destination).free + sum(os.path.getsize(path) for path in there if os.path.isfile(path))
        if left + SPARE > free:
            raise Failure(f"There is not enough free space on the SD card: Halo 2 needs {(left + SPARE) >> 20} MB, and "
                          f"{free >> 20} MB are free.")
        done = total - left
        progress(done / total)
        for name in sorted(pending, key=lambda name: (name.lower() == LAST, name)):
            offset, length = files[name]
            path = os.path.join(destination, name)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            log(f"{done * 100 // total:3d}% {name}")
            file.seek(offset)
            # (a new file, not through a link left where it goes)
            with os.fdopen(os.open(path + ".part", os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o644), "wb") as output:
                remaining = length
                while remaining:
                    block = file.read(min(CHUNK, remaining))
                    if not block:
                        raise Failure(INCOMPLETE)
                    output.write(block)
                    remaining -= len(block)
                    done += len(block)
                    progress(done / total)
                # (on the card, before it counts as finished: the handheld may be switched off at any time)
                output.flush()
                os.fsync(output.fileno())
            os.replace(path + ".part", path)
            with open(marker, "a") as mark:
                mark.write(f"{name}\n")
        os.sync()
        os.remove(marker)
        os.sync()
        log(f"100% {len(files)} files")


def main():
    arguments = sys.argv[1:]
    screen = None
    if arguments[:1] == ["--screen"]:
        import screen as screens
        arguments = arguments[1:]
        screen = screens.open_screen()
    if len(arguments) < 2:
        raise SystemExit(f"usage: {sys.argv[0]} [--screen] <destination folder> <disc image ...>")
    destination, images = arguments[0], arguments[1:]
    shown = None

    def progress(fraction):
        nonlocal shown
        if screen and int(fraction * 100) != shown:
            shown = int(fraction * 100)
            screen.progress(fraction)

    # (another game's image may lie beside it)
    problems = {}
    try:
        for image in images:
            problems[image] = problem(image)
            if not problems[image]:
                break
            if len(images) > 1:
                log(f"{os.path.basename(image)}: {problems[image]}")
        else:
            closest = max(problems, key=lambda path: problems[path].near)
            raise Failure(f"{os.path.basename(closest)}: {problems[closest]}")
        if screen:
            screen.show("Preparing Halo 2", "Copying the game's files out of your disc image. This happens once and takes "
                        "about a quarter of an hour: keep the handheld on.", 0.0)
        copy(image, destination, progress)
    except (Failure, OSError) as error:
        message = str(error) if isinstance(error, Failure) else f"Copying the files failed: {error.strerror or error}."
        # (the screen first: the log can be what a full card cannot take)
        if screen:
            screen.show("Halo 2 could not start", f"{message}\n\nPress a button to go back.")
        try:
            print(message, file=sys.stderr, flush=True)
        except OSError:
            pass
        if screen:
            screens.wait_for_button(60)
        sys.exit(1)


if __name__ == "__main__":
    main()
