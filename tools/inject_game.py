#!/usr/bin/env python3
"""
ZX-UWP Game Injector (Phase 4)

Injects a ZX Spectrum .z80 snapshot, game.json config, optional icons, and optional
ROM files into a precompiled ZX-UWP template layout (AppX) and repacks it into a
standalone .msix package for Xbox Series S/X (Dev Mode) and Windows 10/11.

Zero third-party Python dependencies (uses only Python 3 standard library).
"""

from __future__ import annotations

import argparse
import glob
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import urllib.request
import xml.dom.minidom as minidom
import zipfile
from pathlib import Path

DEFAULT_TEMPLATE_URL = (
    "https://github.com/rtorralba/zx-uwp/releases/download/"
    "template-latest/zx-uwp-template-x64.zip"
)


DEFAULT_CONTROLS = {
    "mode": "kempston",
    "a": "KEMPSTON_UP",
    "b": "KEY_DOWN",
    "x": "KEMPSTON_FIRE",
    "y": "KEY_2",
    "view": "KEY_ENTER",
    "lb": "KEY_1",
    "rb": "KEY_3",
    "menu": "OVERLAY",
}

ICON_SPECS = (
    ("Square44x44Logo.png", 44, 44),
    ("Square150x150Logo.png", 150, 150),
    ("Wide310x150Logo.png", 310, 150),
    ("SplashScreen.png", 620, 300),
    ("StoreLogo.png", 50, 50),
)
ICON_NAMES = tuple(name for name, _, _ in ICON_SPECS)


def sanitize_package_name(title: str) -> str:
    cleaned = re.sub(r"[^A-Za-z0-9.\-]", "", title.replace(" ", "."))
    cleaned = re.sub(r"\.+", ".", cleaned).strip(".")
    if not cleaned:
        cleaned = "Game"
    return f"ZxUwp.{cleaned}"[:50]


def detect_z80_model(z80_path: Path) -> str:
    data = z80_path.read_bytes()
    if len(data) < 30:
        return "128k"
    pc = struct.unpack_from("<H", data, 6)[0]
    if pc != 0:
        return "48k"
    if len(data) < 35:
        return "128k"
    ext_len = struct.unpack_from("<H", data, 30)[0]
    hw_mode = data[34]
    if ext_len == 23:
        return "128k" if hw_mode in (3, 4) else "48k"
    return "128k" if hw_mode >= 4 else "48k"


def find_sdk_tool(exe_name: str) -> Path | None:
    in_path = shutil.which(exe_name)
    if in_path:
        return Path(in_path)
    kits_root = Path(r"C:\Program Files (x86)\Windows Kits\10\bin")
    if kits_root.is_dir():
        candidates = sorted(
            kits_root.glob(f"10.0.*/x64/{exe_name}"),
            reverse=True,
        )
        if candidates:
            return candidates[0]
    return None


def download_template(url: str, dest_zip: Path) -> None:
    print(f"Downloading template from {url} ...")
    dest_zip.parent.mkdir(parents=True, exist_ok=True)
    req = urllib.request.Request(url, headers={"User-Agent": "zx-uwp-injector"})
    with urllib.request.urlopen(req) as resp, open(dest_zip, "wb") as out:
        shutil.copyfileobj(resp, out)
    print(f"Downloaded template: {dest_zip} ({dest_zip.stat().st_size} bytes)")


def prepare_template(template_src: Path, staging_dir: Path) -> None:
    if template_src.is_file() and template_src.suffix.lower() == ".zip":
        with zipfile.ZipFile(template_src, "r") as zf:
            zf.extractall(staging_dir)
    elif template_src.is_dir():
        shutil.copytree(template_src, staging_dir, dirs_exist_ok=True)
    else:
        raise FileNotFoundError(f"Template not found: {template_src}")

    # Handle case where zip has a single nested root folder containing AppxManifest.xml
    if not (staging_dir / "AppxManifest.xml").is_file():
        nested = list(staging_dir.glob("*/AppxManifest.xml"))
        if nested:
            inner_root = nested[0].parent
            for item in list(inner_root.iterdir()):
                shutil.move(str(item), str(staging_dir / item.name))
            shutil.rmtree(inner_root, ignore_errors=True)

    if not (staging_dir / "AppxManifest.xml").is_file():
        raise FileNotFoundError(
            f"AppxManifest.xml not found inside template: {template_src}"
        )

    # Remove old signature / blockmap / metadata files from unpacked MSIX if present
    for leftover in ("AppxBlockMap.xml", "AppxSignature.p7x", "[Content_Types].xml"):
        p = staging_dir / leftover
        if p.exists():
            p.unlink()
    appx_meta = staging_dir / "AppxMetadata"
    if appx_meta.exists():
        shutil.rmtree(appx_meta, ignore_errors=True)


def update_manifest(
    manifest_path: Path,
    package_name: str,
    publisher: str,
    version: str,
    display_name: str,
    description: str,
) -> None:
    # xml.dom.minidom preserves all xmlns:* declarations (including unused prefixes
    # referenced by IgnorableNamespaces) verbatim.
    doc = minidom.parse(str(manifest_path))

    for identity in doc.getElementsByTagName("Identity"):
        identity.setAttribute("Name", package_name)
        identity.setAttribute("Publisher", publisher)
        identity.setAttribute("Version", version)

    for props in doc.getElementsByTagName("Properties"):
        for dn in props.getElementsByTagName("DisplayName"):
            while dn.firstChild:
                dn.removeChild(dn.firstChild)
            dn.appendChild(doc.createTextNode(display_name))

    for ve in doc.getElementsByTagName("uap:VisualElements"):
        ve.setAttribute("DisplayName", display_name)
        ve.setAttribute("Description", description)

    manifest_path.write_bytes(doc.toxml(encoding="utf-8"))


def run_cmd(cmd: list[str]) -> None:
    print(">", " ".join(cmd))
    res = subprocess.run(cmd, check=False)
    if res.returncode != 0:
        raise RuntimeError(f"Command failed with exit code {res.returncode}: {cmd[0]}")


def generate_uwp_icons_from_source(src_icon: Path, assets_dir: Path) -> None:
    """Resizes a single source PNG into all 5 UWP icon sizes (preserving aspect ratio,
    centered on #101010 background) using Windows .NET System.Drawing (zero pip deps)."""
    src_abs = str(src_icon.resolve()).replace("'", "''")
    dst_abs = str(assets_dir.resolve()).replace("'", "''")
    specs_ps = ", ".join(
        f"@{{Name='{name}'; W={w}; H={h}}}" for name, w, h in ICON_SPECS
    )
    ps_script = (
        "Add-Type -AssemblyName System.Drawing; "
        f"$src = [System.Drawing.Image]::FromFile('{src_abs}'); "
        f"$specs = @({specs_ps}); "
        "foreach ($s in $specs) { "
        "  $bmp = New-Object System.Drawing.Bitmap($s.W, $s.H); "
        "  $g = [System.Drawing.Graphics]::FromImage($bmp); "
        "  $g.Clear([System.Drawing.Color]::FromArgb(255, 16, 16, 16)); "
        "  $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic; "
        "  $scale = [Math]::Min($s.W / [double]$src.Width, $s.H / [double]$src.Height); "
        "  $dw = [int][Math]::Round($src.Width * $scale); "
        "  $dh = [int][Math]::Round($src.Height * $scale); "
        "  $dx = [int](($s.W - $dw) / 2); "
        "  $dy = [int](($s.H - $dh) / 2); "
        "  $g.DrawImage($src, $dx, $dy, $dw, $dh); "
        f"  $outPath = Join-Path '{dst_abs}' $s.Name; "
        "  $bmp.Save($outPath, [System.Drawing.Imaging.ImageFormat]::Png); "
        "  $g.Dispose(); $bmp.Dispose(); "
        "} "
        "$src.Dispose()"
    )
    run_cmd(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", ps_script])


def create_self_signed_pfx(publisher: str, pfx_path: Path, cer_path: Path, password: str) -> None:
    ps_script = (
        f"$cert = New-SelfSignedCertificate -Type Custom -Subject '{publisher}' "
        f"-KeyUsage DigitalSignature -FriendlyName 'ZX-UWP Dev Cert' "
        f"-CertStoreLocation 'Cert:\\CurrentUser\\My' "
        f"-TextExtension @('2.5.29.37={{text}}1.3.6.1.5.5.7.3.3', '2.5.29.19={{text}}'); "
        f"$pwd = ConvertTo-SecureString -String '{password}' -Force -AsPlainText; "
        f"Export-PfxCertificate -Cert $cert -FilePath '{pfx_path}' -Password $pwd | Out-Null; "
        f"Export-Certificate -Cert $cert -FilePath '{cer_path}' | Out-Null"
    )
    run_cmd(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", ps_script])


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Inject a ZX Spectrum .z80 game into a precompiled ZX-UWP template and build an .msix."
    )
    parser.add_argument(
        "--template",
        default=Path("zx-uwp-template-x64.zip"),
        type=Path,
        help="Path to zx-uwp-template-x64 folder or .zip (auto-downloaded if missing)",
    )
    parser.add_argument(
        "--template-url",
        default=DEFAULT_TEMPLATE_URL,
        help="URL to download zx-uwp-template-x64.zip if --template is missing",
    )
    parser.add_argument(
        "--update-template",
        action="store_true",
        help="Force re-downloading the latest precompiled template zip",
    )
    parser.add_argument(
        "--game-dir",
        default=Path("game"),
        type=Path,
        help="Folder containing game.z80 (or *.z80), optional icon.png, and optional game.json (default: game)",
    )
    parser.add_argument("--game", type=Path, help="Explicit path to .z80 snapshot (overrides --game-dir)")
    parser.add_argument("--title", help="Display title of the game (defaults to 'title' in game.json)")
    parser.add_argument("--output", type=Path, help="Output .msix file path (default: dist/<Title>.msix)")
    parser.add_argument("--package-name", help="Appx Identity Name (default: auto from --title)")
    parser.add_argument("--publisher", default="CN=ZxUwpDev", help="Appx Identity Publisher (default: CN=ZxUwpDev)")
    parser.add_argument("--version", help="4-part Appx version (defaults to 'version' in game.json or 1.0.0.0)")
    parser.add_argument("--model", choices=("auto", "48k", "128k"), default="auto", help="ZX model (default: auto)")
    parser.add_argument("--scanlines", action="store_true", help="Enable scanlines by default")
    parser.add_argument("--auto-start-key", default="", help="Optional key to auto-press on launch (e.g. '2')")
    parser.add_argument("--auto-start-delay", type=int, default=60, help="Frames to wait before auto-start key (default: 60)")
    parser.add_argument("--config", type=Path, help="Optional custom game.json to copy instead of generating one")
    parser.add_argument("--icon-dir", type=Path, help="Optional directory with custom UWP PNG icons")
    parser.add_argument("--bezel", type=Path, help="Optional 16:9 PNG bezel/frame (auto-detected as game/bezel.png)")
    parser.add_argument("--no-border", action="store_true", help="Crop outer ZX Spectrum border (256x192 inner screen)")
    parser.add_argument("--rom48", type=Path, help="Optional external 16 KB 48K ROM for Dev Mode")
    parser.add_argument("--rom128-0", type=Path, help="Optional external 16 KB 128K ROM 0 for Dev Mode")
    parser.add_argument("--rom128-1", type=Path, help="Optional external 16 KB 128K ROM 1 for Dev Mode")
    parser.add_argument("--pfx", type=Path, help="Optional .pfx certificate to sign the .msix")
    parser.add_argument("--pfx-password", default="", help="Password for --pfx")
    parser.add_argument("--create-dev-cert", action="store_true", help="Create a self-signed Dev Mode .pfx/.cer and sign the .msix")
    parser.add_argument("--layout-only", type=Path, help="Optional path to keep the prepared unpacked layout directory")

    args = parser.parse_args()

    # Resolve game .z80 file (from --game or from --game-dir)
    game_path = args.game
    if game_path is None:
        candidate = args.game_dir / "game.z80"
        if candidate.is_file():
            game_path = candidate
        elif args.game_dir.is_dir():
            z80s = sorted(args.game_dir.glob("*.z80"))
            if z80s:
                game_path = z80s[0]
    if game_path is None or not game_path.is_file():
        print(
            f"ERROR: No .z80 snapshot found (checked --game and '{args.game_dir}').",
            file=sys.stderr,
        )
        return 1

    # Auto-detect optional game.json inside --game-dir if --config not passed
    config_path = args.config
    if config_path is None and (args.game_dir / "game.json").is_file():
        config_path = args.game_dir / "game.json"

    # Read title / version defaults from game.json if available
    cfg_json = {}
    if config_path and config_path.is_file():
        try:
            cfg_json = json.loads(config_path.read_text(encoding="utf-8"))
        except Exception as exc:
            print(f"ERROR: Invalid JSON in {config_path}: {exc}", file=sys.stderr)
            return 1

    title = args.title or cfg_json.get("title") or game_path.stem
    version = args.version or cfg_json.get("version") or "1.0.0.0"

    # Default output path: dist/<SafeTitle>.msix
    if args.output is None:
        safe_title = re.sub(r"[^A-Za-z0-9._-]", "_", title).strip("_") or "Game"
        args.output = Path("dist") / f"{safe_title}.msix"

    # Auto-detect icon directory (--icon-dir or --game-dir)
    icon_dir = args.icon_dir if args.icon_dir else (args.game_dir if args.game_dir.is_dir() else None)

    # Auto-detect optional 16:9 bezel PNG (--bezel or bezel.png/frame.png/marco.png inside --game-dir)
    bezel_path = args.bezel
    if bezel_path is None and args.game_dir.is_dir():
        for cand_name in ("bezel.png", "frame.png", "marco.png"):
            cand = args.game_dir / cand_name
            if cand.is_file():
                bezel_path = cand
                break

    if args.update_template or not args.template.exists():
        if args.template.suffix.lower() != ".zip":
            print(f"ERROR: Template directory not found: {args.template}", file=sys.stderr)
            return 1
        try:
            download_template(args.template_url, args.template)
        except Exception as exc:
            print(
                f"ERROR: Could not download template automatically ({exc}).\n"
                "Download zx-uwp-template-x64.zip manually from GitHub Actions or wait for "
                "the 'template-latest' release to be published.",
                file=sys.stderr,
            )
            return 1

    model = detect_z80_model(game_path) if args.model == "auto" else args.model
    package_name = args.package_name or sanitize_package_name(title)

    with tempfile.TemporaryDirectory(prefix="zx_uwp_inject_") as tmp:
        staging = Path(tmp) / "layout"
        staging.mkdir(parents=True, exist_ok=True)

        print(f"Preparing template from {args.template}...")
        prepare_template(args.template, staging)

        assets_dir = staging / "Assets"
        assets_dir.mkdir(parents=True, exist_ok=True)

        # 1. Inject .z80 snapshot
        shutil.copy2(game_path, assets_dir / "game.z80")
        print(f"Injected snapshot: {game_path} -> Assets/game.z80 (model={model})")

        # 2. Write or copy Assets/game.json
        if config_path:
            shutil.copy2(config_path, assets_dir / "game.json")
            print(f"Injected custom config: {config_path}")
        else:
            game_cfg = {
                "title": title,
                "model": model,
                "file": "Assets/game.z80",
                "border": not bool(args.no_border),
                "bezel": bezel_path is not None,
                "scanlines": bool(args.scanlines),
                "autoStart": {
                    "enabled": bool(args.auto_start_key),
                    "delayFrames": args.auto_start_delay,
                    "pressKey": args.auto_start_key or "2",
                },
                "controls": DEFAULT_CONTROLS,
            }
            (assets_dir / "game.json").write_text(
                json.dumps(game_cfg, indent=2) + "\n", encoding="utf-8"
            )
            print("Generated Assets/game.json")

        # 3. Optional external ROM overrides
        for src_rom, dst_name in (
            (args.rom48, "rom48.rom"),
            (args.rom128_0, "rom128_0.rom"),
            (args.rom128_1, "rom128_1.rom"),
        ):
            if src_rom:
                shutil.copy2(src_rom, assets_dir / dst_name)
                print(f"Injected optional ROM: {src_rom.name} -> Assets/{dst_name}")

        # 4. Optional custom icons: single icon.png/cover.png (auto-resized) and/or exact UWP PNGs
        if icon_dir and icon_dir.is_dir():
            single_icon = None
            for cand_name in ("icon.png", "cover.png", "logo.png"):
                cand = icon_dir / cand_name
                if cand.is_file():
                    single_icon = cand
                    break
            if single_icon:
                print(f"Generating all 5 UWP icons from {single_icon}...")
                generate_uwp_icons_from_source(single_icon, assets_dir)
            # Any explicit UWP PNGs in icon_dir override the auto-generated ones
            for icon_name in ICON_NAMES:
                src_icon = icon_dir / icon_name
                if src_icon.is_file():
                    shutil.copy2(src_icon, assets_dir / icon_name)
                    print(f"Replaced icon: Assets/{icon_name}")

        # 4b. Optional 16:9 bezel / frame PNG
        if bezel_path and bezel_path.is_file():
            shutil.copy2(bezel_path, assets_dir / "bezel.png")
            print(f"Injected optional bezel: {bezel_path} -> Assets/bezel.png")

        # 5. Update AppxManifest.xml
        update_manifest(
            manifest_path=staging / "AppxManifest.xml",
            package_name=package_name,
            publisher=args.publisher,
            version=version,
            display_name=title,
            description=f"{title} - ZX Spectrum ({model.upper()})",
        )
        print(f"Updated AppxManifest.xml (Name={package_name}, DisplayName={title}, Version={version})")

        if args.layout_only:
            if args.layout_only.exists():
                shutil.rmtree(args.layout_only)
            shutil.copytree(staging, args.layout_only)
            print(f"Saved prepared layout to: {args.layout_only}")

        # 6. Pack .msix with MakeAppx.exe
        makeappx = find_sdk_tool("MakeAppx.exe")
        if not makeappx:
            print(
                "WARNING: MakeAppx.exe not found locally. Install Windows 10 SDK or use "
                ".github/workflows/package-game.yml to pack the .msix in GitHub Actions."
            )
            return 0 if args.layout_only else 2

        args.output.parent.mkdir(parents=True, exist_ok=True)
        run_cmd([str(makeappx), "pack", "/o", "/d", str(staging), "/p", str(args.output)])
        print(f"Packed MSIX: {args.output} ({args.output.stat().st_size} bytes)")

        # 7. Optional signing with SignTool.exe
        pfx_path = args.pfx
        pfx_pass = args.pfx_password
        if args.create_dev_cert and not pfx_path:
            pfx_path = args.output.with_suffix(".pfx")
            cer_path = args.output.with_suffix(".cer")
            pfx_pass = pfx_pass or "zxuwp-dev"
            create_self_signed_pfx(args.publisher, pfx_path, cer_path, pfx_pass)
            print(f"Created self-signed dev cert: {cer_path}")

        if pfx_path:
            signtool = find_sdk_tool("SignTool.exe")
            if not signtool:
                print("WARNING: SignTool.exe not found; MSIX left unsigned.", file=sys.stderr)
                return 0
            sign_cmd = [str(signtool), "sign", "/fd", "SHA256", "/a", "/f", str(pfx_path)]
            if pfx_pass:
                sign_cmd += ["/p", pfx_pass]
            sign_cmd.append(str(args.output))
            run_cmd(sign_cmd)
            print(f"Signed MSIX: {args.output}")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
