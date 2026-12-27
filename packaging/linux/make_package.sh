#!/usr/bin/env bash
# make_package.sh: build and package the Linux release inside Ubuntu 22.04, so
# that it also runs on systems older than this one.
#
# Needs Podman, rsync, objdump (binutils), Python 3.11 or later, the submodules
# with the framework patch applied, and your own disc image in disc/.
# The first run downloads about 1 GB and takes 10 to 20 minutes.
# Works on a copy in build/linux-package/; the result goes to dist/.
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")/../.."
root=$PWD work=$PWD/build/linux-package jobs=${JOBS:-$(nproc)} image=tenka-linux-build

for tool in podman rsync objdump python3; do
    command -v $tool >/dev/null || { echo "missing: $tool"; exit 1; }
done
python3 -c 'import tomllib' 2>/dev/null || { echo "Python 3.11 or later is needed"; exit 1; }
git -C psxrecomp apply --reverse --check "$root/patches/psxrecomp-local.patch" 2>/dev/null ||
    { echo "patches/psxrecomp-local.patch is not applied to psxrecomp/ (see README.md)"; exit 1; }

mkdir -p "$work/src" "$work/out" dist
rsync -a --delete --exclude /build --exclude /dist --exclude /saves \
    --exclude /psxrecomp/recompiler/build ./ "$work/src/"
podman build -t $image packaging/linux
# The source is /src in there, so no folder of this PC ends up in the program.
run() {
    podman run --rm --network="$1" -v "$work/src:/src" -v "$work/out:/out" -w /src \
        -e CC=clang -e CXX=clang++ -e JOBS="$jobs" $image bash -ec "$2"
}

echo "Building the program (messages: build/linux-package/out/build.log)"
run slirp4netns 'git config --global --add safe.directory "*"
python3 psxrecomp/tools/title.py build --project-root . --mode release --jobs "$JOBS" \
    --cmake-arg=-DPSXRECOMP_BIOS_STEMS=OpenBIOS --cmake-arg=-DPSX_RELEASE_CHANNEL=public' \
    >"$work/out/build.log" 2>&1

echo "Compiling the game code that loads from the disc (messages: build/linux-package/out/aot.log)"
run none 'rm -rf /out/stage build/release/cache; mkdir -p /out/work /out/stage /out/cc
python3 psxrecomp/tools/aot_overlay_pipeline.py release --profile aot/overlays.json \
    --game-toml game.toml --runtime-build-dir build/release \
    --recompiler psxrecomp/recompiler/build/psxrecomp-game --work-dir /out/work \
    --stage /out/stage --compiler-cache /out/cc --gcc "$(command -v gcc)" \
    --workers "$JOBS" --cps --reuse
cp -r /out/stage/cache build/release/' >"$work/out/aot.log" 2>&1

python3 -I "$work/src/packaging/make_release.py" "$work/src"
package=Codename-Tenka-Recompiled-v$(cat VERSION)-linux-x64.tar.gz
cp "$work/src/dist/$package" "$work/src/dist/$package.sha256" dist/
echo "Done: dist/$package"
