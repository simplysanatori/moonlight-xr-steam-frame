#!/bin/bash
# launcher/build.sh in a made-up tree (a two-file moonlight-qt, stubs for qmake6 and pkg-config, the real make): a stock
# file whose patch is gone is compiled again, one that was never patched is not. No launcher is built. GPLv3.
set -uo pipefail
here="$(cd "$(dirname "$0")" && pwd)"; root="$here/../.."
for tool in git make patch rsync sha256sum; do command -v $tool >/dev/null || { echo "SKIP: no $tool"; exit 77; }; done
t="$(mktemp -d)"; trap 'rm -rf "$t"' EXIT
fails=0
is() { if [ "$2" = "$3" ]; then echo "ok: $1"; else echo "FAIL: $1: wanted [$3], have [$2]" >&2; fails=$((fails+1)); fi; }
r="$t/root"; sub="$r/third_party/moonlight-qt"
mkdir -p "$r"/launcher/{patches,src,qml,res} "$r"/xr/core "$r"/backend "$r"/report "$r"/assets/branding "$r"/docs "$sub"/app/{streaming,gui,res} \
    "$sub/moonlight-common-c/moonlight-common-c/src" "$t/bin"
cp "$root/launcher/build.sh" "$root/launcher/whats-new.sh" "$r/launcher/"
for f in $(grep '^BINDCORE=' "$root/launcher/build.sh" | grep -oE '(xr/core|backend|report)/[a-z_.]+') launcher/src/x.cpp launcher/qml/X.qml \
         launcher/res/x.svg assets/branding/icon-256.png; do echo x > "$r/$f"; done
echo 1.0 > "$r/VERSION"; printf '# Changelog\n' > "$r/docs/CHANGELOG.md"
echo stock-a > "$sub/app/a.cpp"; echo stock-b > "$sub/app/b.cpp"
touch "$sub/moonlight-qt.pro" "$sub/app/app.pro" "$sub/moonlight-common-c/moonlight-common-c/src/Limelight.h"
git -C "$sub" init -q && git -C "$sub" -c user.name=x -c user.email=x@example.invalid commit -q --allow-empty -m x
find "$sub" -exec touch -d 2020-01-01 {} +
for n in a b; do
    printf -- '--- a/app/%s.cpp\n+++ b/app/%s.cpp\n@@ -1 +1 @@\n-stock-%s\n+patched-%s\n' $n $n $n $n > "$t/$n.patch"
done
printf '#!/bin/bash\nexit 0\n' > "$t/bin/pkg-config"
cat > "$t/bin/qmake6" <<'Q'
#!/bin/bash
mkdir -p app
printf 'app/moonlight: a.o b.o\n\tcat a.o b.o > $@\n%%.o: ../src/app/%%.cpp\n\tcp $< $@\n\techo $* >> compiled\n' > Makefile
Q
chmod +x "$t"/bin/*
build() { # patches in force -> $made: the binary's text, $compiled: the files make compiled
    rm -f "$r"/launcher/patches/*; for n in "$@"; do cp "$t/$n.patch" "$r/launcher/patches/"; done
    rm -f "$r/build-launcher/obj/compiled"; sleep 0.05
    PATH="$t/bin:$PATH" NO_BUNDLE=1 SKIP_AUDIT=1 BUILD_DIR=build-launcher "$r/launcher/build.sh" > "$t/out" 2>&1 || { cat "$t/out"; echo "FAIL: build.sh" >&2; exit 1; }
    made="$(tr '\n' ' ' < "$r/build-launcher/moonlight-xr-launcher")"
    compiled="$(sort "$r/build-launcher/obj/compiled" 2>/dev/null | tr '\n' ' ')"
}
touch "$t/none.patch"
build a none; is "a patched file" "$made" "patched-a stock-b "
build none; is "its patch taken out: the stock file is compiled again" "$made" "stock-a stock-b "
is "and the file no patch ever changed is not" "$compiled" "a "
build a b; is "patched again, with the other one" "$made" "patched-a patched-b "
rm -f "$r/build-launcher/.patched"
build none; is "a tree from before the list of patched files is compiled whole" "$compiled" "a b "
is "with the stock files" "$made" "stock-a stock-b "
[ $fails = 0 ]
