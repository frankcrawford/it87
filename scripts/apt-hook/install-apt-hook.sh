#!/bin/sh
#
# install-apt-hook.sh - run dkms-autobuild.sh after each apt or dpkg run.
#
# Usage:   scripts/apt-hook/install-apt-hook.sh
#
# Writes:  /etc/apt/apt.conf.d/99-it87-dkms
#
# Notes:
#   - Debian and Ubuntu only.
#   - The hook holds the full path of the repository.
#     Run this again if you move it.

set -e

HOOK_DIR=$(cd "$(dirname "$0")" && pwd)
TARGET=/etc/apt/apt.conf.d/99-it87-dkms

sudo tee "$TARGET" >/dev/null <<EOF
// Auto-build the it87 DKMS module after any apt/dpkg run so a
// newly installed kernel (and later, its headers) gets picked up
// without a manual build.
DPkg::Post-Invoke {"if [ -x $HOOK_DIR/dkms-autobuild.sh ]; then $HOOK_DIR/dkms-autobuild.sh; fi"; };
EOF

echo "Installed $TARGET"
cat "$TARGET"
