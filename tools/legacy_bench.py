"""Legacy baseline microbenchmarks against the Python reference project.

Read-only helper used to produce docs/baseline.md. It never modifies
D:\\project\\hail-hydra. Run with the Python that has OpenCV/numpy available
(the reference project ships them next to bot.py):

    python tools\\legacy_bench.py transport --serial 127.0.0.1:16384
    python tools\\legacy_bench.py vision --image screenshots\\<file>.png
    python tools\\legacy_bench.py ocr --image screenshots\\<file>.png
"""

from __future__ import annotations

import argparse
import os
import socket
import statistics
import subprocess
import sys
import time
from pathlib import Path

REF_ROOT = Path(r"D:\project\hail-hydra")
ADB = Path(r"C:\Program Files\Netease\MuMuPlayer\nx_main\adb.exe")


def _stats(samples_ms: list[float]) -> str:
    s = sorted(samples_ms)
    return (
        f"median={statistics.median(s):.1f}ms "
        f"p95={s[min(len(s) - 1, int(len(s) * 0.95))]:.1f}ms "
        f"mean={statistics.mean(s):.1f}ms n={len(s)}"
    )


def _read_exact(sock: socket.socket, n: int) -> bytes:
    buf = bytearray()
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            break
        buf.extend(chunk)
    return bytes(buf)


def _service_status(sock: socket.socket) -> str:
    status = _read_exact(sock, 4).decode("ascii", "replace")
    if status == "FAIL":
        length = int(_read_exact(sock, 4).decode("ascii"), 16)
        msg = _read_exact(sock, length).decode("utf-8", "replace")
        raise RuntimeError(f"adb FAIL: {msg}")
    return status


def _send_request(sock: socket.socket, text: str) -> None:
    payload = text.encode("utf-8")
    sock.sendall(f"{len(payload):04x}".encode("ascii") + payload)


def _socket_command(host: str, port: int, serial: str, service: str) -> bytes:
    with socket.create_connection((host, port), timeout=20) as sock:
        _send_request(sock, f"host:transport:{serial}")
        _service_status(sock)
        _send_request(sock, service)
        _service_status(sock)
        chunks: list[bytes] = []
        while True:
            chunk = sock.recv(1 << 20)
            if not chunk:
                break
            chunks.append(chunk)
        return b"".join(chunks)


def _spawn_adb(serial: str, args: list[str], binary: bool = False) -> bytes:
    proc = subprocess.run(
        [str(ADB), "-s", serial, *args],
        capture_output=True,
        timeout=30,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
    )
    if proc.returncode != 0:
        raise RuntimeError(proc.stderr.decode("utf-8", "replace"))
    return proc.stdout if binary else proc.stdout


def bench_transport(serial: str, n: int) -> None:
    server_port = int(os.environ.get("ANDROID_ADB_SERVER_PORT", "5037"))
    # Warm up both paths.
    _spawn_adb(serial, ["shell", "echo hi"])
    _socket_command("127.0.0.1", server_port, serial, "shell:echo hi")

    t_spawn, t_sock = [], []
    for _ in range(n):
        t0 = time.perf_counter()
        _spawn_adb(serial, ["shell", "echo hi"])
        t_spawn.append((time.perf_counter() - t0) * 1000)
        t0 = time.perf_counter()
        _socket_command("127.0.0.1", server_port, serial, "shell:echo hi")
        t_sock.append((time.perf_counter() - t0) * 1000)
    print("shell echo  spawn:", _stats(t_spawn))
    print("shell echo socket:", _stats(t_sock))

    fg = "shell:dumpsys window | grep -E 'mCurrentFocus|mFocusedApp' | head -n 4"
    t_spawn, t_sock = [], []
    for _ in range(max(5, n // 2)):
        t0 = time.perf_counter()
        _spawn_adb(serial, ["shell", "dumpsys window | grep -E 'mCurrentFocus|mFocusedApp' | head -n 4"])
        t_spawn.append((time.perf_counter() - t0) * 1000)
        t0 = time.perf_counter()
        _socket_command("127.0.0.1", server_port, serial, fg)
        t_sock.append((time.perf_counter() - t0) * 1000)
    print("foreground  spawn:", _stats(t_spawn))
    print("foreground socket:", _stats(t_sock))

    t_spawn, t_sock, sizes = [], [], []
    for _ in range(max(5, n // 3)):
        t0 = time.perf_counter()
        raw1 = _spawn_adb(serial, ["exec-out", "screencap"], binary=True)
        t_spawn.append((time.perf_counter() - t0) * 1000)
        t0 = time.perf_counter()
        raw2 = _socket_command("127.0.0.1", server_port, serial, "exec:screencap")
        t_sock.append((time.perf_counter() - t0) * 1000)
        sizes.append((len(raw1), len(raw2)))
    print("screencap raw spawn:", _stats(t_spawn), "size", sizes[-1][0])
    print("screencap raw socket:", _stats(t_sock), "size", sizes[-1][1])
    for label, times, size in (("spawn", t_spawn[-1], sizes[-1][0]), ("socket", t_sock[-1], sizes[-1][1])):
        print(f"  {label} throughput ~{(size / 1048576) / (times / 1000):.1f} MB/s")


def bench_vision(image: str) -> None:
    import cv2
    import numpy as np

    sys.path.insert(0, str(REF_ROOT))
    from bot.vision import Vision

    path = Path(image)
    if not path.is_absolute():
        path = REF_ROOT / path
    screen = cv2.imdecode(np.fromfile(str(path), dtype="uint8"), cv2.IMREAD_COLOR)
    print(f"image={path.name} shape={screen.shape} cv2={cv2.__version__} threads={cv2.getNumThreads()}")
    for name in [
        "menu_open_btn",
        "popup_close",
        "tap_to_skip",
        "auto_label_off",
        "interact_pill",
        "item_use_btn",
        "attack_btn",
    ]:
        v = Vision(REF_ROOT / "templates", 0.82)
        if not v.exists(name):
            print(f"{name}: missing")
            continue
        times = []
        m = None
        for _ in range(12):
            v.clear_cache()
            t0 = time.perf_counter()
            m = v.find(screen, name, threshold=0.0)
            times.append((time.perf_counter() - t0) * 1000)
        tpl = v._load(name)
        score = "None" if m is None else f"{m.score:.4f}"
        print(
            f"{name}: mode={tpl['mode']} gray={tpl['gray']} mask={tpl['mask'] is not None} "
            f"region={tpl['region']} size={tpl['w']}x{tpl['h']} score={score} "
            f"median={statistics.median(times[2:]):.2f}ms"
        )


def bench_ocr(image: str, timeout: float = 20.0) -> None:
    import cv2
    import numpy as np

    sys.path.insert(0, str(REF_ROOT))
    from bot import ocr

    path = Path(image)
    if not path.is_absolute():
        path = REF_ROOT / path
    img = cv2.imdecode(np.fromfile(str(path), dtype="uint8"), cv2.IMREAD_COLOR)
    times = []
    lines = None
    for _ in range(4):
        t0 = time.perf_counter()
        lines = ocr.ocr_lines(img, timeout=timeout)
        times.append((time.perf_counter() - t0) * 1000)
    print(f"image={path.name} lines={len(lines or [])} err={ocr.last_error()!r} {_stats(times[1:])}")


def main() -> int:
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("transport")
    p.add_argument("--serial", default="127.0.0.1:16384")
    p.add_argument("-n", type=int, default=15)
    p = sub.add_parser("vision")
    p.add_argument("--image", default=r"screenshots\20261229_012123.png")
    p = sub.add_parser("ocr")
    p.add_argument("--image", default=r"screenshots\login_state.png")
    args = ap.parse_args()
    if args.cmd == "transport":
        bench_transport(args.serial, args.n)
    elif args.cmd == "vision":
        bench_vision(args.image)
    elif args.cmd == "ocr":
        bench_ocr(args.image)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
