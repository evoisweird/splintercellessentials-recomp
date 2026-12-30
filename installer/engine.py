"""Installs Splinter Cell Essentials from the user's own disc copy: checks it, copies the
game files, recompiles the game's program for this computer, and puts the result
where the user wants it. No window here (gui.py); progress goes to a callback.

    python3 engine.py --source <disc image or folder> --dest <folder>
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
PAYLOAD = os.path.join(HERE, "payload")
NAME = "Splinter Cell Essentials"
MARKER = ".splintercell-install.json"
STAGING = ".splintercell-installing"
PROGRAM = "splintercell"                    # the missions; the menu is the other one
PROGRAMS = {"splintercell": "SPLINTERCELL.PRX", "splintercell_m": "SPLINTERCELL_M.PRX"}
FOLDERS = {"splintercell": "generated", "splintercell_m": "generated_m"}    # CMakeLists.txt
SYSTEM = "PSP_GAME/USRDIR/SYSTEM/"
# The port replaces functions by their address, so it fits these programs only.
PRX_SHA256 = {
    "SPLINTERCELL.PRX": "5b03a8042fd598452e08674f71a9b58f8ffd244ed7d90bde9601bc7a6f88a400",
    "SPLINTERCELL_M.PRX": "45dcbfa4cda7d88f6b8a1d366425d573bf4f2ed19d4dec03c4d8467d0077e945",
}
WORK_SPACE = 1 << 30                        # while compiling
MEMORY = 700                                # MB a compiler takes at most

STEPS = ["Checking your copy", "Copying the game files", "Recompiling the game",
         "Building the program", "Finishing up"]
SHARE = [0.01, 0.04, 0.08, 0.86, 0.01]                  # of the progress bar


class InstallError(Exception):
    """Something the user should read. log: whether the log would explain more."""
    def __init__(self, message, log=False):
        super().__init__(message)
        self.log = log


class Cancelled(Exception):
    pass


def cache_dir():
    base = os.environ.get("XDG_CACHE_HOME") or os.path.expanduser("~/.cache")
    return os.path.join(base, "splintercell-installer")


LOG = os.path.join(cache_dir(), "install.log")


# ── The user's copy ─────────────────────────────────────────────────────────

def disc_files():
    with open(os.path.join(HERE, "disc-files.txt"), encoding="utf-8") as f:
        rows = [line.rstrip("\n").split(" ", 2) for line in f if not line.startswith("#")]
    return {name: (int(sector), int(size)) for sector, size, name in rows}


def total_size():
    return sum(size for _, size in disc_files().values())


class DiscImage:
    """A PSP disc image: an ordinary ISO 9660 one."""
    SECTOR = 2048

    def __init__(self, path):
        self.file = None
        try:
            self.file = open(path, "rb")
            volume = self._read(16, self.SECTOR)
            if volume[:6] != b"\1CD001":
                raise InstallError(self.explain(path))
            self.entries = {}
            self._list(*self._place(volume[156:190]), "", 0)
        except (OSError, struct.error, IndexError) as e:
            self.close()
            if isinstance(e, OSError):
                raise InstallError(f"This file cannot be read: {e.strerror or e}")
            raise InstallError("This disc image is damaged.")
        except BaseException:
            self.close()
            raise

    @staticmethod
    def explain(path):
        with open(path, "rb") as f:
            head = f.read(8)
        if head[:4] in (b"PK\3\4", b"Rar!", b"7z\xbc\xaf"):
            return "This is a compressed archive. Unpack it first, then choose the .iso inside."
        if head[:4] in (b"CISO", b"ZISO", b"JISO", b"DAX\0"):
            return "This is a compressed image (CSO). Convert it to an .iso first."
        if head[:4] == b"\0PBP":
            return "This is an EBOOT.PBP. The installer needs a disc image (.iso)."
        return "This is not a PSP disc image."

    def _read(self, sector, size):
        self.file.seek(sector * self.SECTOR)
        return self.file.read(size)

    @staticmethod
    def _place(record):
        return struct.unpack_from("<I", record, 2)[0], struct.unpack_from("<I", record, 10)[0]

    def _list(self, sector, size, inside, depth):
        if depth > 8 or size > 1 << 22:
            raise InstallError("This disc image is damaged.")
        data, at = self._read(sector, size), 0
        while at < len(data):
            length = data[at]
            if not length:                          # records do not cross sectors
                at = (at // self.SECTOR + 1) * self.SECTOR
                continue
            record = data[at:at + length]
            at += length
            name = record[33:33 + record[32]]
            if name in (b"\0", b"\1"):
                continue
            name = inside + name.decode("latin-1").split(";")[0].lower()
            if record[25] & 2:
                self._list(*self._place(record), name + "/", depth + 1)
            else:
                self.entries[name] = self._place(record)

    def size(self, name):
        entry = self.entries.get(name.lower())
        return None if entry is None else entry[1]

    def ends_early(self, name):
        sector, size = self.entries[name.lower()]
        return sector * self.SECTOR + size > os.fstat(self.file.fileno()).st_size

    def chunks(self, name):
        sector, left = self.entries[name.lower()]
        at = sector * self.SECTOR
        while left:
            self.file.seek(at)
            data = self.file.read(min(1 << 20, left))
            if not data:
                raise InstallError(f"This disc image is incomplete: it ends inside {name}.")
            yield data
            at += len(data)
            left -= len(data)

    def close(self):
        if self.file:
            self.file.close()


class Folder:
    def __init__(self, path):
        self.files = {}
        folders = {os.path.dirname(name).lower() for name in disc_files()}
        try:
            self._list(path, "", folders)
        except OSError as e:
            raise InstallError(f"This folder cannot be read: {e.strerror}")

    def _list(self, path, inside, folders):
        for entry in os.scandir(path):
            name = inside + entry.name.lower()
            if entry.is_file():
                self.files[name] = entry.path
            elif entry.is_dir() and any(f == name or f.startswith(name + "/") for f in folders):
                self._list(entry.path, name + "/", folders)

    def size(self, name):
        path = self.files.get(name.lower())
        return None if path is None else os.path.getsize(path)

    def ends_early(self, _name):
        return False

    def chunks(self, name):
        with open(self.files[name.lower()], "rb") as f:
            while data := f.read(1 << 20):
                yield data

    def close(self):
        pass


def open_source(path):
    """The user's copy, checked. Raises InstallError if it will not do."""
    if not os.path.exists(path):
        raise InstallError("This file or folder does not exist.")
    source = Folder(path) if os.path.isdir(path) else DiscImage(path)
    try:
        if source.size("UMD_DATA.BIN") is None and source.size("PSP_GAME/PARAM.SFO") is None:
            raise InstallError("There is no PSP game here: this folder should hold PSP_GAME."
                               if isinstance(source, Folder) else "This is not a PSP disc image.")
        for name, wanted in PRX_SHA256.items():
            if source.size(SYSTEM + name) is None:
                raise InstallError("This is a different PSP game, not Splinter Cell Essentials.")
            digest = hashlib.sha256()
            for data in source.chunks(SYSTEM + name):
                digest.update(data)
            if digest.hexdigest() != wanted:
                raise InstallError(
                    "This is another version of Splinter Cell Essentials, or a modified or damaged "
                    "one. The installer needs the original North American disc (ULUS-10070).")
        bad = [name for name, (_, size) in disc_files().items()
               if source.size(name) != size or source.ends_early(name)]
        if bad:
            raise InstallError(f"This copy is incomplete or damaged: {len(bad)} of its files are "
                               f"missing or have the wrong size, such as {bad[0]}.")
    except OSError as e:
        source.close()
        raise InstallError(f"This copy cannot be read: {e.strerror or e}")
    except BaseException:
        source.close()
        raise
    return source


def check_source(path):
    open_source(path).close()


# ── Where to install ────────────────────────────────────────────────────────

def is_install(path):
    return os.path.isfile(os.path.join(path, MARKER))


def destination(chosen):
    try:
        return _destination(chosen)
    except OSError as e:
        raise InstallError(f"{chosen} cannot be used: {e.strerror or e}")


def _destination(chosen):
    """(folder to install in, whether that updates an earlier install). A folder
    with other things in it gets a folder of the game's own inside it."""
    path = os.path.abspath(os.path.expanduser(chosen))
    for _ in range(2):
        if is_install(path):
            return path, True
        if not os.path.lexists(path) or (os.path.isdir(path) and
                                         not set(os.listdir(path)) - {STAGING}):
            return path, False
        if not os.path.isdir(path):
            raise InstallError(f"{path} is a file, not a folder.")
        path = os.path.join(path, NAME)
    raise InstallError(f"{os.path.dirname(path)} already holds other files. Choose another folder.")


def _existing(path):
    while not os.path.isdir(path):
        if os.path.lexists(path):
            raise InstallError(f"{path} is a file, not a folder.")
        path = os.path.dirname(path)
    return path


def check_destination(path):
    base = _existing(path)
    if not os.access(base, os.W_OK | os.X_OK):
        raise InstallError(f"You may not write to {base}. Choose another folder.")
    need = total_size() + (160 << 20)
    os.makedirs(cache_dir(), exist_ok=True)
    places = [(base, need), (cache_dir(), WORK_SPACE)]
    if os.stat(base).st_dev == os.stat(cache_dir()).st_dev:
        places = [(base, need + WORK_SPACE)]
    for place, size in places:
        if shutil.disk_usage(place).free < size:
            raise InstallError(f"There is not enough free space in {place}: "
                               f"{size / (1 << 30):.1f} GB is needed.")


# ── What this computer needs for compiling ──────────────────────────────────

def _runs(*argv, text=None):
    try:
        return subprocess.run(argv, input=text, text=True, stdout=subprocess.DEVNULL,
                              stderr=subprocess.DEVNULL).returncode == 0
    except OSError:
        return False


def _has(*modules):
    return lambda: _runs("pkg-config", "--exists", *modules)


FFMPEG = ["libavcodec", "libavformat", "libavutil", "libswresample", "libswscale"]
_rpm = " ".join(f"pkgconfig({m})" for m in FFMPEG)

# what, how to tell, and its package for dnf / zypper / apt / pacman
NEEDS = [
    ("C++ compiler",
     lambda: _runs("g++", "-std=c++20", "-fsyntax-only", "-x", "c++", "-",
                   text="#include <bit>\n#include <span>\nint main() {}\n"),
     "gcc-c++", "gcc-c++", "g++ libc6-dev", "gcc"),
    ("CMake", lambda: _runs("cmake", "--version"), "cmake", "cmake", "cmake", "cmake"),
    ("Ninja", lambda: _runs("ninja", "--version"), "ninja-build", "ninja", "ninja-build", "ninja"),
    ("pkg-config", lambda: _runs("pkg-config", "--version"),
     "pkgconf-pkg-config", "pkgconf-pkg-config", "pkg-config", "pkgconf"),
    ("SDL 2", _has("sdl2"), "pkgconfig(sdl2)", "pkgconfig(sdl2)", "libsdl2-dev", "sdl2-compat"),
    ("FFmpeg", _has(*FFMPEG), _rpm, _rpm, " ".join(m + "-dev" for m in FFMPEG), "ffmpeg"),
    ("OpenGL headers", lambda: _runs("gcc", "-E", "-", text="#include <GL/glcorearb.h>\n"),
     "pkgconfig(gl)", "Mesa-libGL-devel", "libgl-dev", "libglvnd"),
]


def missing_parts():
    return [need for need in NEEDS if not need[1]()]


def install_command(missing):
    """The command that installs them, to be run as administrator, or None."""
    if os.path.exists("/run/ostree-booted"):
        return None                         # the system is an image: dnf cannot
    for at, tool, argv in ((2, "dnf", ["install", "-y"]),
                           (3, "zypper", ["--non-interactive", "install"]),
                           (4, "apt-get", ["install", "-y"]),
                           (5, "pacman", ["-S", "--needed", "--noconfirm"])):
        if shutil.which(tool):
            return [shutil.which(tool), *argv, *(p for need in missing for p in need[at].split())]
    return None


def check_computer():
    if os.uname().machine != "x86_64":
        raise InstallError("This port runs on 64-bit Intel and AMD processors only.")
    missing = missing_parts()
    if missing:
        raise InstallError("Some parts needed for building are missing: "
                           + ", ".join(need[0] for need in missing) + ".")


# ── Installing ──────────────────────────────────────────────────────────────

class Install:
    """report(step, fraction of the whole, detail) is called from run()'s thread."""
    def __init__(self, source, dest, menu_entry=True, report=lambda *a: None):
        self.source_path, self.report, self.menu_entry = source, report, menu_entry
        self.dest, self.updating = destination(dest)
        self.stage = os.path.join(self.dest, STAGING)
        self.step, self.shown = 0, 0.0
        self.process, self.stopped = None, threading.Event()
        self.lock = threading.Lock()

    def cancel(self):
        """from any thread"""
        self.stopped.set()
        with self.lock:
            if self.process:
                self._kill(signal.SIGTERM)

    def _kill(self, sig):
        try:
            os.killpg(self.process.pid, sig)
        except ProcessLookupError:
            pass

    def _check(self):
        if self.stopped.is_set():
            raise Cancelled()

    def _progress(self, part, detail=""):
        self._check()
        part = min(max(part, 0.0), 1.0)
        self.shown = max(self.shown, sum(SHARE[:self.step]) + SHARE[self.step] * part)
        self.report(self.step, self.shown, detail)

    def _begin(self, step):
        self.step = step
        print(f"\n===== {STEPS[step]}", file=self.log, flush=True)
        self._progress(0)

    def _run(self, argv, cwd, line=None, tick=None, env=None):
        """line(text) for every line it prints; tick(seconds) a few times a second"""
        print("$ " + " ".join(argv), file=self.log, flush=True)
        with self.lock:
            self._check()
            self.process = subprocess.Popen(
                argv, cwd=cwd, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT, text=True, errors="replace", start_new_session=True)
        process, done = self.process, threading.Event()

        def read():
            for text in process.stdout:
                self.log.write(text)
                if line:
                    line(text)
            done.set()

        reader = threading.Thread(target=read, daemon=True)
        reader.start()
        start = time.monotonic()
        try:
            while not done.wait(0.2):
                self._check()
                if tick:
                    tick(time.monotonic() - start)
            code = process.wait()
        except BaseException:
            self._kill(signal.SIGTERM)
            try:
                process.wait(3)
            except subprocess.TimeoutExpired:
                self._kill(signal.SIGKILL)
                process.wait()
            raise
        finally:
            reader.join(2)
            with self.lock:
                self.process = None
        self.log.flush()
        self._check()
        if code:
            raise InstallError(f"{STEPS[self.step]} failed.", log=True)

    # The steps

    def _copy_game(self, source):
        files, done = disc_files(), 0
        total = total_size()
        for name in files:
            path = os.path.join(self.stage, "game", *name.split("/"))
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "wb") as out:
                for data in source.chunks(name):
                    out.write(data)
                    done += len(data)
                    self._progress(done / total, name)
        # The game also reads the disc by sector: this says which file is where.
        with open(os.path.join(self.stage, "game", "files.tsv"), "w", encoding="utf-8") as out:
            for name, (sector, size) in files.items():
                out.write(f"{sector}\t{size}\t{name}\n")

    def _ninja(self, build, targets, progress):
        jobs = os.cpu_count() or 1
        try:                                # a compiler takes up to MEMORY MB
            with open("/proc/meminfo") as f:
                free = int(re.search(r"MemAvailable:\s*(\d+)", f.read())[1]) >> 10
            jobs = max(1, min(jobs, free // MEMORY))
        except (OSError, TypeError):
            pass
        counted = [0, 1]

        def line(text):
            if m := re.match(r"\[(\d+)/(\d+)\]", text):
                counted[:] = int(m[1]), int(m[2])

        self._run(["ninja", "-C", build, f"-j{jobs}", *targets], build, line=line,
                  tick=lambda t: progress(*counted))

    def _recompile(self, work):
        """Builds PSPRecomp, which then turns the game's two programs into C++."""
        build = os.path.join(work, "translator")
        self._run(["cmake", "-S", os.path.join(work, "tools", "PSPRecomp"), "-B", build,
                   "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", "-DPSPRECOMP_PROFILE=",
                   "-DPSPRECOMP_BUILD_TESTS=OFF"], work)
        self._ninja(build, ["psp_recomp"], lambda n, of: self._progress(
            0.6 * n / of, "Preparing the translator"))
        for i, program in enumerate(PROGRAMS):
            self._progress(0.6 + 0.2 * i, "Translating " + PROGRAMS[program])
            generated = os.path.join(work, FOLDERS[program])
            os.mkdir(generated)
            self._run([os.path.join(build, "psp_recomp"),
                       os.path.join(self.stage, "game", *SYSTEM.split("/"), PROGRAMS[program]),
                       "--auto", generated, "0x08804000", "0x4000"], work)
        self._progress(1.0)

    def _compile(self, work):
        build = os.path.join(work, "build")
        self._run(["cmake", "-S", work, "-B", build, "-G", "Ninja",
                   "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_EXE_LINKER_FLAGS=-s",
                   "-DCMAKE_CXX_FLAGS="], work)
        self._ninja(build, PROGRAMS, lambda n, of: self._progress(
            n / of, f"Part {n} of {of}" if n else ""))
        for program in PROGRAMS:
            shutil.copy2(os.path.join(build, program), self.stage)

    def _finish(self):
        shutil.copy(os.path.join(HERE, "icon.svg"), self.stage)
        for name in ("play.sh", "play2.sh"):
            shutil.copy(os.path.join(HERE, name), self.stage)
        shutil.copytree(os.path.join(PAYLOAD, "licenses"), os.path.join(self.stage, "licenses"))
        with open(os.path.join(self.stage, MARKER), "w") as f:
            json.dump({"name": NAME, "version": 1, "installed": time.strftime("%Y-%m-%d")}, f)
        self._check()
        # From here on it is only renaming: no more cancelling. host/ holds the player's
        # saves and settings, so only the port's own file in it is replaced.
        os.makedirs(os.path.join(self.dest, "host"), exist_ok=True)
        shutil.copy(os.path.join(PAYLOAD, "host", "VCSNative.ini"), os.path.join(self.dest, "host"))
        old = os.path.join(self.stage, "replaced")
        os.mkdir(old)
        for name in sorted(set(os.listdir(self.stage)) - {"replaced"}):
            here = os.path.join(self.dest, name)
            if os.path.lexists(here):
                os.rename(here, os.path.join(old, name))
            os.rename(os.path.join(self.stage, name), here)
        shutil.rmtree(self.stage, ignore_errors=True)
        if self.menu_entry:
            write_menu_entry(self.dest)

    def run(self):
        os.makedirs(cache_dir(), exist_ok=True)
        work, made, source = None, [], None
        with open(LOG, "w", encoding="utf-8") as self.log:
            try:
                self._begin(0)
                check_computer()
                source = open_source(self.source_path)
                check_destination(self.dest)
                path = self.dest
                while not os.path.isdir(path):      # folders to take away again
                    made.append(path)
                    path = os.path.dirname(path)
                shutil.rmtree(self.stage, ignore_errors=True)
                os.makedirs(self.stage)
                work = tempfile.mkdtemp(prefix="build-", dir=cache_dir())
                self._begin(1)
                self._copy_game(source)
                for name in ("CMakeLists.txt", "host", "tools"):
                    here = os.path.join(PAYLOAD, name)
                    (shutil.copytree if os.path.isdir(here) else shutil.copy)(
                        here, os.path.join(work, name))
                for step, do in ((2, self._recompile), (3, self._compile)):
                    self._begin(step)
                    do(work)
                self._begin(4)
                self._finish()
                self.shown = 1.0
                self.report(4, 1.0, "")
                print("\nInstalled in " + self.dest, file=self.log)
            except BaseException as e:
                print(f"\n{type(e).__name__}: {e}", file=self.log)
                shutil.rmtree(self.stage, ignore_errors=True)
                for path in made:
                    try:
                        os.rmdir(path)
                    except OSError:
                        break
                if isinstance(e, OSError):
                    raise InstallError(f"{STEPS[self.step]} failed: {e.strerror or e}", log=True)
                raise
            finally:
                if source:
                    source.close()
                if work:
                    shutil.rmtree(work, ignore_errors=True)
        return self.dest


def play_command(dest):
    return [os.path.join(dest, "play.sh")]


def write_menu_entry(dest):
    def quoted(text):                       # both rules of the desktop entry format
        text = re.sub(r'(["`$\\])', r"\\\1", text).replace("%", "%%")
        return '"' + text.replace("\\", "\\\\") + '"'

    def plain(text):
        return text.replace("\\", "\\\\")

    command = play_command(dest)
    if "%" in command[0]:                   # GLib looks for the program without undoing %%
        command.insert(0, "env")
    base = os.environ.get("XDG_DATA_HOME") or os.path.expanduser("~/.local/share")
    folder = os.path.join(base, "applications")
    os.makedirs(folder, exist_ok=True)
    with open(os.path.join(folder, PROGRAM + ".desktop"), "w", encoding="utf-8") as f:
        f.write("[Desktop Entry]\nType=Application\n"
                f"Name={NAME}\nComment=Recompiled for Linux from your own copy\n"
                f"Exec={' '.join(map(quoted, command))}\n"
                f"Path={plain(dest)}\nIcon={plain(os.path.join(dest, 'icon.svg'))}\n"
                f"Terminal=false\nCategories=Game;ActionGame;\nStartupWMClass={PROGRAM}\n")
    if shutil.which("update-desktop-database"):
        _runs("update-desktop-database", folder)


def main():
    p = argparse.ArgumentParser(description="Install Splinter Cell Essentials from your own copy.")
    p.add_argument("--source", required=True, help="disc image (.iso) or folder with its files")
    p.add_argument("--dest", required=True, help="folder to install in")
    p.add_argument("--no-menu-entry", action="store_true")
    a = p.parse_args()
    last = [None]

    def report(step, fraction, detail):
        now = step, int(fraction * 20)
        if now != last[0]:
            last[0] = now
            print(f"{fraction * 100:3.0f}%  {STEPS[step]}  {detail}", flush=True)

    try:
        dest = Install(a.source, a.dest, not a.no_menu_entry, report).run()
    except (InstallError, Cancelled, KeyboardInterrupt) as e:
        text = str(e) if isinstance(e, InstallError) else "Cancelled."
        sys.exit(text + (f"\nSee {LOG}" if getattr(e, "log", False) else ""))
    print(f"Installed in {dest}")


if __name__ == "__main__":
    main()
