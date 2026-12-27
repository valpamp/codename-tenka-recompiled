"""Package an OpenBIOS-only Windows or Linux release of Codename: Tenka - Recompiled.

The framework's package_title_release.py always compiles the retail SCPH-1001
BIOS into the executable; this project ships OpenBIOS only, so this script
packages a normal release build instead. It follows the same staging steps
(executable, launcher assets, OpenBIOS and its notice, game.toml, the build's
own mod catalog with framework exclusions and the developer-channel filter,
licences, README, START_HERE.txt) and refuses to package saves, settings,
replays, disc or BIOS images, generated C or local paths.

Build first, from the repository root:
    python psxrecomp/tools/title.py build --project-root . --mode release \
        --cmake-arg=-DPSXRECOMP_BIOS_STEMS=OpenBIOS --cmake-arg=-DPSX_RELEASE_CHANNEL=public
then run, with the same Python:
    python -I packaging/make_release.py . [build folder, default build/release]
The build folder's cache/ must hold the compiled overlays of exactly one build
tag (psxrecomp/tools/aot_overlay_pipeline.py with aot/overlays.json).
Output: dist/Codename-Tenka-Recompiled-v<VERSION>-windows-x64.zip and .sha256.
The zip is flat (program at the top, no wrapper folder) with recomplauncher.json
beside the program, as RecompLauncher's developer guide asks.

A build folder with a Linux program gives -linux-x64.tar.gz instead: the same
contents without recomplauncher.json (it names the Windows program), and the
archive keeps the executable permission but no user name. Build it on the oldest
system it should run on; the script prints the glibc version it needs.
"""
import sys, os, shutil, subprocess, zipfile, hashlib, tomllib, tarfile, gzip, re, getpass, platform
from pathlib import Path
root = Path(sys.argv[1]).resolve(); fw = root / 'psxrecomp'; ui = root / 'recomp-ui'
build = (root / (sys.argv[2] if len(sys.argv) > 2 else 'build/release')).resolve()
version = (root / 'VERSION').read_text().strip()
name = 'Codename-Tenka-Recompiled'
out = root / 'dist'; stage = root / 'build/package-stage' / name
if stage.parent.exists(): shutil.rmtree(stage.parent)
stage.mkdir(parents=True); out.mkdir(exist_ok=True)
def cp(src, rel):
    d = stage / rel; d.parent.mkdir(parents=True, exist_ok=True); shutil.copy2(src, d)
exe = 'Codename_-_Tenka__USA___Rev_1_.exe'
linux = not (build / exe).is_file() and (build / exe[:-4]).is_file()
if linux: exe = exe[:-4]
target, lib = ('linux-x64', '.so') if linux else ('win-x64', '.dll')
cp(build / exe, exe)
cp(build / 'psx_game_version.txt', 'psx_game_version.txt')
assert (build / 'psx_game_version.txt').read_text().strip() == version, 'build is older than VERSION'
assert 'PSX_RELEASE_CHANNEL:STRING=public' in (build / 'CMakeCache.txt').read_text(), 'build/release was not configured with -DPSX_RELEASE_CHANNEL=public'
assert 'PSXRECOMP_BIOS_STEMS:STRING=OpenBIOS\n' in (build / 'CMakeCache.txt').read_text(), 'build/release is not OpenBIOS-only'
shutil.copytree(build / 'assets', stage / 'assets')
cp(build / 'bios/openbios.bin', 'bios/openbios.bin'); cp(build / 'bios/OpenBIOS.LICENSE', 'bios/OpenBIOS.LICENSE')
cp(root / 'game.toml', 'game.toml')
# The game code that loads from the disc, compiled: without it busy rooms drop to 20 fps.
tags = [p for p in (build / 'cache/SCUS-94409/gcc' / target).iterdir() if p.is_dir()]
assert len(tags) == 1, f'expected the compiled overlays of one build tag, found {len(tags)}'
for p in sorted(tags[0].iterdir()):
    assert p.suffix in (lib, '.ranges', '.ok'), f'unexpected cache file {p.name}'
    cp(p, p.relative_to(build).as_posix())
py = sys.executable
subprocess.run([py, fw / 'tools/release_stage.py', 'stage-mods', '--build-path', build,
                '--stage', stage, '--runtime-target', 'psx-runtime'], check=True)
for forbidden in ('psx.enhancement.cd-speed', 'psx.enhancement.fast-loading'):
    shutil.rmtree(stage / 'mods/bundled' / forbidden, ignore_errors=True)
subprocess.run([py, fw / 'tools/mod_channel_filter.py', stage / 'mods/bundled'], check=True)
for p in list((stage / 'mods').iterdir()):
    if p.name not in ('bundled', 'texture-packs'):
        print('dropping non-catalog mods entry', p.name)
        shutil.rmtree(p) if p.is_dir() else p.unlink()
assert not [f for f in (stage / 'mods/texture-packs').rglob('*') if f.is_file()], 'texture pack files present'
lic = stage / 'licenses'; lic.mkdir(exist_ok=True)
for f in sorted((fw / 'runtime/licenses').iterdir()):
    if f.is_file(): shutil.copy2(f, lic / f.name)
shutil.copy2(fw / 'LICENSE', lic / 'psxrecomp-LICENSE')
shutil.copy2(fw / 'PERMISSIONS.md', lic / 'psxrecomp-PERMISSIONS.md')
if (fw / 'THIRD_PARTY_ATTRIBUTION.md').is_file():
    shutil.copy2(fw / 'THIRD_PARTY_ATTRIBUTION.md', lic / 'psxrecomp-THIRD_PARTY_ATTRIBUTION.md')
shutil.copy2(ui / 'LICENSE', lic / 'recomp-ui-LICENSE')
for sub in ('fonts', 'img'):
    n = ui / 'assets/common' / sub / 'NOTICE.md'
    if n.is_file(): shutil.copy2(n, stage / 'assets' / sub / 'NOTICE.md')
cp(root / 'README.md', 'README.md'); cp(root / 'LICENSE', 'LICENSE')
# RecompLauncher setup file: at the top of the zip, next to the program.
import json
if not linux:
    rl = json.loads((root / 'packaging/recomplauncher.json').read_text(encoding='utf-8'))
    assert all((stage / prog).is_file() for prog in rl['start']['program']), 'recomplauncher.json names a missing program'
    cp(root / 'packaging/recomplauncher.json', 'recomplauncher.json')
shutil.copytree(root / 'docs/screenshots', stage / 'docs/screenshots')
start = 'START_HERE-linux.txt' if linux else 'START_HERE.txt'
text = (root / 'packaging/release' / start).read_text(encoding='utf-8').replace('@VERSION@', version)
(stage / 'START_HERE.txt').write_text(text if linux else text.replace('\n', '\r\n'), encoding='utf-8', newline='')
# Gates: nothing personal, no disc or retail BIOS, no generated C.
# Personal strings to refuse live in a git-ignored file, one per line.
private = root / 'packaging/private-strings.txt'
needles = ['C:\\Users', 'C:/Users', 'C:\\Tenka', 'C:/Tenka', '/c/Tenka']
if private.is_file(): needles += [s.strip() for s in private.read_text(encoding='utf-8').splitlines() if s.strip()]
else: print('note: packaging/private-strings.txt not found, only local paths are checked')
# Compilers can store the build folder, and on Linux that often holds the login name.
if linux: needles += ['/home/', '/opt/tenka', getpass.getuser(), platform.node()]
bad = []
for p in stage.rglob('*'):
    r = p.relative_to(stage).as_posix(); low = r.lower()
    if p.is_dir(): continue
    if (low.endswith(('.bin', '.cue', '.iso', '.img', '.mcd', '.mcr', '.pst', '.psxrpl', '.thumb', '.c', '.bak', '.ini', '.log'))
        and low != 'bios/openbios.bin') or 'state.toml' in low or 'settings.toml' in low \
        or 'keybinds' in low or '/saves/' in '/' + low or '/replays/' in '/' + low:
        bad.append(r)
    if p.suffix.lower() in ('.txt', '.toml', '.md', '.json', '.ini', '.cfg'):
        t = p.read_text(encoding='utf-8', errors='replace')
        for needle in needles:
            if needle.lower() in t.lower(): bad.append(r + ' contains ' + needle)
    if p.suffix.lower() in ('.exe', '.dll', '.so', '.ranges') or r == exe:
        blob = p.read_bytes().lower()
        if r == exe: assert b'scus-94409' in blob, 'the search for private strings does not work'
        for needle in needles:
            if any(needle.lower().encode(e) in blob for e in ('utf-8', 'utf-16-le')): bad.append(r + ' contains ' + needle)
if bad: sys.exit('GATE FAILED:\n  ' + '\n  '.join(bad))
assert (stage / 'bios/openbios.bin').stat().st_size == 524288, 'unexpected OpenBIOS size'
zname = out / (f'{name}-v{version}-linux-x64.tar.gz' if linux else f'{name}-v{version}-windows-x64.zip')
if zname.exists(): zname.unlink()
if linux:
    needs = set()
    for p in [stage / exe, *stage.rglob('*.so')]:
        dump = subprocess.run(['objdump', '-T', p], check=True, capture_output=True, text=True).stdout
        needs |= set(re.findall(r'GLIBC_([0-9.]+)', dump))
    print('needs glibc', max(needs, key=lambda v: [int(x) for x in v.split('.')]), 'or later')
    def plain(t):   # no user or group names; only the program is executable
        t.uid = t.gid = 0; t.uname = t.gname = ''; t.mode = 0o755 if t.name == exe else 0o644
        return t
    with open(zname, 'wb') as raw, gzip.GzipFile('', 'wb', 9, raw, mtime=0) as gz, tarfile.open(fileobj=gz, mode='w') as z:
        for p in sorted(stage.rglob('*')):
            if p.is_file(): z.add(p, p.relative_to(stage).as_posix(), filter=plain)
else:
    with zipfile.ZipFile(zname, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for p in sorted(stage.rglob('*')):
            if p.is_file(): z.write(p, p.relative_to(stage).as_posix())  # flat: program at the zip root
h = hashlib.sha256(zname.read_bytes()).hexdigest()
Path(str(zname) + '.sha256').write_bytes(f'{h}  {zname.name}\n'.encode())
print('PACKAGED', zname, zname.stat().st_size // 1024, 'KB', h)
