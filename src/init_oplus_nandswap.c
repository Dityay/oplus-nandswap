#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/loop.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/swap.h>
#include <sys/system_properties.h>
#include <unistd.h>

#ifndef SWAP_FLAG_PREFER
#define SWAP_FLAG_PREFER 0x8000
#endif
#ifndef SWAP_FLAG_PRIO_MASK
#define SWAP_FLAG_PRIO_MASK 0x7fff
#endif
#ifndef SWAP_FLAG_PRIO_SHIFT
#define SWAP_FLAG_PRIO_SHIFT 0
#endif
#ifndef LOOP_SET_DIRECT_IO
#define LOOP_SET_DIRECT_IO 0x4C08
#endif
#ifndef LOOP_SET_BLOCK_SIZE
#define LOOP_SET_BLOCK_SIZE 0x4C09
#endif
#ifndef F2FS_IOC_SET_PIN_FILE
#define F2FS_IOC_SET_PIN_FILE _IOW(0xf5, 13, uint32_t)
#endif
#ifndef F2FS_IOC_GET_PIN_FILE
#define F2FS_IOC_GET_PIN_FILE _IOR(0xf5, 14, uint32_t)
#endif

static const char* kZramDev = "/dev/block/zram0";
static const char* kCompAlgo = "/sys/block/zram0/comp_algorithm";
static const char* kUseDedup = "/sys/block/zram0/use_dedup";
static const char* kBackingDev = "/sys/block/zram0/backing_dev";
static const char* kDisksize = "/sys/block/zram0/disksize";
static const char* kWbLimitEnable = "/sys/block/zram0/writeback_limit_enable";
static const char* kWbLimit = "/sys/block/zram0/writeback_limit";
static const char* kHsEnable = "/sys/block/zram0/hybridswap_enable";
static const char* kHsCoreEnable = "/sys/block/zram0/hybridswap_core_enable";
static const char* kHsWmRatio = "/sys/block/zram0/hybridswap_zram_wm_ratio";
static const char* kNsFnEnable = "/proc/nandswap/fn_enable";
static const char* kNsSwapCtl = "/proc/nandswap/swap_ctl";
static const char* kNsDevLife = "/proc/nandswap/dev_life";
static const char* kNsLifeProtect = "/proc/nandswap/life_protect";
static const char* kSwapDir = "/data/nandswap";
static const char* kSwapFile = "/data/nandswap/swapfile";
static const char* kLogFile = "/data/local/tmp/zram_adapted.log";

static int write_all(int fd, const void* buf, size_t len) {
    const uint8_t* p = (const uint8_t*)buf;
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(fd, p + off, len - off);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        off += (size_t)n;
    }
    return 0;
}

static int read_trimmed(const char* path, char* out, size_t out_sz) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, out, out_sz - 1);
    close(fd);
    if (n <= 0) return -1;
    out[n] = '\0';
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r' || out[n - 1] == ' ')) {
        out[--n] = '\0';
    }
    return 0;
}

static int write_text(const char* path, const char* val) {
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    size_t len = strlen(val);
    int rc = write_all(fd, val, len);
    int e = errno;
    close(fd);
    errno = e;
    return rc;
}

static long get_prop_long_ex(const char* key, long def_val, int* present) {
    char buf[PROP_VALUE_MAX] = {0};
    int len = __system_property_get(key, buf);
    if (present) *present = 0;
    if (len <= 0) return def_val;
    char* end = NULL;
    long v = strtol(buf, &end, 10);
    if (end == buf || *end != '\0') return def_val;
    if (present) *present = 1;
    return v;
}

static long get_prop_long(const char* key, long def_val) {
    return get_prop_long_ex(key, def_val, NULL);
}

static int set_prop_long(const char* key, long val) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%ld", val);
    return __system_property_set(key, buf);
}

/* Return the cfg entry at idx, or -1 if cfg is malformed / idx is out of range. */
static int gear_from_cfg(const char* cfg, long idx) {
    if (cfg == NULL || idx < 0) return -1;
    const char* p = cfg;
    long i = 0;
    while (*p != '\0') {
        while (*p == ' ' || *p == '\t') p++;
        char* end = NULL;
        long v = strtol(p, &end, 10);
        if (end == p) return -1;
        if (i == idx) return (v >= 1 && v <= 16) ? (int)v : -1;
        i++;
        p = end;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == ',') {
            p++;
            continue;
        }
        if (*p == '\0') break;
        return -1;
    }
    return -1;
}

/*
 * ColorOS Settings writes the slider position to
 * persist.sys.oplus.nandswap.lvl (an index into
 * persist.sys.oplus.nandswap.cfg) and never updates .swapsize.
 * Resolve the user's selection first, then fall back to .swapsize.
 */
static long resolve_swap_gb(char* cfg_out, size_t cfg_sz, long* lvl_out, int* lvl_present) {
    long swapsize = get_prop_long("persist.sys.oplus.nandswap.swapsize", 4);
    if (swapsize < 1) swapsize = 1;
    if (swapsize > 16) swapsize = 16;

    char cfg[PROP_VALUE_MAX] = {0};
    int have_lvl = 0;
    long lvl = get_prop_long_ex("persist.sys.oplus.nandswap.lvl", -1, &have_lvl);

    if (cfg_out != NULL && cfg_sz > 0) {
        if (__system_property_get("persist.sys.oplus.nandswap.cfg", cfg) <= 0) cfg[0] = '\0';
        snprintf(cfg_out, cfg_sz, "%s", cfg);
    }
    if (lvl_out != NULL) *lvl_out = lvl;
    if (lvl_present != NULL) *lvl_present = have_lvl;

    if (!have_lvl || lvl < 0) return swapsize;
    if (cfg[0] == '\0') return swapsize;

    int gear = gear_from_cfg(cfg, lvl);
    return (gear > 0) ? (long)gear : swapsize;
}

static int ensure_swapfile(uint64_t want_bytes, char* status_buf, size_t status_sz) {
    if (mkdir(kSwapDir, 0700) != 0 && errno != EEXIST) {
        snprintf(status_buf, status_sz, "err:mkdir:%d", errno);
        return -1;
    }

    struct stat st;
    if (stat(kSwapFile, &st) == 0 && (uint64_t)st.st_size == want_bytes) {
        int fd = open(kSwapFile, O_RDWR | O_CLOEXEC);
        if (fd < 0) {
            snprintf(status_buf, status_sz, "err:open:%d", errno);
            return -1;
        }
        uint32_t pinned = 0;
        if (ioctl(fd, F2FS_IOC_GET_PIN_FILE, &pinned) == 0) {
            if (pinned != 0) return fd;
            close(fd);
        } else if (errno == ENOTTY || errno == EOPNOTSUPP) {
            return fd;
        } else {
            close(fd);
        }
    }

    unlink(kSwapFile);
    int fd = open(kSwapFile, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) {
        snprintf(status_buf, status_sz, "err:create:%d", errno);
        return -1;
    }

    uint32_t pin = 1;
    (void)ioctl(fd, F2FS_IOC_SET_PIN_FILE, &pin);

    if (fallocate(fd, 0, 0, (off_t)want_bytes) != 0) {
        int fe = errno;
        if (fe != EOPNOTSUPP && fe != ENOSYS) {
            close(fd);
            unlink(kSwapFile);
            snprintf(status_buf, status_sz, "err:fallocate:%d", fe);
            return -1;
        }
        static uint8_t zeros[1048576];
        uint64_t rem = want_bytes;
        while (rem > 0) {
            size_t chunk = rem > sizeof(zeros) ? sizeof(zeros) : (size_t)rem;
            if (write_all(fd, zeros, chunk) != 0) {
                int we = errno;
                close(fd);
                unlink(kSwapFile);
                snprintf(status_buf, status_sz, "err:dd:%d", we);
                return -1;
            }
            rem -= chunk;
        }
    }
    (void)fsync(fd);
    return fd;
}

static void attach_backing_dev(long wb_mb, char* status_buf, size_t status_sz) {
    (void)unlink("/data/vendor/nandswap/swapfile");
    (void)rmdir("/data/vendor/nandswap");
    (void)unlink("/data/unencrypted/nandswap/swapfile");
    (void)rmdir("/data/unencrypted/nandswap");

    if (wb_mb <= 0) {
        snprintf(status_buf, status_sz, "disabled");
        return;
    }

    char bdev[64] = {0};
    if (read_trimmed(kBackingDev, bdev, sizeof(bdev)) != 0) {
        snprintf(status_buf, status_sz, "missing");
        return;
    }
    if (strcmp(bdev, "none") != 0) {
        snprintf(status_buf, status_sz, "already:%s", bdev);
        return;
    }

    uint64_t want_bytes = (uint64_t)wb_mb * 1048576ULL;
    int file_fd = ensure_swapfile(want_bytes, status_buf, status_sz);
    if (file_fd < 0) return;

    int ctl_fd = open("/dev/loop-control", O_RDWR | O_CLOEXEC);
    if (ctl_fd < 0) {
        snprintf(status_buf, status_sz, "err:loop_ctl:%d", errno);
        close(file_fd);
        return;
    }
    int num = ioctl(ctl_fd, LOOP_CTL_GET_FREE);
    int ctl_err = errno;
    close(ctl_fd);
    if (num < 0) {
        snprintf(status_buf, status_sz, "err:get_free:%d", ctl_err);
        close(file_fd);
        return;
    }

    char loop_path[64];
    snprintf(loop_path, sizeof(loop_path), "/dev/block/loop%d", num);
    int loop_fd = open(loop_path, O_RDWR | O_CLOEXEC);
    if (loop_fd < 0) {
        snprintf(loop_path, sizeof(loop_path), "/dev/loop%d", num);
        loop_fd = open(loop_path, O_RDWR | O_CLOEXEC);
        if (loop_fd < 0) {
            snprintf(status_buf, status_sz, "err:open_loop:%d", errno);
            close(file_fd);
            return;
        }
    }

    if (ioctl(loop_fd, LOOP_SET_FD, file_fd) < 0) {
        snprintf(status_buf, status_sz, "err:set_fd:%d", errno);
        close(loop_fd);
        close(file_fd);
        return;
    }

    struct loop_info64 li;
    memset(&li, 0, sizeof(li));
    snprintf((char*)li.lo_file_name, LO_NAME_SIZE, "%s", kSwapFile);
    (void)ioctl(loop_fd, LOOP_SET_STATUS64, &li);

    int bsz_val = (ioctl(loop_fd, LOOP_SET_BLOCK_SIZE, 4096UL) == 0) ? 0 : errno;
    int dio_val = (ioctl(loop_fd, LOOP_SET_DIRECT_IO, 1UL) == 0) ? 0 : errno;

    close(loop_fd);
    close(file_fd);

    if (write_text(kBackingDev, loop_path) != 0) {
        snprintf(status_buf, status_sz, "err:write_bdev:%d", errno);
        return;
    }

    snprintf(status_buf, status_sz, "ok:%s:bsz=%d:dio=%d", loop_path, bsz_val, dio_val);
}

static void put_le32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xffU);
    p[1] = (uint8_t)((v >> 8) & 0xffU);
    p[2] = (uint8_t)((v >> 16) & 0xffU);
    p[3] = (uint8_t)((v >> 24) & 0xffU);
}

static int native_mkswap(const char* dev_path, uint64_t disksize_bytes) {
    long ps = sysconf(_SC_PAGESIZE);
    size_t page_size = (ps >= 4096) ? (size_t)ps : 4096U;
    if (disksize_bytes < (uint64_t)page_size * 2ULL) {
        errno = EINVAL;
        return -1;
    }

    uint8_t* page = (uint8_t*)calloc(1, page_size);
    if (!page) return -1;

    uint32_t last_page = (uint32_t)(disksize_bytes / page_size - 1ULL);
    put_le32(page + 1024, 1U);         // version
    put_le32(page + 1028, last_page);  // last_page
    put_le32(page + 1032, 0U);         // nr_badpages

    uint8_t uuid[16] = {
        0x44, 0x65, 0x6c, 0x74, 0x61, 0x5a, 0x72, 0x61,
        0x6d, 0x57, 0x62, 0x30, 0x31, 0x32, 0x33, 0x34
    };
    int rfd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (rfd >= 0) {
        ssize_t rn = read(rfd, uuid, sizeof(uuid));
        close(rfd);
        (void)rn;
    }
    uuid[6] = (uint8_t)((uuid[6] & 0x0fU) | 0x40U);
    uuid[8] = (uint8_t)((uuid[8] & 0x3fU) | 0x80U);
    memcpy(page + 1036, uuid, sizeof(uuid));

    memcpy(page + page_size - 10, "SWAPSPACE2", 10);

    int fd = open(dev_path, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        int e = errno;
        free(page);
        errno = e;
        return -1;
    }
    int rc = write_all(fd, page, page_size);
    int e = errno;
    if (rc == 0) {
        (void)fsync(fd);
    }
    close(fd);
    free(page);
    errno = e;
    return rc;
}

int main(void) {
    char cfg_buf[PROP_VALUE_MAX] = {0};
    long lvl = -1;
    int lvl_present = 0;
    long swap_gb = resolve_swap_gb(cfg_buf, sizeof(cfg_buf), &lvl, &lvl_present);
    long old_swap_gb = get_prop_long("persist.sys.oplus.nandswap.swapsize", 4);
    int prop_set = 0;
    if (old_swap_gb != swap_gb) {
        prop_set = set_prop_long("persist.sys.oplus.nandswap.swapsize", swap_gb);
    }
    long swap_mb = swap_gb * 1024L;
    long wb_mb = get_prop_long("persist.vendor.zram.wb_size_mb", 1024);

    char fn_buf[16] = {0};
    if (read_trimmed(kNsFnEnable, fn_buf, sizeof(fn_buf)) == 0 && strcmp(fn_buf, "0") == 0) {
        wb_mb = 0;
    }

    (void)write_text(kCompAlgo, "lz4");
    (void)write_text(kUseDedup, "1");

    char wb_status[96] = "none";
    attach_backing_dev(wb_mb, wb_status, sizeof(wb_status));

    char size_arg[32];
    snprintf(size_arg, sizeof(size_arg), "%ldM", swap_mb);
    (void)write_text(kDisksize, size_arg);

    char actual_str[64] = "0";
    (void)read_trimmed(kDisksize, actual_str, sizeof(actual_str));
    uint64_t actual_bytes = strtoull(actual_str, NULL, 10);

    int mk_rc = native_mkswap(kZramDev, actual_bytes);
    int mk_err = (mk_rc == 0) ? 0 : errno;

    int sw_rc = -1;
    int sw_err = 0;
    if (mk_rc == 0) {
        int flags = SWAP_FLAG_PREFER | ((32758 << SWAP_FLAG_PRIO_SHIFT) & SWAP_FLAG_PRIO_MASK);
        sw_rc = swapon(kZramDev, flags);
        sw_err = (sw_rc == 0) ? 0 : errno;
    }

    /*
     * Mirror the effective size into .swapsize.curr, which is what the
     * Settings UI reads (getExpandCurr / isRamExpandUserSetIneffective).
     * Only do this once zram is actually up, so a failed boot keeps the
     * previous value.
     */
    int curr_set = 0;
    if (mk_rc == 0 && sw_rc == 0) {
        long curr = get_prop_long("persist.sys.oplus.nandswap.swapsize.curr", -1);
        if (curr != swap_gb) {
            curr_set = set_prop_long("persist.sys.oplus.nandswap.swapsize.curr", swap_gb);
        }
    }

    char final_bdev[64] = "none";
    (void)read_trimmed(kBackingDev, final_bdev, sizeof(final_bdev));
    long wb_limit_mb = 0;
    int hs_rc = 0;
    int ns_rc = 0;
    if (strcmp(final_bdev, "none") != 0 && final_bdev[0] != '\0') {
        wb_limit_mb = get_prop_long("persist.vendor.zram.wb_limit_mb",
                                    wb_mb > 0 ? wb_mb : 1024);
        if (wb_limit_mb > 0) {
            char lim_str[32];
            uint64_t lim_pages = (uint64_t)wb_limit_mb * 256ULL;
            snprintf(lim_str, sizeof(lim_str), "%llu", (unsigned long long)lim_pages);
            (void)write_text(kWbLimitEnable, "1");
            (void)write_text(kWbLimit, lim_str);
        } else {
            (void)write_text(kWbLimitEnable, "0");
        }

        long wm_ratio = get_prop_long("persist.vendor.zram.wm_ratio", 37);
        if (wm_ratio < 0) wm_ratio = 0;
        if (wm_ratio > 100) wm_ratio = 100;
        char wm_str[16];
        snprintf(wm_str, sizeof(wm_str), "%ld", wm_ratio);
        (void)write_text(kHsWmRatio, wm_str);

        hs_rc = (write_text(kHsEnable, "1") == 0) ? 0 : errno;
        (void)write_text(kHsCoreEnable, "1");
        (void)write_text(kNsFnEnable, "1");
        ns_rc = (write_text(kNsSwapCtl, "1") == 0) ? 0 : errno;
        (void)write_text(kNsDevLife, "1");
        (void)write_text(kNsLifeProtect, "0");
    } else {
        hs_rc = (write_text(kHsEnable, "0") == 0) ? 0 : errno;
        (void)write_text(kHsCoreEnable, "0");
        ns_rc = (write_text(kNsSwapCtl, "0") == 0) ? 0 : errno;
    }

    int lfd = open(kLogFile, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (lfd >= 0) {
        char log_line[256];
        int n = snprintf(
            log_line, sizeof(log_line),
            "[vendor-c] swap=%ldM actual=%s wb=%s wblim=%ldM bdev=%s mkswap=%d(%d) swapon=%d(%d) hs=%d ns=%d cfg=%s lvl=%ld(%d) prop_set=%d curr_set=%d\n",
            swap_mb, actual_str, wb_status, wb_limit_mb, final_bdev, mk_rc, mk_err, sw_rc, sw_err, hs_rc, ns_rc,
            cfg_buf, lvl, lvl_present, prop_set, curr_set);
        if (n > 0) (void)write_all(lfd, log_line, (size_t)n);
        close(lfd);
    }

    return (mk_rc == 0 && sw_rc == 0) ? 0 : 1;
}
