# oplus-nandswap

Zram writeback (nandswap) for ColorOS / Android 15 (kunzite), replacing the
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
[vendor-c] swap=6144M actual=6442450944 wb=ok:/dev/block/loop45 ... swapon=0(0) hs=0 ns=0 cfg=2,4,6 lvl=2(1) prop_set=0 curr_set=0
```

## Properties

| Property | Default | Purpose |
|---|---|---|
| `persist.sys.oplus.nandswap.swapsize` | `4` | zram size (GB, 1-16) |
| `persist.sys.oplus.nandswap.cfg` | ROM value | Selectable gear list, e.g. `2,4,6` |
| `persist.sys.oplus.nandswap.lvl` | unset | Selected gear index into `.cfg` |
| `persist.vendor.zram.wb_size_mb` | `1024` | writeback swapfile size (MB) |
| `persist.vendor.zram.wb_limit_mb` | `wb_size_mb` | zram writeback limit (MB) |
| `persist.vendor.zram.wm_ratio` | `37` | zram watermark for writeback |

### Size selection

On ColorOS the Settings "RAM expansion" slider writes only
`persist.sys.oplus.nandswap.lvl` (the slider index). It does not update
`persist.sys.oplus.nandswap.swapsize`, so a stock binary that reads only
`.swapsize` keeps using the old size after a reboot.

The binary therefore resolves the boot size as follows:

1. If `.lvl` is set and points to a valid entry in `.cfg`, use that entry.
2. Otherwise fall back to `.swapsize`.

The resolved value is written back to `.swapsize` so Settings and the stock
`.sh` helper see the same size, and `.swapsize.curr` is updated after zram is
swapped on so the Settings UI reports the effective size. Example:
`.cfg=2,4,6` + `.lvl=2` -> 6 GB.

If `.lvl` or `.cfg` is missing/malformed, the binary falls back to `.swapsize`
(clamped to 1-16 GB, default 4), so existing installs keep working unchanged.

## rc notes

- The stock `init.oplus.nandswap.rc` runs `rm -rf /data/nandswap` +
  `mkdir ... encryption=Require key=per_boot_ref` at `sys.boot_completed=1`.
  That deletes the swapfile created at `on boot`, and the per-boot policy makes
  the next boot fail with `ENOKEY (126)`. Patch: don't wipe, use `encryption=None`.
- `ramplus.rc` wipes `/data/nandswap` at `post-fs-data` (before the binary runs),
  then recreates it with `encryption=None`; the binary starts at `on boot`.

## Credits

- OPLUS nandswap / hybridswap zram writeback implementation (ColorOS).

## References

- @rianixia

## License

Free to use and modify.
