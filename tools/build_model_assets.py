#!/usr/bin/env python3
# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
"""
build_model_assets.py - regenera las texturas .mwtex y los modelos .mdl de la
galeria de escritorio (assets/models).

Requiere Python 3 y, para JPG/PNG, System.Drawing (Windows PowerShell).
"""
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def run(args):
    print("+ " + " ".join(args))
    subprocess.run(args, cwd=ROOT, check=True)


def main():
    py = sys.executable
    tools = os.path.join(ROOT, "tools")

    run([py, os.path.join(tools, "mw_texgen.py"),
         "--batch", os.path.join(ROOT, "assets", "models",
                                 "model_textures.json")])

    run([py, os.path.join(tools, "mw_conv.py"),
         os.path.join(ROOT, "assets", "models", "trooper", "Trooper.MD2"),
         "-o", os.path.join(ROOT, "assets", "models", "trooper", "trooper.mdl"),
         "--tex", "12", "--tex-size", "128", "--scale", "0.0254",
         "--fix-winding"])

    run([py, os.path.join(tools, "mw_conv.py"),
         os.path.join(ROOT, "assets", "models", "br_ambulance",
                      "br_ambulance.md3"),
         "-o", os.path.join(ROOT, "assets", "models", "br_ambulance",
                            "br_ambulance.mdl"),
         "--tex", "16", "--tex-size", "128", "--scale", "0.0254",
         "--fix-winding",
         "--tex-map", os.path.join(ROOT, "assets", "models", "br_ambulance",
                                   "textures.json")])

    run([py, os.path.join(tools, "gen_world_models.py")])

    print("OK: texturas .mwtex y modelos .mdl regenerados")


if __name__ == "__main__":
    main()
