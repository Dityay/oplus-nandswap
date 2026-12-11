# oplus-nandswap

Zram writeback (nandswap) for ColorOS 15 / Android 15 (kunzite), replacing the
stock `init.oplus.nandswap.sh` flow.

A small native binary that:
1. Prepares `/data/nandswap/swapfile` (pinned on F2FS when supported).
2. Attaches the file to a loop device and sets it as the zram backing device.
3. Configures hybridswap / writeback limit, then `mkswap` + `swapon`s zram0.

## Layout

```
src/init_oplus_nandswap.c                source
out/                                     build output (gitignored)
vendor/bin/init.oplus.nandswap.bin       binary (staged by build.sh, gitignored)
vendor/etc/init/ramplus.rc               service + /data/nandswap setup
product/etc/init/init.oplus.nandswap.rc  patched stock rc
build.sh
```

## Build

Requires the Android NDK (default: `~/android-ndk-r27d`, override with `ANDROID_NDK_HOME`).

```sh
./build.sh
```

Output: `out/init.oplus.nandswap.bin`, staged to `vendor/bin/init.oplus.nandswap.bin`.

## Deploy

Copy `product/` and `vendor/` into your ROM tree:

```sh
cp -r product vendor /path/to/coslite/
```

After boot, check `/data/local/tmp/zram_adapted.log`:

```
[vendor-c] swap=4096M actual=4294967296 wb=ok:/dev/block/loop45 ... swapon=0(0)
```

## Properties

| Property | Default | Purpose |
|---|---|---|
| `persist.sys.oplus.nandswap.swapsize` | `4` | zram size (GB, 1-16) |
| `persist.vendor.zram.wb_size_mb` | `1024` | writeback swapfile size (MB) |
| `persist.vendor.zram.wb_limit_mb` | `wb_size_mb` | zram writeback limit (MB) |
| `persist.vendor.zram.wm_ratio` | `37` | zram watermark for writeback |

## rc notes

- The stock `init.oplus.nandswap.rc` runs `rm -rf /data/nandswap` +
  `mkdir ... encryption=Require key=per_boot_ref` at `sys.boot_completed=1`.
  That deletes the swapfile created at `on boot`, and the per-boot policy makes
  the next boot fail with `ENOKEY (126)`. Patch: don't wipe, use `encryption=None`.
- `ramplus.rc` wipes `/data/nandswap` at `post-fs-data` (before the binary runs),
  then recreates it with `encryption=None`; the binary starts at `on boot`.

## References

- OPLUS nandswap / hybridswap zram writeback implementation (ColorOS 15).

## License

Free to use and modify.
