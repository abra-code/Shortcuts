#!/bin/bash
# build.sh - builds Shortcuts (the editor, with the Observer embedded) and checks what it built.
#
# Usage: ./build.sh [debug|ship] [xcodebuild action] [more xcodebuild arguments...]
#   debug  the Development configuration
#   ship   the Deployment configuration (the default)
#   The action defaults to build. Further arguments go to xcodebuild as given,
#   for example CODE_SIGNING_ALLOWED=NO.
#
# One xcodebuild of Shortcuts.xcodeproj: its target dependency builds the Observer
# (ShortcutObserver/ShortcutObserver.xcodeproj) into the same build folder first.
# After a build, the Observer embedded in the app must be the one this
# configuration built; the "Copy Observer" phase names a fixed path, so a ship
# build could otherwise carry a debug or stale Observer.

IN_CONFIG="${1:-ship}"
IN_ACTION="${2:-build}"
if [ "$#" -gt 2 ]; then
    shift 2
else
    set --
fi

case "$IN_CONFIG" in
    debug|Development) BUILD_CONFIG="Development" ;;
    ship|Deployment) BUILD_CONFIG="Deployment" ;;
    *)
        echo "build.sh: unknown configuration \"$IN_CONFIG\" (use debug or ship)" >&2
        exit 2
        ;;
esac

SCRIPT_DIR="$(CDPATH= cd -P -- "$(/usr/bin/dirname -- "$0")" && pwd)"
if [ -z "$SCRIPT_DIR" ]; then
    echo "build.sh: cannot find the folder of this script" >&2
    exit 1
fi
CDPATH= cd -P -- "$SCRIPT_DIR"
cd_status=$?
if [ "$cd_status" -ne 0 ]; then
    echo "build.sh: cannot change to $SCRIPT_DIR" >&2
    exit 1
fi

printf '\n--------------------------------------------------------------------\n'
echo "Building Shortcuts: $BUILD_CONFIG, $IN_ACTION, in $SCRIPT_DIR"

/usr/bin/xcodebuild -project Shortcuts.xcodeproj -alltargets -configuration "$BUILD_CONFIG" "$IN_ACTION" "$@"
build_status=$?
if [ "$build_status" -ne 0 ]; then
    echo "build.sh: xcodebuild $IN_ACTION of the $BUILD_CONFIG configuration failed (exit $build_status)" >&2
    if [ "$BUILD_CONFIG" = "Deployment" ]; then
        echo "  If the \"Copy Observer\" phase failed: it copies build/Development/ShortcutObserver.app, which a clean removes." >&2
    fi
    exit "$build_status"
fi

if [ "$IN_ACTION" != "build" ]; then
    exit 0
fi

# The Observer this configuration built, and the copy embedded in the app
BUILT_OBSERVER="build/$BUILD_CONFIG/ShortcutObserver.app"
APP="build/$BUILD_CONFIG/Abracode Shortcuts.app"
EMBEDDED_OBSERVER="$APP/Contents/Library/LoginItems/ShortcutObserver.app"

if [ ! -d "$APP" ]; then
    echo "build.sh: the build succeeded but $APP is missing" >&2
    exit 1
fi
if [ ! -f "$BUILT_OBSERVER/Contents/MacOS/ShortcutObserver" ]; then
    echo "build.sh: the build succeeded but $BUILT_OBSERVER is missing or has no executable" >&2
    exit 1
fi
if [ ! -f "$EMBEDDED_OBSERVER/Contents/MacOS/ShortcutObserver" ]; then
    echo "build.sh: the app has no embedded Observer at $EMBEDDED_OBSERVER" >&2
    exit 1
fi

# The executables are compared by their Mach-O UUIDs, one per architecture: the
# linker makes new ones for every link, and signing (which re-signs the embedded
# copy when the app is signed with --deep) keeps them. A byte comparison would fail
# on every signed build.
observer_uuids() {
    local uuids
    uuids="$(/usr/bin/dwarfdump --uuid "$1")"
    local dump_status=$?
    if [ "$dump_status" -ne 0 ] || [ -z "$uuids" ]; then
        return 1
    fi
    # "UUID: <uuid> (<arch>) <path>": keep the uuid and the architecture
    printf '%s\n' "$uuids" | /usr/bin/awk '{ print $2, $3 }' | /usr/bin/sort
}

built_uuids="$(observer_uuids "$BUILT_OBSERVER/Contents/MacOS/ShortcutObserver")"
built_status=$?
embedded_uuids="$(observer_uuids "$EMBEDDED_OBSERVER/Contents/MacOS/ShortcutObserver")"
embedded_status=$?
if [ "$built_status" -ne 0 ] || [ "$embedded_status" -ne 0 ] || [ -z "$built_uuids" ]; then
    echo "build.sh: cannot read the Mach-O UUIDs of the Observer executables (dwarfdump --uuid)" >&2
    exit 1
fi
if [ "$built_uuids" != "$embedded_uuids" ]; then
    echo "build.sh: the Observer embedded in $APP is not the one the $BUILD_CONFIG build made ($BUILT_OBSERVER)." >&2
    echo "  Check the \"Copy Observer\" phase of Shortcuts.xcodeproj: it should copy the built product of this configuration." >&2
    exit 1
fi

echo "build.sh: $APP built, with the $BUILD_CONFIG Observer embedded"
exit 0
