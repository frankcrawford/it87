# apt hook (Debian and Ubuntu)

After each apt or dpkg run, the hook builds the installed `it87` DKMS module
for each kernel that has headers but no module.

```bash
sudo ./dkms-install.sh                     # first, this adds the module to DKMS
scripts/apt-hook/install-apt-hook.sh       # writes /etc/apt/apt.conf.d/99-it87-dkms
sudo rm /etc/apt/apt.conf.d/99-it87-dkms   # to remove the hook
```

| Script | Job |
|---|---|
| `install-apt-hook.sh` | Installs the hook. |
| `dkms-autobuild.sh` | Runs from the hook and builds the module. |

- The hook does not get headers. Install the headers package that follows your kernel package.
- The log is `/var/log/it87-dkms-hook.log`.
- The hook has the full path of the repository. If you move it, install the hook again.
- The hook runs a script from the repository as root. A program that can write there can get root.

The hook uses `DPkg::Post-Invoke`. See "How APT calls dpkg(1)" in the
[apt.conf(5) manual](https://manpages.debian.org/stable/apt/apt.conf.5.en.html#HOW_APT_CALLS_DPKG%281%29),
or run `man apt.conf`.
