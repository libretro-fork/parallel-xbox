/*
 * QEMU System Emulator
 *
 * Copyright (c) 2003-2008 Fabrice Bellard
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#include "qemu/osdep.h"
#include "qemu/module.h"
#include "exec/cpu-common.h"
#include "exec/icount.h"
#include "exec/page-vary.h"
#include "hw/boards.h"
#include "hw/loader.h"
#include "hw/qdev-properties.h"
#include "hw/sysbus.h"
#include "qapi/error.h"
#include "system/tcg.h"
#include "qemu/cutils.h"
#include "qemu/hw-version.h"
#include "qemu/error-report.h"
#include "qemu/sockets.h"
#include "qemu/main-loop.h"
#include "qemu/units.h"
#include "system/runstate.h"
#include "system/system.h"
#include "system/blockdev.h"
#include "system/rtc.h"
#include "net/net.h"
#include "block/libretro-disk.h"
#include "system/cpus.h"
#include "system/cpu-timers.h"
#include "migration/ram.h"
#include "crypto/random.h"

#include <glib/gstdio.h>
#include "ui/xemu-settings.h"
#include "ui/libretro-core.h"
#include "ui/xemu-notifications.h"
#include "ui/xemu-net.h"
#include "hw/xbox/smbus.h"
#include "hw/xbox/xbe-runtime.h"
#include "hw/xbox/eeprom_generation.h"
#include "hw/xbox/chihiro/chihiro.h"

#include <libretro.h>
#include "block/libretro-vfs-read.h"

/* Return 1 if file fails to open */
static int xemu_check_file(const char *path)
{
    FILE *fd = fopen_utf8(path, "rb");
    if (fd == NULL) {
        return 1;
    }
    fclose(fd);
    return 0;
}

/*
 * Where the game partition starts in a disc image. An XISO is the game
 * partition alone; a Redump image is the whole disc, with the video partition
 * first and the game partition at a fixed offset for each disc type (XGD1,
 * XGD2, XGD3). The drive shows the guest only the game partition, as a real
 * Xbox drive does, so the image is attached from that offset. Found by the
 * XDVDFS volume descriptor, 32 sectors into the partition.
 */
/* ui/libretro.c: the frontend's VFS, if it has one - a saf:// or content://
 * path (Android's Play Store RetroArch) can only be read through it */
extern struct retro_vfs_interface *xemu_libretro_vfs;

static const void *xbox_read_at(LRFile *f, struct retro_vfs_file_handle *h,
                                uint64_t offset, void *buf, size_t len)
{
    if (offset > INT64_MAX) {
        return NULL;
    }
    if (h) {
        int64_t cursor = -1;
        LRFileIOV iov = { buf, len };
        return lr_vfs_readv(xemu_libretro_vfs, h, &cursor, offset, &iov, 1) == 0
               ? buf : NULL;
    }
    const uint8_t *view = lr_file_view(f, offset, len);
    return view ? view : (lr_file_pread(f, offset, buf, len) == 0 ? buf : NULL);
}

static uint64_t xbox_game_partition_offset(const char *path, bool *xbox_disc)
{
    static const uint64_t offsets[] = {
        0, 0x18300000 /* XGD1 */, 0xFD90000 /* XGD2 */, 0x2080000 /* XGD3 */,
    };
    static const char magic[] = "MICROSOFT*XBOX*MEDIA";
    uint64_t found = 0;
    *xbox_disc = false;
    LRFile *f = NULL;
    struct retro_vfs_file_handle *h = NULL;

    if (!path || !path[0]) {
        return 0;
    }
    if (strstr(path, "://")) {
        if (!xemu_libretro_vfs) {
            return 0;
        }
        h = xemu_libretro_vfs->open(path, RETRO_VFS_FILE_ACCESS_READ,
                                    RETRO_VFS_FILE_ACCESS_HINT_NONE);
        if (!h) {
            return 0;
        }
    } else {
        f = lr_file_open(path, false, false);
        if (!f) {
            return 0;
        }
    }
    for (size_t i = 0; i < ARRAY_SIZE(offsets); i++) {
        char buf[sizeof(magic) - 1];
        const void *view = xbox_read_at(f, h, offsets[i] + 32 * 2048,
                                        buf, sizeof(buf));
        if (view && memcmp(view, magic, sizeof(buf)) == 0) {
            found = offsets[i];
            *xbox_disc = true;
            break;
        }
    }
    if (h) {
        xemu_libretro_vfs->close(h);
    } else {
        lr_file_close(f);
    }
    return found;
}

/* Another disc into the built machine's drive, for the content loaded after
 * the first (ui/libretro.c): upstream's xemu_load_disc, with the game
 * partition's offset of a Redump image as at start. An empty path leaves the
 * tray empty. Under the BQL. */
void xemu_libretro_change_disc(const char *path, Error **errp)
{
    BlockBackend *blk = blk_by_name("ide0-cd1");
    uint64_t offset = 0;
    bool xbox_disc = false;

    if (!blk) {
        error_setg(errp, "this machine has no DVD drive");
        return;
    }
    if (path && path[0]) {
        offset = xbox_game_partition_offset(path, &xbox_disc);
        if (offset) {
            info_report("DVD: Redump image, the game partition from offset "
                        "0x%" PRIx64, offset);
        }
    }
    /* a disc that does not open leaves the one in the drive */
    if (lr_disk_change(blk, path, offset, errp)) {
        lr_disk_set_xbox_disc(blk, xbox_disc);
        xemu_xbe_runtime_disc(path && path[0] ? blk : NULL);
        xemu_settings_set_string(&g_config.sys.files.dvd_path,
                                 path ? path : "");
    }
    xbox_smc_update_tray_state();
}

static void configure_blockdev(void)
{
    /* The core's own drives (block/libretro-disk.c), from the settings:
     * the hard disk (a raw image, ui/libretro.c) and the DVD drive, empty
     * when there is no disc. A Chihiro has neither: its IDE slave is the
     * media board's interface (chihiro_ide_interface_init). */
    if (!xemu_chihiro_mode()) {
        const char *hdd_path = g_config.sys.files.hdd_path;
        const char *dvd_path = g_config.sys.files.dvd_path;
        Error *err = NULL;

        if (hdd_path[0] && !xemu_check_file(hdd_path)) {
            BlockBackend *hd = lr_disk_new("ide0-hd0", IF_IDE, 0, 0, false,
                                           true);
            if (!lr_disk_open(hd, hdd_path, 0, true, &err)) {
                xemu_queue_error_message(error_get_pretty(err));
                error_free(err);
                err = NULL;
            }
        }
        BlockBackend *cd = lr_disk_new("ide0-cd1", IF_IDE, 0, 1, true, false);
        if (dvd_path[0]) {
            bool xbox_disc;
            uint64_t offset = xbox_game_partition_offset(dvd_path, &xbox_disc);
            if (offset) {
                info_report("DVD: Redump image, the game partition from "
                            "offset 0x%" PRIx64, offset);
            }
            if (!lr_disk_open(cd, dvd_path, offset, false, &err)) {
                char *msg = g_strdup_printf("Failed to open DVD image file "
                                            "'%s'. Please check machine "
                                            "settings.", dvd_path);
                warn_report_err(err);
                xemu_queue_error_message(msg);
                g_free(msg);
            } else {
                lr_disk_set_xbox_disc(cd, xbox_disc);
                xemu_xbe_runtime_disc(cd);
            }
        }
    }
}

/* Earlier builds kept the Chihiro's snapshot store, chihiro_snapshots.qcow2,
 * in the hard disk setting; an Xbox must not boot from it. (The store held
 * savevm's snapshots, which the core does not take: its states are its own,
 * ui/libretro-state.c. It is no longer made.) */
static void chihiro_snapshot_store_setup(void)
{
    char *hdd_name = g_path_get_basename(g_config.sys.files.hdd_path);
    if (strcmp(hdd_name, "chihiro_snapshots.qcow2") == 0) {
        xemu_settings_set_string(&g_config.sys.files.hdd_path, "");
    }
    g_free(hdd_name);
}

static const char *get_eeprom_path(void)
{
    /* Each machine has its own EEPROM: the Xbox's is the configured file
     * with a retail key; the Chihiro's carries the debug key its BIOS
     * expects and lives in the data directory like a save. Both are
     * written back when the machine changes them. */
    bool is_chihiro = xemu_chihiro_mode();
    XboxEEPROMVersion needed = is_chihiro ? XBOX_EEPROM_VERSION_D
                                          : XBOX_EEPROM_VERSION_R1;
    static char *chihiro_path;
    const char *path;
    if (is_chihiro) {
        if (!chihiro_path) {
            chihiro_path = g_strdup_printf("%schihiro_eeprom.bin",
                                           xemu_settings_get_base_path());
        }
        path = chihiro_path;
    } else {
        if (strlen(g_config.sys.files.eeprom_path) == 0) {
            xemu_settings_set_string(&g_config.sys.files.eeprom_path,
                                     xemu_settings_get_default_eeprom_path());
        }
        path = g_config.sys.files.eeprom_path;
    }

    /* The kernel decrypts the EEPROM with its own key: a Chihiro (debug)
     * BIOS needs a debug EEPROM, an Xbox BIOS a retail one. One made for
     * the other machine is set aside and regenerated. */
    if (qemu_access(path, F_OK) == 0) {
        FILE *f = fopen_utf8(path, "rb");
        if (f) {
            uint8_t data[256];
            bool valid = fread(data, 1, 256, f) == 256;
            fclose(f);
            bool debug = xbox_eeprom_detect_version(data) == XBOX_EEPROM_VERSION_D;
            if (valid && debug != is_chihiro) {
                /* Kept under a free name: the user's file is never
                 * deleted, nor an older copy overwritten. */
                const char *kind = debug ? "debug" : "retail";
                char *aside = g_strdup_printf("%s.%s", path, kind);
                for (int n = 1; n < 100 && qemu_access(aside, F_OK) == 0; n++) {
                    g_free(aside);
                    aside = g_strdup_printf("%s.%s.%d", path, kind, n);
                }
                if (qemu_access(aside, F_OK) != 0 && g_rename(path, aside) == 0) {
                    printf("EEPROM '%s' has the %s key, kept as '%s' and "
                           "regenerated\n", path, kind, aside);
                } else {
                    char *msg = g_strdup_printf(
                        "EEPROM '%s' has the %s key and could not be set "
                        "aside.\n\nMove it away and restart xemu.", path, kind);
                    xemu_queue_error_message(msg);
                    g_free(msg);
                }
                g_free(aside);
            }
        }
    }

    if (qemu_access(path, F_OK) == -1) {
        if (!xbox_eeprom_generate(path, needed)) {
            char *msg = g_strdup_printf("Failed to generate EEPROM file '%s'."
                                        "\n\nPlease check machine settings.",
                                        path);
            xemu_queue_error_message(msg);
            g_free(msg);
            return NULL;
        }
    }

    int size = get_image_size(path, NULL);

    if (size < 0) {
        char *msg = g_strdup_printf("Failed to open EEPROM file '%s'.\n\n"
                                    "Please check machine settings.", path);
        xemu_queue_error_message(msg);
        g_free(msg);
        return NULL;
    }

    if (size != 256) {
        char *msg = g_strdup_printf(
            "Invalid EEPROM file '%s' size of %d; should be 256 bytes.\n\n"
            "Please check machine settings.", path, size);
        xemu_queue_error_message(msg);
        g_free(msg);
        return NULL;
    }

    return path;
}

/* The devices beside the board's own: the EEPROM, the USB daughterboard of
 * a 1.0 Xbox on port 1 of the root hub (a Chihiro's baseboard USB devices
 * use these ports instead) and the SuperIO. */
static void create_devices(const char *eeprom_path, bool chihiro_machine)
{
    DeviceState *dev;

    if (eeprom_path) {
        dev = qdev_new("smbus-storage");
        object_property_set_str(OBJECT(dev), "file", eeprom_path,
                                &error_fatal);
        qdev_plug(dev, NULL, &error_fatal);
    }
    if (!chihiro_machine) {
        dev = qdev_new("usb-hub");
        object_property_set_str(OBJECT(dev), "port", "1", &error_fatal);
        object_property_set_uint(OBJECT(dev), "ports", 4, &error_fatal);
        qdev_plug(dev, NULL, &error_fatal);
    }
    qdev_plug(qdev_new("lpc47m157"), NULL, &error_fatal);
}

static void create_machine(void)
{
    static const char *const containers[] = {
        "unattached",
        "peripheral",
        "peripheral-anon",
    };
    Object *machine = object_new(MACHINE_TYPE_NAME("xbox"));

    current_machine = MACHINE(machine);
    object_property_add_child(object_get_root(), "machine", machine);
    for (unsigned i = 0; i < ARRAY_SIZE(containers); i++) {
        object_property_add_new_container(machine, containers[i]);
    }
    object_property_add_child(machine_get_container("unattached"),
                              "sysbus", OBJECT(sysbus_get_default()));
    cpu_exec_init_all();
}

void qemu_init(void)
{
    /* first: the EEPROM is generated with it */
    qcrypto_random_init(&error_fatal);

    /*
     * The machine standalone xemu's launcher describes on QEMU's command
     * line, built directly: its properties, firmware and RAM size, the
     * drives, the network card, the EEPROM and USB hub devices. The core
     * has no command line, configuration file, monitor or display.
     */
    Object *machine;
    const char *firmware = NULL;

    /* The machine asked for on the command line, else the loaded image's
     * (xemu_chihiro_mode), remembered for a launch with no image. */
    bool chihiro_machine = xemu_chihiro_mode();
    g_config.sys.last_machine = chihiro_machine ? CONFIG_SYS_LAST_MACHINE_CHIHIRO
                                                : CONFIG_SYS_LAST_MACHINE_XBOX;

    const char *bootrom_path = g_config.sys.files.bootrom_path;

    /* CHIHIRO (not upstream): the Chihiro BIOS is an MCPX X2 image with its
     * boot ROM built in, which xemu boots as is, like a debug BIOS. The MCPX
     * ROM configured for the retail Xbox is not handed to that machine. */
    if (!chihiro_machine && strlen(bootrom_path) > 0) {
        int bootrom_size = get_image_size(bootrom_path, NULL);
        if (bootrom_size < 0) {
            char *msg = g_strdup_printf("Failed to open BootROM file '%s'. "
                                        "Please check machine settings.",
                                        bootrom_path);
            xemu_queue_error_message(msg);
            g_free(msg);
            bootrom_path = "";
        } else if (bootrom_size != 512) {
            char *msg = g_strdup_printf("Invalid BootROM file '%s' size %d. "
                                        "Expected 512 bytes. Please check "
                                        "machine settings.",
                                        bootrom_path, bootrom_size);
            xemu_queue_error_message(msg);
            g_free(msg);
            bootrom_path = "";
        }
    }

    const char *avpack_str = (const char *[]){
        "scart",
        "hdtv",
        "vga",
        "rfu",
        "svideo",
        "composite",
        "none",
    }[g_config.sys.avpack];

    const char *eeprom_path = get_eeprom_path();
    if (!eeprom_path) {
        autostart = 0;
    }

    const char *flashrom_path = g_config.sys.files.flashrom_path;
    bool chihiro_bios_ok = false;
    /* A Chihiro only boots its own BIOS (Settings > System > Chihiro Files),
     * never an Xbox one. Its other files, if not set, are taken from the BIOS
     * folder. */
    if (chihiro_machine) {
        flashrom_path = g_config.chihiro.roms.bios_path ?: "";
        chihiro_bios_ok = flashrom_path[0] &&
                          !xemu_check_file(flashrom_path) &&
                          chihiro_bios_known(flashrom_path);
    }
    if (g_config.general.show_welcome) {
        // Don't display an error if this is the first boot. Give user a chance
        // to configure the path.
        autostart = 0;
    } else if (chihiro_machine && !chihiro_bios_ok) {
        autostart = 0; /* reported below with the other Chihiro files */
    } else if (xemu_check_file(flashrom_path)) {
        char *msg = g_strdup_printf("Failed to open flash file '%s'. Please check machine settings.", flashrom_path);
        xemu_queue_error_message(msg);
        g_free(msg);
        autostart = 0;
    } else {
        firmware = flashrom_path;
    }

    /* A Chihiro has 128 MiB; the Xbox has what the setting says. */
    uint64_t ram_size = (chihiro_machine ? 128 :
                         ((int)g_config.sys.mem_limit + 1) * 64) * MiB;

    /* Chihiro: the QC and SC USB devices are realized from their EEPROM
     * dumps and a missing dump aborts the whole process from inside the
     * machine build. Load the media board files here, where a missing one
     * becomes a message and a paused machine like a missing BIOS. */
    if (chihiro_machine) {
        chihiro_load_flash_rom(flashrom_path);
        chihiro_load_eeproms(flashrom_path);
        GString *missing = g_string_new(NULL);
        if (!flashrom_path[0] || xemu_check_file(flashrom_path)) {
            g_string_append(missing, "\n- BIOS (chihiro_xbox_bios.bin)");
        }
        if (!chihiro_flash_rom_loaded()) {
            g_string_append(missing, "\n- media board flash (fpr21042_m29w160et.bin)");
        }
        if (!chihiro_ic10_data) {
            g_string_append(missing, "\n- QC EEPROM (ic10_g24lc64.bin)");
        }
        if (!chihiro_pc20_data) {
            g_string_append(missing, "\n- SC EEPROM (pc20_g24lc64.bin)");
        }
        if (!chihiro_ic11_data) {
            g_string_append(missing, "\n- baseboard EEPROM (ic11_24lc024.bin)");
        }
        if (missing->len) {
            char *msg = g_strdup_printf(
                "Chihiro files not found:%s\n\nSet them in Settings > System "
                "> Chihiro Files (or put them next to the BIOS) and restart.",
                missing->str);
            xemu_queue_error_message(msg);
            g_free(msg);
            autostart = 0;
        } else if (!chihiro_bios_ok) {
            char *msg = g_strdup_printf(
                "'%s' is not a Chihiro BIOS.\n\nSelect chihiro_xbox_bios.bin "
                "(from MAME's chihiro set) in Settings > System > Chihiro "
                "Files, then restart.",
                flashrom_path);
            xemu_queue_error_message(msg);
            g_free(msg);
        }
        g_string_free(missing, TRUE);
    }

    if (!chihiro_machine && strlen(g_config.sys.files.hdd_path) > 0 &&
        xemu_check_file(g_config.sys.files.hdd_path)) {
        char *msg = g_strdup_printf("Failed to open hard disk image file '%s'. Please check machine settings.", g_config.sys.files.hdd_path);
        xemu_queue_error_message(msg);
        g_free(msg);
    }
    /* The drives themselves: configure_blockdev, the core's own (a Chihiro
     * has no DVD drive: its IDE slave is the media board's interface,
     * chihiro_ide_interface_init) */

    qemu_init_subsystems();
    qemu_init_main_loop(&error_fatal);
    cpu_timers_init();
    configure_rtc();

    create_machine();
    machine = OBJECT(current_machine);
    chihiro_snapshot_store_setup();
    configure_blockdev();

    if (!chihiro_machine && bootrom_path[0]) {
        object_property_set_str(machine, "bootrom", bootrom_path,
                                &error_fatal);
    }
    object_property_set_bool(machine, "chihiro", chihiro_machine,
                             &error_fatal);
    object_property_set_bool(machine, "short-animation",
                             g_config.general.skip_boot_anim, &error_fatal);
    object_property_set_str(machine, "avpack", avpack_str, &error_fatal);
    current_machine->firmware = g_strdup(firmware);
    current_machine->ram_size = ram_size;
    phase_advance(PHASE_MACHINE_CREATED);

    /* instructions are the clock (icount), at the Xbox CPU's pace */
    libretro_instruction_clock_init();
    tcg_accel_init();
    phase_advance(PHASE_ACCEL_CREATED);

    net_init_clients();
    phase_advance(PHASE_LATE_BACKENDS_CREATED);

    ram_mig_init();

    MACHINE_GET_CLASS(machine)->init(current_machine);
    phase_advance(PHASE_MACHINE_INITIALIZED);
    create_devices(eeprom_path, chihiro_machine);

    if (g_config.net.enable) {
        xemu_net_enable();
    } else {
        xemu_net_disable();
    }
    xemu_link_enable();

    qdev_machine_creation_done();

    if (autostart) {
        /* not QMP's cont: at this point nothing has migrated in or stopped
         * for a reset, so what cont adds is nothing */
        vm_start();
    }
}
