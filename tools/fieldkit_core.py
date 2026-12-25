"""Select exactly one ARM64 core, compare its JNI exports and verify the signed APK."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile
import zipfile

CORE = 'lib/arm64-v8a/libmachlator.so'
RECORD = 'assets/fieldkit-core.json'
JNI = 'Java_kr_fieldkit_h3_mac_FieldRuntime_'


def exports(data: bytes) -> set[str]:
    # Android arm64-v8a requires little-endian ELF64, ET_DYN and EM_AARCH64.
    if (len(data) < 64 or data[:7] != b'\x7fELF\x02\x01\x01'
            or data[16:20] != b'\x03\x00\xb7\x00'):
        raise ValueError('Expected an ELF64 arm64-v8a shared object')
    # Inspect the actual bytes that will go into the APK. Never execute the .so.
    with tempfile.TemporaryDirectory() as folder:
        so = Path(folder) / 'core.so'
        so.write_bytes(data)
        result = subprocess.run([os.environ.get('READELF', 'readelf'), '-W', '--dyn-syms', so],
                                stdout=subprocess.PIPE, text=True, check=True)
    names = set()
    for line in result.stdout.splitlines():
        fields = line.split()
        if (len(fields) >= 8 and fields[3] == 'FUNC' and fields[4] == 'GLOBAL'
                and fields[5] == 'DEFAULT' and fields[6] != 'UND' and fields[7].startswith(JNI)):
            names.add(fields[7].split('@')[0])
    if not {JNI+'nativeRunGame', JNI+'nativeProfileForBundle'} <= names:
        raise ValueError('Missing FieldKit game or profile JNI entry points')
    return names


# Distinguish the diagnostic build from a regular Machlator build before signing.
# These literals check packaging only. Execution is confirmed by the runtime's FKH3 events.
HITMAN_MARKERS = (b'dk.ioi.ios.hitman', b'FKH3 stage=profile status=ok id=hitman',
                  b'FKH3 stage=image status=mapped', b'FKH3 stage=metadata status=ok')


def verify(path: Path, expected: dict) -> None:
    with zipfile.ZipFile(path) as apk:
        if any(apk.namelist().count(n) != 1 for n in (CORE, RECORD)):
            raise ValueError('Expected exactly one runtime library and one runtime record')
        if (json.loads(apk.read(RECORD)) != expected
                or hashlib.sha256(apk.read(CORE)).hexdigest() != expected['sha256']):
            raise ValueError('Packaged runtime failed verification')
