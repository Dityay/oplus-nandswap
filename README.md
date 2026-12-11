# oplus-nandswap

Zram writeback (nandswap) untuk ColorOS 15 / Android 15 (kunzite), pengganti flow
`init.oplus.nandswap.sh` stock.

Binary native kecil yang:
1. Menyiapkan `/data/nandswap/swapfile` (di-pin via F2FS, opsional).
2. Attach file itu ke loop device lalu set sebagai zram backing_dev.
3. Set hybridswap / writeback limit, lalu `mkswap` + `swapon` zram0.

## Struktur

```
src/init_oplus_nandswap.c            source
out/                                 hasil build (gitignored)
vendor/bin/init.oplus.nandswap.bin   binary (dari build.sh, gitignored)
vendor/etc/init/ramplus.rc           service + setup /data/nandswap
product/etc/init/init.oplus.nandswap.rc  patch rc stock
build.sh
```

## Build

Butuh Android NDK (default: `~/android-ndk-r27d`, override lewat `ANDROID_NDK_HOME`).

```sh
./build.sh
```

Output: `out/init.oplus.nandswap.bin` dan staging ke `vendor/bin/init.oplus.nandswap.bin`.

## Deploy

Salin isi `product/` dan `vendor/` ke tree ROM:

```sh
cp -r product vendor /path/ke/coslite/
```

Setelah boot, cek `/data/local/tmp/zram_adapted.log`:

```
[vendor-c] swap=4096M actual=4294967296 wb=ok:/dev/block/loop45 ... swapon=0(0)
```

## Properti

| Properti | Default | Fungsi |
|---|---|---|
| `persist.sys.oplus.nandswap.swapsize` | `4` | ukuran zram (GB, 1-16) |
| `persist.vendor.zram.wb_size_mb` | `1024` | ukuran swapfile writeback (MB) |
| `persist.vendor.zram.wb_limit_mb` | `wb_size_mb` | batas writeback zram (MB) |
| `persist.vendor.zram.wm_ratio` | `37` | watermark zram untuk writeback |

## Catatan rc

- `init.oplus.nandswap.rc` stock melakukan `rm -rf /data/nandswap` +
  `mkdir ... encryption=Require key=per_boot_ref` di `sys.boot_completed=1`.
  Itu menghapus swapfile yang sudah dibuat `on boot`, dan policy per-boot bikin
  boot berikutnya gagal `ENOKEY (126)`. Patch: jangan wipe, pakai `encryption=None`.
- `ramplus.rc` wipe `/data/nandswap` di `post-fs-data` (sebelum binary jalan),
  lalu recreate `encryption=None`; binary di-start `on boot`.

## Lisensi

Bebas dipakai/dimodifikasi. Credit `@rianixia` untuk `ramplus.rc` asli.
