#!/usr/bin/env python3
"""Sprite editor for art/*.json, in the browser.

    python3 tools/art/editor.py            # then open http://127.0.0.1:8030
    python3 tools/art/editor.py --port N

Draw frames, pick colours from the palette the firmware knows, preview the
animation. Save writes art/<name>.json in the format tools/art/schema.md
describes and runs tools/art/compile.py, so the generated C and the PNG
previews are up to date and the next `pio run` picks the art up.

Local use only: it listens on 127.0.0.1 and refuses requests that don't come
from its own page.
"""

from __future__ import annotations

import argparse
import importlib.util
import json
import subprocess
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlparse

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
ART = REPO / "art"

# Reuse the compiler's colour table and validation: one definition of "valid".
_spec = importlib.util.spec_from_file_location("art_compile", HERE / "compile.py")
art_compile = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(art_compile)


def rgb565_to_hex(v: int) -> str:
    r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
    return f"#{r * 255 // 31:02x}{g * 255 // 63:02x}{b * 255 // 31:02x}"


def sprite_files() -> dict[str, Path]:
    """Sprite name -> file, for every readable sprite in art/."""
    out = {}
    for path in sorted(ART.glob("*.json")):
        try:
            out[json.loads(path.read_text(encoding="utf-8"))["name"]] = path
        except (ValueError, KeyError, OSError):
            continue
    return out


def save_sprite(sprite: dict) -> tuple[bool, str]:
    name = sprite.get("name")
    if not isinstance(name, str) or not art_compile.NAME_RE.match(name):
        return False, f"bad name {name!r}; use lowercase letters, digits and _"
    path = sprite_files().get(name, ART / f"{name}.json")
    try:
        art_compile.validate(sprite, path)
    except SystemExit as e:  # the compiler reports problems this way
        return False, str(e)
    ordered = {k: sprite[k] for k in ("name", "width", "height", "scale", "frame_ms", "loop", "palette", "frames") if k in sprite}
    path.write_text(json.dumps(ordered, indent=2) + "\n", encoding="utf-8")
    run = subprocess.run([sys.executable, str(HERE / "compile.py")], capture_output=True, text=True, cwd=REPO)
    log = (run.stdout + run.stderr).strip()
    if run.returncode != 0:
        return False, f"saved {path.name}, but the compiler failed:\n{log}"
    return True, f"saved art/{path.name} and regenerated art.gen.c"


class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):  # quiet
        pass

    def _send(self, code: int, body: bytes, ctype: str) -> None:
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def _json(self, obj, code: int = 200) -> None:
        self._send(code, json.dumps(obj).encode(), "application/json")

    def _local(self) -> bool:
        host = self.headers.get("Host", "")
        port = self.server.server_address[1]
        return host in (f"127.0.0.1:{port}", f"localhost:{port}")

    def do_GET(self):
        if not self._local():
            return self._json({"error": "forbidden"}, 403)
        url = urlparse(self.path)
        if url.path == "/":
            return self._send(200, (HERE / "editor.html").read_bytes(), "text/html; charset=utf-8")
        if url.path == "/api/state":
            colors = {name: rgb565_to_hex(value) for name, (_, value) in sorted(art_compile.COLORS.items())}
            return self._json({"colors": colors, "sprites": sorted(sprite_files())})
        if url.path == "/api/sprite":
            name = parse_qs(url.query).get("name", [""])[0]
            path = sprite_files().get(name)
            if not path:
                return self._json({"error": f"no sprite named {name!r}"}, 404)
            return self._json({"sprite": json.loads(path.read_text(encoding="utf-8")), "mtime": path.stat().st_mtime})
        self._json({"error": "not found"}, 404)

    def do_POST(self):
        # The custom header can't be sent by another site's page without a
        # CORS preflight, which this server never answers.
        if not self._local() or self.headers.get("X-Art-Editor") != "1":
            return self._json({"error": "forbidden"}, 403)
        if urlparse(self.path).path != "/api/sprite":
            return self._json({"error": "not found"}, 404)
        try:
            length = int(self.headers.get("Content-Length", "0"))
            sprite = json.loads(self.rfile.read(length))
        except ValueError:
            return self._json({"ok": False, "message": "not JSON"}, 400)
        ok, message = save_sprite(sprite)
        mtime = None
        path = sprite_files().get(sprite.get("name", ""))
        if path:
            mtime = path.stat().st_mtime
        self._json({"ok": ok, "message": message, "mtime": mtime})


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--port", type=int, default=8030)
    args = ap.parse_args()
    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    print(f"[art] editor at http://127.0.0.1:{args.port}  (Ctrl+C to stop)", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
