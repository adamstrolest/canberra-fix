# canberra-fix

Fixes broken notification sounds on **Ubuntu 24.04 (Noble)** and other systems using **PipeWire** as the audio server.

## The Problem

Ubuntu 24.04 ships `libcanberra` with a broken [t64 transition](https://bugs.launchpad.net/ubuntu/+source/libcanberra/+bug/2075574). The PulseAudio backend (`libcanberra-pulse.so`) creates PA streams through PipeWire's PulseAudio compatibility layer, but the audio context terminates and sounds play silently.

This affects:
- KDE Plasma notification sounds
- GNOME system sounds
- Any application using `libcanberra` for event sounds

The bug has been [fixed in Debian](https://salsa.debian.org/gnome-team/libcanberra/-/merge_requests/10) (`0.30-13`) but Ubuntu Noble never backported the fix.

## The Solution

A lightweight shim library that **bypasses the broken PulseAudio driver entirely**. Instead of going through `libcanberra-pulse.so` → PulseAudio → PipeWire, the shim reads the sound filename from canberra's proplist and plays it directly via `pw-play` (native PipeWire).

```
Before:  libcanberra → libcanberra-pulse.so → PulseAudio compat → PipeWire (broken)
After:   libcanberra → libcanberra-ltx-shim.so → pw-play → PipeWire (works)
```

## Install

Requires `gcc`, `patchelf`, and `libcanberra-dev`:

```bash
sudo apt install gcc patchelf libcanberra-dev
git clone https://github.com/adamstrolest/canberra-fix.git
cd canberra-fix
sudo ./deploy.sh
```

If sounds don't play immediately, restart your desktop session or:
```bash
kquitapp5 plasmashell && plasmashell &
```

## Auto-Protection Against Updates

The deploy script installs an APT hook at `/etc/apt/apt.conf.d/90-canberra-fix` that automatically reapplies the fix after any `apt` operation that touches `libcanberra` packages.

To remove the hook:
```bash
sudo rm /etc/apt/apt.conf.d/90-canberra-fix
```

## Manual Reinstall

```bash
sudo ./deploy.sh
```

## What It Does

1. Compiles `canberra-ltx-shim.so` from source
2. Installs it alongside `libcanberra-pulse.so`
3. Patches `libcanberra-pulse.so` and `libcanberra-alsa.so` to load the shim via `patchelf --add-needed`
4. The shim exports LTX-prefixed symbols that shadow the original driver functions
5. When `pulse_driver_play` is called, the shim extracts the filename from the canberra proplist and plays it via `pw-play`

## Supported Event Sounds

The shim handles both direct file playback and XDG sound theme resolution:
- `canberra-gtk-play -f /path/to/sound.wav` (direct file)
- `canberra-gtk-play -i bell-window-system` (event ID → theme lookup)

## Revert

To undo the fix:
```bash
sudo rm /etc/apt/apt.conf.d/90-canberra-fix
sudo patchelf --remove-needed libcanberra-ltx-shim.so /usr/lib/x86_64-linux-gnu/libcanberra-0.30/libcanberra-pulse.so
sudo patchelf --remove-needed libcanberra-ltx-shim.so /usr/lib/x86_64-linux-gnu/libcanberra-0.30/libcanberra-alsa.so
sudo rm /usr/lib/x86_64-linux-gnu/libcanberra-0.30/libcanberra-ltx-shim.so
```

Backups of the original files are in `~/canberra-backup/` if you need to restore the original `.so` files.

## Tested On

- Ubuntu 24.04.4 LTS (Noble Numbat)
- KDE Plasma 5.27.12 / Wayland
- PipeWire 1.0.5
- libcanberra 0.30-10ubuntu10

## License

GPL-3.0
