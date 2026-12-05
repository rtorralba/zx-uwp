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
import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path

DEFAULT_TEMPLATE_URL = (
    "https://github.com/rtorralba/zx-uwp/releases/download/"
    "template-latest/zx-uwp-template-x64.zip"
)


DEFAULT_CONTROLS = {
    "mode": "kempston",
    "a": "KEMPSTON_FIRE",
    "b": "KEY_DOWN",
    "x": "KEMPSTON_FIRE",
    "y": "KEY_SPACE",
    "view": "KEY_2",
    "menu": "OVERLAY",
}

ICON_NAMES = (
    "Square44x44Logo.png",
    "Square150x150Logo.png",
    "Wide310x150Logo.png",
    "SplashScreen.png",
    "StoreLogo.png",
)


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
    ns_main = "http://schemas.microsoft.com/appx/manifest/foundation/windows10"
    ns_uap = "http://schemas.microsoft.com/appx/manifest/uap/windows10"

    # Preserve every xmlns:* prefix declared in the original manifest (e.g. build, uap, mp)
    for _, (prefix, uri) in ET.iterparse(manifest_path, events=("start-ns",)):
        ET.register_namespace(prefix, uri)

    tree = ET.parse(manifest_path)
    root = tree.getroot()

    identity = root.find(f"{{{ns_main}}}Identity")
    if identity is not None:
        identity.set("Name", package_name)
        identity.set("Publisher", publisher)
        identity.set("Version", version)

    props = root.find(f"{{{ns_main}}}Properties")
    if props is not None:
        dn = props.find(f"{{{ns_main}}}DisplayName")
        if dn is not None:
            dn.text = display_name

    apps = root.find(f"{{{ns_main}}}Applications")
    if apps is not None:
        for app in apps.findall(f"{{{ns_main}}}Application"):
            ve = app.find(f"{{{ns_uap}}}VisualElements")
            if ve is not None:
                ve.set("DisplayName", display_name)
                ve.set("Description", description)

    tree.write(manifest_path, encoding="utf-8", xml_declaration=True)


def run_cmd(cmd: list[str]) -> None:
    print(">", " ".join(cmd))
    res = subprocess.run(cmd, check=False)
    if res.returncode != 0:
        raise RuntimeError(f"Command failed with exit code {res.returncode}: {cmd[0]}")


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
    parser.add_argument("--game", required=True, type=Path, help="Path to the .z80 snapshot file")
    parser.add_argument("--title", required=True, help="Display title of the game (e.g. 'Chernobyl')")
    parser.add_argument("--output", required=True, type=Path, help="Output .msix file path")
    parser.add_argument("--package-name", help="Appx Identity Name (default: auto from --title)")
    parser.add_argument("--publisher", default="CN=ZxUwpDev", help="Appx Identity Publisher (default: CN=ZxUwpDev)")
    parser.add_argument("--version", default="1.0.0.0", help="4-part Appx version (default: 1.0.0.0)")
    parser.add_argument("--model", choices=("auto", "48k", "128k"), default="auto", help="ZX model (default: auto)")
    parser.add_argument("--scanlines", action="store_true", help="Enable scanlines by default")
    parser.add_argument("--config", type=Path, help="Optional custom game.json to copy instead of generating one")
    parser.add_argument("--icon-dir", type=Path, help="Optional directory with custom UWP PNG icons")
    parser.add_argument("--rom48", type=Path, help="Optional external 16 KB 48K ROM for Dev Mode")
    parser.add_argument("--rom128-0", type=Path, help="Optional external 16 KB 128K ROM 0 for Dev Mode")
    parser.add_argument("--rom128-1", type=Path, help="Optional external 16 KB 128K ROM 1 for Dev Mode")
    parser.add_argument("--pfx", type=Path, help="Optional .pfx certificate to sign the .msix")
    parser.add_argument("--pfx-password", default="", help="Password for --pfx")
    parser.add_argument("--create-dev-cert", action="store_true", help="Create a self-signed Dev Mode .pfx/.cer and sign the .msix")
    parser.add_argument("--layout-only", type=Path, help="Optional path to keep the prepared unpacked layout directory")

    args = parser.parse_args()

    if not args.game.is_file():
        print(f"ERROR: Game file not found: {args.game}", file=sys.stderr)
        return 1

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

    model = detect_z80_model(args.game) if args.model == "auto" else args.model
    package_name = args.package_name or sanitize_package_name(args.title)

    with tempfile.TemporaryDirectory(prefix="zx_uwp_inject_") as tmp:
        staging = Path(tmp) / "layout"
        staging.mkdir(parents=True, exist_ok=True)

        print(f"Preparing template from {args.template}...")
        prepare_template(args.template, staging)

        assets_dir = staging / "Assets"
        assets_dir.mkdir(parents=True, exist_ok=True)

        # 1. Inject .z80 snapshot
        shutil.copy2(args.game, assets_dir / "game.z80")
        print(f"Injected snapshot: {args.game.name} -> Assets/game.z80 (model={model})")

        # 2. Write or copy Assets/game.json
        if args.config:
            shutil.copy2(args.config, assets_dir / "game.json")
            print(f"Injected custom config: {args.config}")
        else:
            game_cfg = {
                "title": args.title,
                "model": model,
                "file": "Assets/game.z80",
                "scanlines": bool(args.scanlines),
                "autoStart": {
                    "enabled": False,
                    "delayFrames": 150,
                    "pressKey": "2",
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

        # 4. Optional custom icons
        if args.icon_dir and args.icon_dir.is_dir():
            for icon_name in ICON_NAMES:
                src_icon = args.icon_dir / icon_name
                if src_icon.is_file():
                    shutil.copy2(src_icon, assets_dir / icon_name)
                    print(f"Replaced icon: Assets/{icon_name}")

        # 5. Update AppxManifest.xml
        update_manifest(
            manifest_path=staging / "AppxManifest.xml",
            package_name=package_name,
            publisher=args.publisher,
            version=args.version,
            display_name=args.title,
            description=f"{args.title} - ZX Spectrum ({model.upper()})",
        )
        print(f"Updated AppxManifest.xml (Name={package_name}, DisplayName={args.title})")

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
