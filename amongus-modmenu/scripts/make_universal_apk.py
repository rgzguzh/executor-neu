#!/usr/bin/env python3
"""Fold the split bundle into one installable APK.

This is the same merge `bundletool build-apks --mode=universal` performs for
this app, because the bundle is fusable: the asset pack declares
`dist:fusing include="true"` and the ABI split carries nothing but libraries.

  * base.apk keeps its dex, assets and resources; aapt2 rebuilds the resource
    table and renames qualified `res/` directories (IDs are unchanged, and the
    resource count is checked after the build)
  * arm64 libs are copied in, `libmain.so` gains the libmodmenu.so DT_NEEDED
  * the asset pack's `assets/` tree is copied in (no path collisions)
  * the manifest drops `requiredSplitTypes`, `splitTypes` and the
    `com.android.vending.splits.required` meta-data so it installs standalone

Requires apktool 2.9+ and Android build-tools.

Usage:
    make_universal_apk.py --apkm stock.apkm --so build/native/libmodmenu.so \
        --apktool apktool.jar --ks keys/modmenu.jks \
        --build-tools /path/to/build-tools/35.0.0 --out build/universal.apk
"""

import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

BASE = "base.apk"
ABI_SPLIT = "split_config.arm64_v8a.apk"
ASSET_SPLIT = "split_UnityDataAssetPack.apk"
LIB_DIR = "lib/arm64-v8a"
MOD_LIB = "libmodmenu.so"


class BuildError(RuntimeError):
    pass


def run(cmd):
    result = subprocess.run(cmd, capture_output=True, text=True)
    if result.returncode != 0:
        raise BuildError(f"{' '.join(cmd)}\n{result.stdout}\n{result.stderr}")
    return result.stdout


def patch_libmain(path):
    import lief

    binary = lief.ELF.parse(path)
    if binary is None:
        raise BuildError(f"not an ELF: {path}")
    if MOD_LIB not in binary.libraries:
        binary.add_library(MOD_LIB)
        binary.write(path)
    if MOD_LIB not in lief.ELF.parse(path).libraries:
        raise BuildError("DT_NEEDED patch did not survive")


def rewrite_manifest(path):
    text = open(path, encoding="utf-8").read()
    before = text
    text = text.replace(' android:requiredSplitTypes="base__abi"', "")
    text = text.replace(' android:splitTypes=""', "")
    text = re.sub(
        r"\n\s*<meta-data android:name=\"com\.android\.vending\.splits\.required\" android:value=\"true\"/>",
        "",
        text,
    )
    if text == before:
        raise BuildError("manifest had no split requirements to remove")
    open(path, "w", encoding="utf-8").write(text)


def strip_signature(src, dst):
    with zipfile.ZipFile(src) as zin, zipfile.ZipFile(dst, "w", zipfile.ZIP_DEFLATED) as zout:
        for item in zin.infolist():
            name = item.filename
            if name.startswith("META-INF/") and name.upper().endswith((".SF", ".RSA", ".DSA", ".EC", ".MF")):
                continue
            info = zipfile.ZipInfo(name, date_time=item.date_time)
            info.compress_type = item.compress_type
            info.external_attr = item.external_attr
            info.create_system = item.create_system
            zout.writestr(info, zin.read(name))


def sha(zf, name):
    return hashlib.sha256(zf.read(name)).hexdigest()


def verify(apk, sources, build_tools):
    problems = []
    with zipfile.ZipFile(apk) as out:
        names = set(out.namelist())
        for source, prefix in sources:
            with zipfile.ZipFile(source) as src:
                for item in src.infolist():
                    name = item.filename
                    if name.endswith("/") or name.startswith("META-INF/"):
                        continue
                    if name == "AndroidManifest.xml" or name.startswith("res/"):
                        continue  # rebuilt by aapt2
                    if name == "resources.arsc":
                        continue  # rebuilt by aapt2
                    if name == "stamp-cert-sha256":
                        continue  # bundle metadata, meaningless outside a split install
                    if name == f"{LIB_DIR}/libmain.so":
                        continue  # patched on purpose
                    if name not in names:
                        problems.append(f"missing {name}")
                    elif sha(src, name) != sha(out, name):
                        problems.append(f"content changed: {name}")

        libmain = os.path.join(os.path.dirname(apk), "libmain_check.so")
        with open(libmain, "wb") as handle:
            handle.write(out.read(f"{LIB_DIR}/libmain.so"))
        import lief

        needed = list(lief.ELF.parse(libmain).libraries)
        os.unlink(libmain)
        if MOD_LIB not in needed:
            problems.append(f"libmain has no {MOD_LIB}: {needed}")

    aapt2 = os.path.join(build_tools, "aapt2")
    if os.path.isfile(aapt2):
        def resource_count(path):
            return run([aapt2, "dump", "resources", path]).count("\n    resource ")
        rebuilt = resource_count(apk)
        stock = resource_count(sources[0][0])
        if rebuilt != stock:
            problems.append(f"resource count {rebuilt} != stock {stock}")

    run([os.path.join(build_tools, "apksigner"), "verify", apk])
    return problems


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--apkm", required=True)
    parser.add_argument("--so", required=True)
    parser.add_argument("--apktool", required=True, help="apktool jar")
    parser.add_argument("--ks", required=True)
    parser.add_argument("--ks-alias", default="modmenu")
    parser.add_argument("--ks-pass", default="modmenu")
    parser.add_argument("--build-tools", required=True)
    parser.add_argument("--out", required=True)
    args = parser.parse_args()

    work = tempfile.mkdtemp(prefix="am-universal-")
    try:
        with zipfile.ZipFile(args.apkm) as bundle:
            bundle.extractall(work)
        for needed in (BASE, ABI_SPLIT, ASSET_SPLIT):
            if not os.path.isfile(os.path.join(work, needed)):
                raise BuildError(f"{needed} missing from bundle")

        decoded = os.path.join(work, "decoded")
        run(["java", "-jar", args.apktool, "d", "-f", "-s",
             os.path.join(work, BASE), "-o", decoded])
        print("[+] decoded base.apk")

        rewrite_manifest(os.path.join(decoded, "AndroidManifest.xml"))
        for stale in ("original/AndroidManifest.xml", "original/stamp-cert-sha256"):
            path = os.path.join(decoded, stale)
            if os.path.isfile(path):
                os.unlink(path)
        print("[+] manifest: split requirements removed")

        lib_dir = os.path.join(decoded, LIB_DIR)
        os.makedirs(lib_dir, exist_ok=True)
        with zipfile.ZipFile(os.path.join(work, ABI_SPLIT)) as split:
            for name in split.namelist():
                if name.startswith(LIB_DIR + "/") and name.endswith(".so"):
                    with open(os.path.join(lib_dir, os.path.basename(name)), "wb") as handle:
                        handle.write(split.read(name))
        patch_libmain(os.path.join(lib_dir, "libmain.so"))
        shutil.copy2(args.so, os.path.join(lib_dir, MOD_LIB))
        print("[+] libraries merged, libmain hooked")

        with zipfile.ZipFile(os.path.join(work, ASSET_SPLIT)) as pack:
            for name in pack.namelist():
                if name.endswith("/") or not name.startswith("assets/"):
                    continue
                target = os.path.join(decoded, name)
                os.makedirs(os.path.dirname(target), exist_ok=True)
                with open(target, "wb") as handle:
                    handle.write(pack.read(name))
        print("[+] asset pack merged")

        raw = os.path.join(work, "raw.apk")
        run(["java", "-Xmx2g", "-jar", args.apktool, "b", decoded, "-o", raw])
        clean = os.path.join(work, "clean.apk")
        strip_signature(raw, clean)

        aligned = os.path.join(work, "aligned.apk")
        run([os.path.join(args.build_tools, "zipalign"), "-f", "4", clean, aligned])
        run([
            os.path.join(args.build_tools, "apksigner"), "sign",
            "--ks", args.ks, "--ks-key-alias", args.ks_alias,
            "--ks-pass", f"pass:{args.ks_pass}", "--key-pass", f"pass:{args.ks_pass}",
            "--v1-signing-enabled", "true", "--v2-signing-enabled", "true",
            "--v3-signing-enabled", "true", aligned,
        ])

        sources = [
            (os.path.join(work, BASE), ""),
            (os.path.join(work, ASSET_SPLIT), ""),
        ]
        problems = verify(aligned, sources, args.build_tools)
        if problems:
            raise BuildError("verification failed:\n  " + "\n  ".join(problems[:10]))

        os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
        shutil.copy2(aligned, args.out)
        print(f"[+] wrote {args.out} ({os.path.getsize(args.out) / 1e6:.1f} MB)")
    finally:
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    try:
        main()
    except BuildError as error:
        print(f"error: {error}", file=sys.stderr)
        sys.exit(1)
