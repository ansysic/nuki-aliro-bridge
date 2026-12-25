#!/usr/bin/env python3
"""Makes signed updates. Run it inside the ESP-IDF environment.

  tools/release.py keygen          create the signing key once and print the public key
  tools/release.py build           build a release and sign it, result in dist/
  tools/release.py sign IN OUT     sign an existing firmware image

The private key stays outside of the repo. Whoever has it can open the doors of all
devices that install updates automatically. Without it there are no more updates.
"""
import hashlib
import os
import re
import subprocess
import sys
from pathlib import Path

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

ROOT = Path(__file__).resolve().parent.parent
KEY = Path(os.environ.get("BRIDGE_UPDATE_KEY_FILE", Path.home() / ".config/nuki-aliro-bridge/update-key.pem"))
CONTEXT = b"nuki-aliro-bridge update 1"  # same text in components/updater/update_format.c


def public_hex(key):
    raw = serialization.Encoding.Raw, serialization.PublicFormat.Raw
    return key.public_key().public_bytes(*raw).hex()


def load_key():
    if not KEY.exists():
        sys.exit(f"No signing key at {KEY}")
    return serialization.load_pem_private_key(KEY.read_bytes(), password=None)


def keygen():
    if KEY.exists():
        sys.exit(f"{KEY} already exists. Public key: {public_hex(load_key())}")
    key = Ed25519PrivateKey.generate()
    pem = key.private_bytes(
        serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()
    )
    KEY.parent.mkdir(parents=True, exist_ok=True)
    with os.fdopen(os.open(KEY, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "wb") as f:
        f.write(pem)
    print(f"Saved to {KEY}, make a backup now.\nPublic key for BRIDGE_UPDATE_KEY: {public_hex(key)}")


def sign(source, target):
    image = Path(source).read_bytes()
    signature = load_key().sign(CONTEXT + hashlib.sha256(image).digest())
    Path(target).parent.mkdir(parents=True, exist_ok=True)
    Path(target).write_bytes(signature + image)
    print(f"{target}: {len(image)} bytes, signed with {public_hex(load_key())}")


# Third-party code inside the firmware. Its licenses have to come with every binary.
LICENSES = {
    "ESP-IDF": "$IDF_PATH/LICENSE",
    "Wi-Fi, Bluetooth and PHY libraries by Espressif": "$IDF_PATH/components/esp_wifi/lib/LICENSE",
    "FreeRTOS": "$IDF_PATH/components/freertos/FreeRTOS-Kernel/LICENSE.md",
    "lwIP": "$IDF_PATH/components/lwip/lwip/COPYING",
    "Mbed TLS": "$IDF_PATH/components/mbedtls/mbedtls/LICENSE",
    "TF-PSA-Crypto": "$IDF_PATH/components/mbedtls/mbedtls/tf-psa-crypto/LICENSE",
    "NimBLE": "$IDF_PATH/components/bt/host/nimble/nimble/LICENSE",
    "TinyCrypt": "$IDF_PATH/components/bt/common/tinycrypt/LICENSE",
    "wpa_supplicant": "$IDF_PATH/components/wpa_supplicant/COPYING",
    "http_parser": "$IDF_PATH/components/http_parser/LICENSE.txt",
    "Picolibc": "$IDF_PATH/components/esp_libc/COPYING.picolibc",
    "Newlib": "$IDF_PATH/components/esp_libc/COPYING.NEWLIB",
    "esp-matter and connectedhomeip": "managed_components/espressif__esp_matter/LICENSE",
    "esp_aliro_lib": "managed_components/espressif__esp_aliro_lib/LICENSE",
    "TinyCBOR": "managed_components/espressif__cbor/LICENSE",
    "cJSON": "managed_components/espressif__cjson/LICENSE",
    "libsodium": "managed_components/espressif__libsodium/LICENSE",
    "QR code generator": "managed_components/espressif__qrcode/LICENSE",
}


def write_licenses(target):
    parts = []
    for name, path in LICENSES.items():
        text = (ROOT / os.path.expandvars(path)).read_text(errors="replace").strip()
        parts.append(f"{'=' * 80}\n{name}\n{'=' * 80}\n\n{text}\n")
    target.write_text("\n".join(parts))


def build():
    out = ROOT / "build-release"
    version = re.search(r'PROJECT_VER "(.*?)"', (ROOT / "CMakeLists.txt").read_text()).group(1)
    if not re.fullmatch(r"\d{1,6}(\.\d{1,6}){2}", version):
        sys.exit(f"Version {version} must look like 1.2.3, devices ignore anything else")
    configured = re.search(r'BRIDGE_UPDATE_KEY.*?default "(\w*)"', (ROOT / "main/Kconfig.projbuild").read_text(), re.S)
    if configured.group(1) != public_hex(load_key()):
        sys.exit("The signing key does not match the public key in main/Kconfig.projbuild")
    (out / "sdkconfig").unlink(missing_ok=True)
    subprocess.run(
        ["idf.py", "-B", str(out), "-D", f"SDKCONFIG={out}/sdkconfig",
         "-D", "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.release", "build"],
        cwd=ROOT, check=True)
    sign(out / "nuki-aliro-bridge.bin", ROOT / "dist/nuki-aliro-bridge.ota")
    write_licenses(ROOT / "dist/THIRD_PARTY_LICENSES.txt")
    print(f"Publish it with: gh release create v{version} dist/nuki-aliro-bridge.ota dist/THIRD_PARTY_LICENSES.txt")


commands = {"keygen": (keygen, 0), "build": (build, 0), "sign": (sign, 2)}
name, args = (sys.argv + [""])[1], sys.argv[2:]
if name not in commands or commands[name][1] != len(args):
    sys.exit(__doc__)
commands[name][0](*args)
