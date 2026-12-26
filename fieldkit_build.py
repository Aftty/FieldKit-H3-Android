"""Build the English FieldKit H3 APK from source."""
import re
import argparse, hashlib, json, os, subprocess, sys, zipfile
import xml.etree.ElementTree as ET
from pathlib import Path
sys.path.insert(0,'tools')
import steam_libs,launcher_strings,fieldkit_core
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--check", action="store_true", help="Compile resources and Kotlin only")
parser.add_argument("--offline", action="store_true", help="Use cached Steam dependencies")
args=parser.parse_args()
kit=Path(os.environ['ANDROID_HOME'])
bt=Path(os.getenv('ANDROID_BT',kit/'build-tools/36.0.0'))
api=Path(os.getenv('ANDROID_JAR',kit/'platforms/android-36/android.jar'))
kt=Path(os.environ['KOTLIN_HOME'])
r8=Path(os.getenv('R8_JAR','r8.jar'))
if hashlib.sha256(r8.read_bytes()).hexdigest() != "3b4de3053885da105e39c15212261d22653d6d1b5eb92323dd04ae913cc8286f":
    raise RuntimeError("Unexpected R8 jar")
src=Path('android-app/src/main')
version = ET.parse(src/'AndroidManifest.xml').getroot().attrib['{http://schemas.android.com/apk/res/android}versionName']
w=Path('fieldkit-out')
w.mkdir(exist_ok=True)
def run(*a):
    print('>',a[0],flush=True)
    subprocess.run(list(map(str,a)),check=True)
env=os.environ
env['JAVA_OPTS']='-Xmx4800m -XX:ActiveProcessorCount=4'
jars=steam_libs.for_apk(download=not args.offline)
run(bt/'aapt2','compile','--dir',src/'res','-o',w/'res.zip')
run(bt/'aapt2','link','-I',api,'--manifest',src/'AndroidManifest.xml','--min-sdk-version','31','--target-sdk-version','35','-R',w/'res.zip','--auto-add-overlay','--output-text-symbols',w/'R.txt','-o',w/'base.apk')
launcher_strings.r_kotlin(w/'R.txt',w/'R.kt')
run(kt/'bin/kotlinc','-jvm-target','17','-classpath',os.pathsep.join(map(str,[api,*jars])),w/'R.kt',src/'kotlin','-d',w/'classes.jar')
if args.check:
    sys.exit(0)
native = Path('work/apk_build/lib/arm64-v8a')
core = (native/'libmachlator.so').read_bytes()
if not fieldkit_core.exports(core) or any(m not in core for m in fieldkit_core.HITMAN_MARKERS):
    raise ValueError('Rebuild the H3 runtime with tools/build_native.py')
record = {'sha256': hashlib.sha256(core).hexdigest(), 'source': 'custom'}
run('java','-Xmx4800m','-XX:ActiveProcessorCount=4','-cp',r8,'com.android.tools.r8.D8','--lib',api,'--min-api','31','--output',w/'dex.zip',w/'classes.jar',kt/'lib/kotlin-stdlib.jar',*jars)
unsigned=w/'unsigned.apk'
unsigned.write_bytes((w/'base.apk').read_bytes())

with zipfile.ZipFile(unsigned,'a',zipfile.ZIP_DEFLATED) as o, zipfile.ZipFile(w/'dex.zip') as d:
    libs = [native / ('lib' + name + '.so') for name in
            ('machlator','mlr_fsr4lite','mlr_steamhost','mlr_vkhook','mlr_sqlite3','fieldkitko')]
    for lib in libs + steam_libs.native_for_apk(download=not args.offline):
        o.write(lib, 'lib/arm64-v8a/' + lib.name, compress_type=zipfile.ZIP_STORED)
    services = {}
    for lib in jars:
        with zipfile.ZipFile(lib) as z:
            for name in z.namelist():
                if name.startswith('META-INF/services/') and not name.endswith('/'):
                    services[name] = services.get(name, b'') + z.read(name).rstrip() + b'\n'
                elif re.fullmatch(r'(META-INF/)?(LICEN[SC]E|NOTICE)[^/]*', name, re.I):
                    o.writestr(f'assets/licenses/Steam-{lib.stem}-{Path(name).name}',z.read(name))
    for name, data in services.items():
        o.writestr(name,data)
    o.writestr('assets/licenses/Steam-LIBRARIES.txt',steam_libs.NOTICE)
    for source, dest in [('COPYING','GPL-3.0'),('LICENSE','Machlator-MIT'),('THIRD_PARTY_NOTICES.md','Notices'),
                         ('pc/korean/THIRD_PARTY_NOTICES.txt','Korean-converter'),
                         ('runtime/third_party/fsr3/LICENSE.txt','FSR3'),
                         ('runtime/third_party/ffx_api/LICENSE.md','FidelityFX-API'),
                         ('runtime/third_party/fsr4lite/AMD-FidelityFX-SDK-MIT.txt','AMD'),
                         ('runtime/third_party/fsr4lite/LICENSE','FSR4Lite'),
                         (kt/'license/LICENSE.txt','Kotlin'),(kt/'license/NOTICE.txt','Kotlin-Notice')]:
        o.write(source,'assets/licenses/'+dest+'.txt')
    o.writestr(fieldkit_core.RECORD, json.dumps(record, sort_keys=True))
    for n in d.namelist():
        if n.endswith('.dex'):o.writestr(n,d.read(n))
    o.write('h3-files.tsv','assets/h3-files.tsv')

run(bt/'zipalign','-P','16','-f','4',unsigned,w/'aligned.apk')
key=Path(os.getenv("FIELDKIT_KEYSTORE",w/'local.p12'))
if not key.exists() and 'FIELDKIT_KEYSTORE' not in env:
    run('keytool','-genkeypair','-keystore',key,'-storepass','android','-keypass','android','-storetype','PKCS12','-alias','test','-keyalg','RSA','-keysize','3072','-validity','3650','-dname','CN=FieldKit Local Test')

env.setdefault('FIELDKIT_STORE_PASS','android')
out=w/f'FieldKit-H3-{version}.apk'
run(bt/'apksigner','sign','--ks',key,'--ks-pass','env:FIELDKIT_STORE_PASS','--out',out,w/'aligned.apk')
run(bt/'apksigner','verify','--verbose',out)
run(bt/'zipalign','-c','-P','16','4',out)
fieldkit_core.verify(out, record)
with zipfile.ZipFile(out) as apk:
    tool = apk.read("lib/arm64-v8a/libfieldkitko.so")
    if (tool != (native/'libfieldkitko.so').read_bytes() or tool[16:20] != b'\x03\x00\xb7\x00'
            or b'/system/bin/linker64\0' not in tool or b'FKKO matched=' not in tool):
        raise ValueError("Missing or invalid offline Android ARM64 converter")

print('Verified',out,record['sha256'])
