#!/usr/bin/env python3
"""Turn the stock Among Us bundle into a mod-menu build.

What it changes, and only this:

  1. ``libmain.so`` gains one DT_NEEDED entry (``libmodmenu.so``). libmain is
     Unity's tiny loader: it runs JNI_OnLoad before anything else, so the mod
     library is mapped and its constructor runs before il2cpp exists.
  2. ``lib/arm64-v8a/libmodmenu.so`` is added to the same split.
  3. Every split is re-signed with the local key, because the platform requires
     one signer across a split install.

The asset pack and base APK keep their exact contents; only their signature
blocks differ.

Usage:
    patch_apk.py INPUT.apkm --so build/native/libmodmenu.so \
        --ks keys/modmenu.jks --out build/amongus-modmenu.apkm
"""

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from axml import read_manifest_attribute  # noqa: E402

LIB_DIR = "lib/arm64-v8a"
MOD_LIB = "libmodmenu.so"
TARGET_SPLIT = "split_config.arm64_v8a.apk"
STORE_SUFFIXES = (".so",)


class PatchError(RuntimeError):
    pass


def run(cmd, **kwargs):
    result = subprocess.run(cmd, capture_output=True, text=True, **kwargs)
    if result.returncode != 0:
        raise PatchError(
            f"command failed: {' '.join(cmd)}\nstdout:\n{result.stdout}\nstderr:\n{result.stderr}"
        )
    return result


def patch_libmain(so_path, mod_lib=MOD_LIB):
    import lief

    binary = lief.ELF.parse(so_path)
    if binary is None:
        raise PatchError(f"not an ELF file: {so_path}")
    if mod_lib in binary.libraries:
        return False
    binary.add_library(mod_lib)
    binary.write(so_path)

    check = lief.ELF.parse(so_path)
    if check is None or mod_lib not in check.libraries:
        raise PatchError("DT_NEEDED patch did not survive the rewrite")
    return True


def _entry(item, force_stored=False):
    info = zipfile.ZipInfo(item.filename, date_time=item.date_time)
    info.compress_type = zipfile.ZIP_STORED if force_stored else item.compress_type
    info.external_attr = item.external_attr
    info.create_system = item.create_system
    return info


def strip_signature(apk_path):
    """Remove v1 signature files; v2/v3 blocks live outside the zip and are
    replaced wholesale by apksigner. Compression of every other entry is
    preserved so large asset packs pass through without re-deflating."""
    tmp = apk_path + ".unsigned"
    with zipfile.ZipFile(apk_path) as src, zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED) as dst:
        for item in src.infolist():
            name = item.filename
            if name.startswith("META-INF/") and name.upper().endswith((".SF", ".RSA", ".DSA", ".EC", ".MF")):
                continue
            dst.writestr(_entry(item), src.read(name))
    os.replace(tmp, apk_path)


def build_split(split_path, mod_so, store_libs):
    """Adds the mod library and rewrites the split.

    ``store_libs`` follows the app's extractNativeLibs setting: only when the
    platform maps the library straight out of the APK does it have to be stored
    uncompressed (and page aligned). With extraction enabled, keeping the
    original compression saves ~90 MB of bundle.
    """
    tmp = split_path + ".patched"
    patched_libmain = False
    with zipfile.ZipFile(split_path) as src, zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED) as dst:
        for item in src.infolist():
            name = item.filename
            if name.startswith("META-INF/") and name.upper().endswith((".SF", ".RSA", ".DSA", ".EC", ".MF")):
                continue
            data = src.read(name)
            if name == f"{LIB_DIR}/libmain.so":
                with tempfile.NamedTemporaryFile(suffix=".so", delete=False) as handle:
                    handle.write(data)
                    temp_path = handle.name
                try:
                    patched_libmain = patch_libmain(temp_path)
                    data = open(temp_path, "rb").read()
                finally:
                    os.unlink(temp_path)
            dst.writestr(
                _entry(item, force_stored=store_libs and name.endswith(STORE_SUFFIXES)), data
            )

        if not patched_libmain:
            raise PatchError("libmain.so was not found in the arm64 split")

        info = zipfile.ZipInfo(f"{LIB_DIR}/{MOD_LIB}", date_time=(1981, 1, 1, 1, 1, 0))
        info.compress_type = zipfile.ZIP_STORED if store_libs else zipfile.ZIP_DEFLATED
        info.external_attr = 0o644 << 16
        dst.writestr(info, open(mod_so, "rb").read())

    os.replace(tmp, split_path)


def align_and_sign(apk_path, build_tools, keystore, alias, password, page_align):
    aligned = apk_path + ".aligned.apk"
    command = [os.path.join(build_tools, "zipalign"), "-f"]
    if page_align:
        command += ["-P", "16"]
    command += ["4", apk_path, aligned]
    run(command)
    os.replace(aligned, apk_path)

    run(
        [
            os.path.join(build_tools, "apksigner"),
            "sign",
            "--ks", keystore,
            "--ks-key-alias", alias,
            "--ks-pass", f"pass:{password}",
            "--key-pass", f"pass:{password}",
            "--v1-signing-enabled", "true",
            "--v2-signing-enabled", "true",
            "--v3-signing-enabled", "true",
            apk_path,
        ]
    )


def verify(apk_path, build_tools):
    run([os.path.join(build_tools, "apksigner"), "verify", "--verbose", apk_path])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("apkm", help="stock bundle (.apkm / .apks / zip of splits)")
    parser.add_argument("--so", required=True, help="path to libmodmenu.so")
    parser.add_argument("--ks", required=True, help="signing keystore")
    parser.add_argument("--ks-alias", default="modmenu")
    parser.add_argument("--ks-pass", default="modmenu")
    parser.add_argument("--build-tools", required=True, help="Android build-tools directory")
    parser.add_argument("--out", required=True, help="output bundle path")
    args = parser.parse_args()

    if not os.path.isfile(args.so):
        raise PatchError(f"missing native library: {args.so}")

    workdir = tempfile.mkdtemp(prefix="am-patch-")
    try:
        with zipfile.ZipFile(args.apkm) as bundle:
            bundle.extractall(workdir)

        splits = sorted(f for f in os.listdir(workdir) if f.endswith(".apk"))
        if TARGET_SPLIT not in splits:
            raise PatchError(
                f"{TARGET_SPLIT} not found in bundle; this patcher targets the arm64-v8a APKM"
            )

        base_apk = os.path.join(workdir, "base.apk")
        if not os.path.isfile(base_apk):
            raise PatchError("base.apk not found in bundle")
        extract_native = read_manifest_attribute(base_apk, "application", "extractNativeLibs")
        # Default is true when the attribute is absent.
        store_libs = extract_native == 0
        print(f"[*] extractNativeLibs={extract_native} -> ",
              "storing and page-aligning .so" if store_libs else "keeping original .so compression")

        build_split(os.path.join(workdir, TARGET_SPLIT), args.so, store_libs)
        print(f"[+] patched {TARGET_SPLIT}: added {MOD_LIB}, hooked libmain.so")

        for split in splits:
            path = os.path.join(workdir, split)
            if split != TARGET_SPLIT:
                strip_signature(path)
            align_and_sign(
                path, args.build_tools, args.ks, args.ks_alias, args.ks_pass, store_libs
            )
            verify(path, args.build_tools)
            print(f"[+] signed {split}")

        os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
        with zipfile.ZipFile(args.out, "w", zipfile.ZIP_DEFLATED) as out:
            for name in sorted(os.listdir(workdir)):
                if name.endswith(".idsig"):
                    continue
                path = os.path.join(workdir, name)
                if os.path.isfile(path):
                    out.write(path, name)
        print(f"[+] wrote {args.out}")
    finally:
        shutil.rmtree(workdir, ignore_errors=True)


if __name__ == "__main__":
    try:
        main()
    except PatchError as error:
        print(f"error: {error}", file=sys.stderr)
        sys.exit(1)
