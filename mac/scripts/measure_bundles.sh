# Sourced by measure_s*.sh before creating either temporary bundle.
lsregister=/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister
blank_dir="$dir/app.noindex"
blank="$blank_dir/BlankMenuApp.app/Contents"
cleanup_bundles() {
    "$lsregister" -u "$blank_dir/BlankMenuApp.app" >/dev/null 2>&1 || true
    "$lsregister" -u build/mac/selftest.noindex/Mica.app >/dev/null 2>&1 || true
    rm -rf "$blank_dir" build/mac/selftest.noindex
}
trap cleanup_bundles EXIT
bash mac/scripts/build_app.sh --selftest
