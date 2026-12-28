#!/bin/sh
#
# dkms-autobuild.sh - build it87 for each kernel that has no module yet.
#
# Run by:  the hook that install-apt-hook.sh writes. Runs as root.
#
# Log:     /var/log/it87-dkms-hook.log
#
# Notes:
#   - A kernel without headers is skipped, and tried again at the next run.
#   - It does not get headers: apt can still hold the dpkg lock.

MODULE=it87
LOG=/var/log/it87-dkms-hook.log

# dkms-install.sh registers the version; do nothing before the first run.
VERSION=$(dkms status -m "$MODULE" | cut -d/ -f2 | cut -d, -f1 | cut -d: -f1 | sort -V | tail -1)
[ -n "$VERSION" ] || exit 0

for d in /lib/modules/*; do
	v=$(basename "$d")
	if [ ! -e "$d/build/Makefile" ]; then
		echo "$(date -Is): kernel $v has no headers yet, skipping" >>"$LOG"
		continue
	fi
	if dkms status -m "$MODULE" -v "$VERSION" -k "$v" | grep -q ": installed"; then
		continue
	fi
	echo "$(date -Is): building $MODULE/$VERSION for kernel $v" >>"$LOG"
	dkms install --force -m "$MODULE" -v "$VERSION" -k "$v" >>"$LOG" 2>&1 \
		|| echo "$(date -Is): build/install FAILED for kernel $v" >>"$LOG"
done

exit 0
