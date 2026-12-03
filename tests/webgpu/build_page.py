#!/usr/bin/env python3
"""Builds the WebGPU check page for the WGSL the cooker writes.

    python3 tests/webgpu/build_page.py build/sfxc build/webgpu
    python3 -m http.server 8740 -d build/webgpu   # then open it in a WebGPU browser

Cooks every fixture (except those limited to other targets) and every
tests/render effect, and embeds each package's JSON and WGSL in one
page. The page compiles every WGSL module, builds every pass's pipeline with
bind group layouts made only from the package (group, binding, type), draws
scene.slang and compares it with the reference picture. window.__sfx holds
the results when it is done; the title shows the counts.
"""
import json, subprocess, sys, tempfile
from pathlib import Path

here = Path(__file__).resolve().parent
sfxc, out = Path(sys.argv[1]).resolve(), Path(sys.argv[2])
sources = sorted((here.parent / "fixtures").glob("*.slang")) + sorted((here.parent / "render").glob("*.slang"))

packages = {}
with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    for src in sources:
        if "// targets:" in src.read_text():
            continue
        name = src.stem
        pkg, js, code = tmp / f"{name}.sfxpkg", tmp / f"{name}.json", tmp / name
        subprocess.run([sfxc, src, "-o", pkg, "--json", js], check=True)
        subprocess.run([sfxc, "--extract", code, pkg], check=True)
        packages[name] = {
            "pkg": json.loads(js.read_text()),
            "wgsl": {f.stem: f.read_text() for f in sorted(code.glob("*.wgsl"))},
        }

out.mkdir(parents=True, exist_ok=True)
page = (here / "page.html").read_text().replace("/*PACKAGES*/{}", json.dumps(packages))
(out / "index.html").write_text(page)
print(f"{out / 'index.html'}: {len(packages)} packages")
