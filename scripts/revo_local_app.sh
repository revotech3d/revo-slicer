#!/bin/bash
# [r]evo Slicer, local macOS builds only: copies the freshly built bundle to "[r]evo Slicer.app" next to it and
# signs it. With a code-signing identity in the keychain (REVO_SIGN_IDENTITY, or the first one found) macOS keeps
# the folder permissions it granted across rebuilds; an ad-hoc signature changes with every build, so macOS asks again.
# Runs from build_release_macos.sh when the file .revo-local exists in the repository root (never on CI).
set -e
ARCH_DIR="$1"
SRC="$ARCH_DIR/OrcaSlicer/OrcaSlicer.app"
DST="$ARCH_DIR/[r]evo Slicer.app"
[ -d "$SRC" ] || { echo "revo_local_app: $SRC not found"; exit 0; }
echo "revo_local_app: code-signing identities:"
security find-identity -v -p codesigning || true
# A self-signed certificate named "Revotech Local Signing" (Keychain Access > Certificate Assistant > Create a
# Certificate, type Code Signing) is untrusted, so -v does not list it, but codesign can sign with it.
ID="${REVO_SIGN_IDENTITY:-$(security find-identity -v -p codesigning 2>/dev/null | awk -F'"' '/"/{print $2; exit}')}"
if [ -z "$ID" ] && security find-identity -p codesigning 2>/dev/null | grep -q '"Revotech Local Signing"'; then
    ID="Revotech Local Signing"
fi
rm -rf "$DST"
ditto "$SRC" "$DST"
# The process shows under the name of the executable (Activity Monitor, Dock): RevoSlicer, not OrcaSlicer.
mv "$DST/Contents/MacOS/OrcaSlicer" "$DST/Contents/MacOS/RevoSlicer"
/usr/libexec/PlistBuddy -c "Set :CFBundleExecutable RevoSlicer" "$DST/Contents/Info.plist"
if [ -n "$ID" ]; then
    echo "revo_local_app: signing with $ID"
    codesign --force --deep --sign "$ID" "$DST"
else
    echo "revo_local_app: no signing identity, ad-hoc signature"
    codesign --force --deep --sign - "$DST"
fi
codesign --verify --deep --strict "$DST" && echo "revo_local_app: $DST ready"
