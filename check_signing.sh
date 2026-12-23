#!/bin/bash
# check_signing.sh - prints how Shortcuts, the Observer embedded in it and a
# contextual menu plug-in are signed, and with --release fails unless the app
# and its Observer are signed the way a release must be.
#
# Usage: ./check_signing.sh [--release] [app] [plug-in]
#   app      default: build/Deployment/Abracode Shortcuts.app beside this script
#   plug-in  default: /Library/Contextual Menu Items/OnMyCommandCM.plugin
#
# For each of the three it prints: whether the signature verifies, the signing
# authority and Team ID, the code signing flags (the hardened runtime is the
# "runtime" flag), whether a notarization ticket is stapled, and the entitlements.
#
# --release requires, of the app and of the Observer: a signature that verifies,
# the hardened runtime, one and the same Team ID, and no get-task-allow
# entitlement (the mark of a debug build); and of the app a stapled notarization
# ticket. The plug-in is reported only: the Observer decides at load time which
# plug-ins it admits.
#
# Changes nothing. Run it outside a sandbox: inside one, codesign cannot reach
# the system's trust services and reports valid signatures as invalid.
#
# Exit status: 0 reported (and, with --release, all requirements met),
# 1 a release requirement is not met, 2 a usage error or no app to examine.

RELEASE=0
if [ "$1" = "--release" ]; then
    RELEASE=1
    shift
fi
if [ "$#" -gt 2 ]; then
    echo "usage: ./check_signing.sh [--release] [app] [plug-in]" >&2
    exit 2
fi
# An option in any other place would be taken for a path and its check skipped,
# and an empty path (an unset variable) would examine the default bundle instead
for arg in "$@"; do
    case "$arg" in
        -*|"")
            echo "check_signing.sh: unexpected argument \"$arg\" (--release goes first; a path cannot be empty or start with -)" >&2
            exit 2
            ;;
    esac
done

SCRIPT_DIR="$(CDPATH= cd -P -- "$(/usr/bin/dirname -- "$0")" && pwd)"
if [ -z "$SCRIPT_DIR" ]; then
    echo "check_signing.sh: cannot find the folder of this script" >&2
    exit 2
fi

APP="${1:-$SCRIPT_DIR/build/Deployment/Abracode Shortcuts.app}"
PLUGIN="${2:-/Library/Contextual Menu Items/OnMyCommandCM.plugin}"
OBSERVER="$APP/Contents/Library/LoginItems/ShortcutObserver.app"

if [ ! -d "$APP" ]; then
    echo "check_signing.sh: no app at $APP (build it with ./build.sh ship, or name one)" >&2
    exit 2
fi

# What report_bundle found, for the release requirements
R_VERIFIED=0
R_RUNTIME=0
R_TEAM=""
R_TICKET=0
R_DEBUG=0
R_ENTITLEMENTS_READ=0
R_NO_TRUST=0

# Prints the signature of the bundle at $2 under the heading $1 and sets the R_ variables.
# $3 is "nested" for code inside an app, which the app's notarization ticket covers.
report_bundle() {
    local label="$1"
    local path="$2"
    local nested="$3"
    R_VERIFIED=0
    R_RUNTIME=0
    R_TEAM=""
    R_TICKET=0
    R_DEBUG=0
    R_ENTITLEMENTS_READ=0

    echo "$label: $path"

    local details
    details="$(/usr/bin/codesign -d --verbose=2 "$path" 2>&1)"
    local details_status=$?
    if [ "$details_status" -ne 0 ]; then
        echo "  not signed, or codesign cannot read it: $details"
        return
    fi

    local verify_output
    verify_output="$(/usr/bin/codesign --verify --strict "$path" 2>&1)"
    local verify_status=$?
    if [ "$verify_status" -eq 0 ]; then
        R_VERIFIED=1
        echo "  signature:          verifies"
    else
        echo "  signature:          DOES NOT VERIFY"
        printf '%s\n' "$verify_output" | /usr/bin/sed 's/^/    /'
    fi

    local authority
    authority="$(printf '%s\n' "$details" | /usr/bin/sed -n 's/^Authority=//p' | /usr/bin/head -n 1)"
    if [ -z "$authority" ]; then
        authority="none (ad hoc or unsigned)"
    fi
    if [ "$authority" = "(unavailable)" ]; then
        R_NO_TRUST=1
    fi
    echo "  authority:          $authority"

    R_TEAM="$(printf '%s\n' "$details" | /usr/bin/sed -n 's/^TeamIdentifier=//p' | /usr/bin/head -n 1)"
    if [ "$R_TEAM" = "not set" ]; then
        R_TEAM=""
    fi
    echo "  Team ID:            ${R_TEAM:-none}"

    # codesign -d describes only the architecture this Mac runs, so each one is asked
    # for by name, from "Format=app bundle with Mach-O universal (x86_64 arm64)"
    local archs
    archs="$(printf '%s\n' "$details" | /usr/bin/sed -n 's/^Format=.*Mach-O [^(]*(\([^)]*\))$/\1/p' | /usr/bin/head -n 1)"
    if [ -n "$archs" ]; then
        R_RUNTIME=1
        R_ENTITLEMENTS_READ=1
    fi
    local flags=""
    local entitlements_xml=""
    local arch
    for arch in $archs; do
        # "CodeDirectory v=20500 size=578 flags=0x10000(runtime) hashes=..."
        local arch_flags
        arch_flags="$(/usr/bin/codesign -d --verbose=2 -a "$arch" "$path" 2>&1 | /usr/bin/sed -n 's/^CodeDirectory .*flags=\([^ ]*\).*/\1/p' | /usr/bin/head -n 1)"
        case "$arch_flags" in
            *[\(,]runtime[,\)]*) ;;
            *) R_RUNTIME=0 ;;
        esac
        flags="${flags:+$flags, }$arch ${arch_flags:-unknown}"

        local arch_entitlements
        arch_entitlements="$(/usr/bin/codesign -d --entitlements - --xml -a "$arch" "$path" 2>/dev/null)"
        local entitlements_status=$?
        if [ "$entitlements_status" -ne 0 ]; then
            R_ENTITLEMENTS_READ=0
        fi
        case "$arch_entitlements" in
            *'get-task-allow</key><true/>'*) R_DEBUG=1 ;;
        esac
        # Printed once; normally the same for every architecture
        if [ -z "$entitlements_xml" ]; then
            entitlements_xml="$arch_entitlements"
        fi
    done
    echo "  flags:              ${flags:-none}"
    if [ "$R_RUNTIME" -eq 1 ]; then
        echo "  hardened runtime:   on"
    else
        echo "  hardened runtime:   OFF"
    fi

    # codesign prints "stapled" for any ticket file, even one left from before the app
    # was signed again, so macOS must also accept the present signature as notarized.
    # A damaged ticket file is not noticed: only "stapler validate" reads it.
    local ticket_present=0
    case "$details" in
        *"Notarization Ticket=stapled"*) ticket_present=1 ;;
    esac
    if [ "$ticket_present" -eq 1 ]; then
        /usr/bin/codesign --verify --strict -R=notarized "$path" 2>/dev/null
        local notarized_status=$?
        if [ "$notarized_status" -eq 0 ]; then
            R_TICKET=1
        fi
    fi
    if [ "$R_TICKET" -eq 1 ]; then
        echo "  notarization:       ticket stapled"
    elif [ "$ticket_present" -eq 1 ]; then
        echo "  notarization:       ticket stapled, but this signature is NOT NOTARIZED"
    elif [ "$nested" = "nested" ]; then
        echo "  notarization:       no ticket of its own (the app's ticket covers nested code)"
    else
        echo "  notarization:       no stapled ticket"
    fi

    local entitlements=""
    if [ -n "$entitlements_xml" ]; then
        entitlements="$(printf '%s' "$entitlements_xml" | /usr/bin/plutil -p - 2>/dev/null)"
    fi
    if [ "$R_ENTITLEMENTS_READ" -ne 1 ]; then
        echo "  entitlements:       codesign cannot read them"
    elif [ -n "$entitlements_xml" ] && [ -z "$entitlements" ]; then
        echo "  entitlements:       plutil cannot print them: $entitlements_xml"
    elif [ -z "$entitlements" ]; then
        echo "  entitlements:       none"
    else
        echo "  entitlements:"
        printf '%s\n' "$entitlements" | /usr/bin/sed -e '/^[{}]$/d' -e 's/^ */    /'
    fi
    if [ "$R_DEBUG" -eq 1 ]; then
        echo "  debug build:        YES (get-task-allow)"
    fi
}

FAILED=0
# Prints why a release requirement is not met and remembers it.
requirement_failed() {
    echo "check_signing.sh: not a release build: $1" >&2
    FAILED=1
}

# Checks the release requirements both the app and the Observer must meet; $1 names the bundle.
check_release_requirements() {
    if [ "$R_VERIFIED" -ne 1 ]; then
        requirement_failed "the signature of $1 does not verify"
    fi
    if [ "$R_RUNTIME" -ne 1 ]; then
        requirement_failed "$1 does not have the hardened runtime"
    fi
    if [ -z "$R_TEAM" ]; then
        requirement_failed "$1 has no Team ID (ad hoc or unsigned)"
    fi
    if [ "$R_DEBUG" -eq 1 ]; then
        requirement_failed "$1 carries get-task-allow, so it is a debug build"
    fi
    if [ "$R_ENTITLEMENTS_READ" -ne 1 ]; then
        requirement_failed "the entitlements of $1 cannot be read"
    fi
}

report_bundle "Shortcuts" "$APP"
APP_TEAM="$R_TEAM"
if [ "$RELEASE" -eq 1 ]; then
    check_release_requirements "the app"
    if [ "$R_TICKET" -ne 1 ]; then
        requirement_failed "the app has no stapled notarization ticket that covers its signature"
    fi
fi

echo
if [ -d "$OBSERVER" ]; then
    report_bundle "Observer" "$OBSERVER" nested
    if [ "$RELEASE" -eq 1 ]; then
        check_release_requirements "the embedded Observer"
        if [ "$R_TEAM" != "$APP_TEAM" ]; then
            requirement_failed "the app (${APP_TEAM:-none}) and the embedded Observer (${R_TEAM:-none}) have different Team IDs"
        fi
    fi
else
    echo "Observer: none embedded at $OBSERVER"
    if [ "$RELEASE" -eq 1 ]; then
        requirement_failed "the app has no embedded Observer"
    fi
fi

echo
if [ -d "$PLUGIN" ]; then
    report_bundle "Plug-in" "$PLUGIN"
else
    echo "Plug-in: none at $PLUGIN"
fi

if [ "$R_NO_TRUST" -eq 1 ]; then
    echo >&2
    echo "check_signing.sh: codesign could not reach the system's trust services (authority \"(unavailable)\")." >&2
    echo "  This happens inside a sandbox; the results above are not reliable. Run the script outside it." >&2
fi

if [ "$RELEASE" -eq 1 ] && [ "$FAILED" -ne 0 ]; then
    exit 1
fi
exit 0
