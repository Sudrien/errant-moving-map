/* SPDX-License-Identifier: MIT
 *
 * 0043: the .bin's app_main(). The map is the ELF that ../elf/ built
 * from errant.c and the rest, embedded in this firmware, and this loads
 * it the way a launcher would load the published copy: through the
 * feckless ABI, with its storage and network sections
 * (feckless_abi_storage, feckless_abi_network), which this firmware
 * links.
 *
 * What a launcher brings up before it runs an app is brought up here,
 * in Avoidant's order: NVS; the bus and expanders, which hold the USB
 * host's power; the USB host before storage, which registers mass
 * storage as a class with it; storage; then the port, which powers
 * USB-A. The map finds the card and the drive mounted and NVS up, and
 * -- 0046 -- the network up to be asked for (feckless_net_start(), feckless-libs'
 * 6005), before the port, so USB Ethernet's class is installed with the
 * rest. Its own board inits return ESP_OK when run again.
 *
 * u-errant-0005: the map is built for a box, so it runs in one here as on
 * Avoidant's umode branch -- RISC-V user mode, in one block of PSRAM the
 * PMP grants it and nothing else, every call outside it answered by
 * feckless_box_calls -- and not through feckless_abi_run(), which would
 * refuse it by the name feckless_abi_box_v1. This file is the whole of
 * the launcher: it brings the board up, makes the box and waits. The
 * network is still started, as a launcher starts it, though a box cannot
 * ask for it yet (absent.c).
 *
 * 0061: and NVS for the map, through the box, in a namespace of its own,
 * "errant" (feckless-libs' u-feckless-0053): the language it is drawn in.
 *
 * 0057: and the USB-C port's console, feckless-libs' feckless_console
 * (its 9030), beside the map: files reach the card by YMODEM while the
 * map runs -- maps, from Avoidant's web flasher, `sz --ymodem` or a
 * terminal -- without leaving it for a launcher. A new map is opened at
 * the next start: `reboot` here, or the power button.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "driver/i2c_master.h"
#include "esp_app_desc.h"            /* 0057 */
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_sleep.h"                 /* 0048 */
#include "esp_system.h"                /* 0057: esp_restart() */
#include "feckless_net.h"
#include "feckless_shim_import.h"   /* u-errant-0013 */
#include "feckless_abi.h"
#include "feckless_box_calls.h"
#include "feckless_console.h"       /* 0057 */
#include "feckless_launcher.h"      /* 0047 */
#include "feckless_umode_idf.h"
#include "feckless_umode_load.h"
#include "gfx.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lcd.h"
#include "nvs_flash.h"
#include "nvs_handler.h"            /* 0061 */
#include "storage.h"
#include "storage_io.h"
#include "tab5io.h"
#include "touch.h"
#include "usbhost.h"

extern const uint8_t elf_start[] asm("_binary_errant_map_app_elf_start");
extern const uint8_t elf_end[]   asm("_binary_errant_map_app_elf_end");

/* u-errant-0005: the box. The largest free PSRAM block less a margin for
 * this firmware -- 2 MB, Avoidant's, measured after the panel's
 * framebuffer is taken -- and at most 24 MB, Avoidant's ceiling
 * (u-avoidant-0005). The map wants about 19 MB: four tiles at
 * 13.1 MB, the world at boot 3.3 MB, scratch about 2 MB (u-errant-0001). */
#define BOX_MARGIN      (2u << 20)
#define BOX_MAX         (24u << 20)
#define BOX_STACK       (64 * 1024)         /* app_main's, in the box */
#define BOX_CORE        (1)                 /* not the drivers' (feckless_umode_load.h) */

/* 0048: the power-off pulse, for a map that ends asking for one (a flat
 * pack). Jinxed's power_off() (Defeatist's power_off_now(), M5Unified's
 * toggle): P4 of the expander at 0x44, ten writes 50 ms apart. On battery
 * the PMS150 cuts the rail somewhere in the loop; on external power it
 * holds it, and deep sleep takes the SoC dark instead. */
#define PWROFF_BIT      (1u << 4)
#define PWROFF_I2C_MS   (1000)

/* 0057: reboot, so the map opens what was just sent -- it reads the card's
 * .pmtiles once, at its start. */
static void cmd_reboot(char *arg)
{
    (void)arg;
    fcon_reply("OK rebooting");
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_restart();
}

/* 0057: the console, once storage is up. Logs as they are: the map's
 * are worth reading on the port, and the console turns them off while it
 * answers and for a transfer. Core 0, with the board; the map is on 1. */
static void console_start(void)
{
    static char title[64];  /* "Errant Moving Map " and esp_app_desc_t.version's 32 */
    snprintf(title, sizeof title, "Errant Moving Map %s", esp_app_get_description()->version);
    static const fcon_cmd_t cmds[] = {
        { "reboot", "reboot", false, cmd_reboot },
    };
    const fcon_config_t cfg = {
        .title     = title,
        .cmds      = cmds,
        .n_cmds    = sizeof cmds / sizeof cmds[0],
        .log_level = FCON_LOG_KEEP,
        .core      = 0,
    };
    const esp_err_t e = fcon_start(&cfg);
    if (e != ESP_OK) ESP_LOGW("standalone", "no console on USB-C: %s", esp_err_to_name(e));
}

static void power_off(void)
{
    ESP_LOGW("standalone", "powering off, as the map asked");
    lcd_backlight_set(0);
    i2c_master_dev_handle_t exp2 = tab5io_exp2();
    if (exp2) {
        const uint8_t setup[][2] = {
            { PI4IOE_REG_IO_DIR,     1 },     /* output        */
            { PI4IOE_REG_OUT_HIGH_Z, 0 },     /* out of high-Z */
        };
        for (size_t i = 0; i < sizeof setup / sizeof setup[0]; i++) {
            uint8_t reg = setup[i][0], val = 0;
            if (i2c_master_transmit_receive(exp2, &reg, 1, &val, 1, PWROFF_I2C_MS) != ESP_OK) continue;
            val = setup[i][1] ? (uint8_t)(val | PWROFF_BIT) : (uint8_t)(val & (uint8_t)~PWROFF_BIT);
            const uint8_t w[2] = { reg, val };
            (void)i2c_master_transmit(exp2, w, sizeof w, PWROFF_I2C_MS);
        }
        uint8_t reg = PI4IOE_REG_OUT_SET, out = 0;
        if (i2c_master_transmit_receive(exp2, &reg, 1, &out, 1, PWROFF_I2C_MS) == ESP_OK) {
            for (int i = 0; i < 10; i++) {
                const uint8_t v = (i & 1) ? (uint8_t)(out | PWROFF_BIT) : (uint8_t)(out & (uint8_t)~PWROFF_BIT);
                const uint8_t w[2] = { PI4IOE_REG_OUT_SET, v };
                (void)i2c_master_transmit(exp2, w, sizeof w, PWROFF_I2C_MS);
                vTaskDelay(pdMS_TO_TICKS(50));
            }
        }
    } else {
        ESP_LOGE("standalone", "power off: expander 0x44 not up");
    }
    esp_deep_sleep_start();
}

void app_main(void)
{
    /* Not erased on a failure, as the map's own net_start() had it: a
     * program that wipes the saved networks because it could not read
     * them is worse than one that runs without them. */
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK)
        ESP_LOGE("standalone", "nvs_flash_init: %s; no saved networks this boot",
                 esp_err_to_name(err));
    /* 0061: feckless_nvs_handler up over it, for the box's NVS calls. Only
     * when NVS came up as it is: nvsh_init() erases a full or newer
     * partition, which is the wipe the comment above declines. */
    else (void)nvsh_init();

    ESP_ERROR_CHECK(tab5io_init());
    ESP_ERROR_CHECK(usbhost_init(tab5io_exp2()));
    storage_io_init();
    static const storage_usb_t usb = {
        .register_class = usbhost_register_class,
        .set_power      = usbhost_set_power,
        .powered        = usbhost_powered,
    };
    ESP_ERROR_CHECK(storage_init(&usb));
    console_start();                        /* 0057 */
    /* 0046/u-errant-0014: the shared saved-network list. It was under
     * "defeatist" (the map read the same list every app did); it is the
     * app-neutral store now (feckless-libs' u-feckless-0090), and the old
     * "defeatist" list is moved into it once. A network joined in any
     * firmware on the board is still known here. */
    const feckless_net_start_t net = {
        .exp2                  = tab5io_exp2(),
        .usb_register_class    = usbhost_register_class,
        .usb_set_config_select = usbhost_set_config_select,
        .nvs_ns                = NULL,           /* u-errant-0014: the shared, app-neutral store */
        .migrate_from_ns       = "defeatist",    /* the map's old "defeatist" list, moved once */
    };
    feckless_net_start(&net);
    /* u-errant-0013: the owner's own saved Wi-Fi from an alternate launcher
     * (M5Launcher) sharing the board, once, before the radio -- into the
     * same "defeatist" list the map reads (feckless-libs'
     * feckless_shim_import). Does nothing unless such a launcher booted
     * this and no network is saved yet. */
    if (err == ESP_OK) (void)feckless_shim_import_launcher_wifi("defeatist");
    usbhost_start();

    /* u-errant-0005: the panel, gfx and touch up here too, on core 0, as a
     * launcher has them before an app runs (Lothesome's u-lothesome-0004):
     * the panel's interrupts -- its DMA restart, every frame -- are then
     * core 0's, and the map runs on core 1, where its windows cannot hold
     * them off. Its own inits find them up and return ESP_OK. Before the
     * box is sized, so the framebuffer is not counted as free. */
    esp_lcd_panel_handle_t panel = NULL;
    if (lcd_init(&panel) != ESP_OK || gfx_init(panel, LCD_H_RES, LCD_V_RES) != ESP_OK) {
        ESP_LOGE("standalone", "the panel did not come up");
        return;
    }
    touch_init(tab5io_bus(), LCD_H_RES, LCD_V_RES);     /* the map copes without */

    /* The stack guard's interrupt out of every core's routing first, which
     * a window needs. */
    feckless_umode_guard_unroute();
    const size_t big = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    size_t box = big > BOX_MARGIN ? big - BOX_MARGIN : 0;
    if (box > BOX_MAX) box = BOX_MAX;
    box &= ~(size_t)63;
    /* 0061: the map's one namespace (errant.c ERRANT_NVS_NS). */
    static const char *const ns[] = { "errant" };
    (void)feckless_box_calls_nvs(ns, 1);
    uint32_t n;
    const feckless_umode_call_t *calls = feckless_box_calls_v1(&n);
    feckless_umode_app_t *app = NULL;
    err = feckless_umode_load(elf_start, (size_t)(elf_end - elf_start), calls, n,
                              (uint32_t)box, BOX_STACK, &app);
    if (err != ESP_OK) {
        ESP_LOGE("standalone", "the map would not load in a box of %u KB: %s",
                 (unsigned)(box / 1024), esp_err_to_name(err));
        return;
    }
    ESP_LOGI("standalone", "the map in a box of %u KB", (unsigned)(box / 1024));
    /* On core 1, with the board brought up here on core 0: a window holds
     * interrupts off on its own core, and the panel's are on this one. */
    const feckless_umode_end_t end = feckless_umode_app_run_on(app, BOX_CORE);
    ESP_LOGE("standalone", "the map ended: reason %d, %s at 0x%08x", (int)end.reason,
             end.reason == FECKLESS_UMODE_END_FAULT ? feckless_umode_cause_name(end.mcause) : "-",
             (unsigned)end.pc);
    feckless_umode_unload(app);
    /* 0047: "Exit to launcher" ends the map asking for the launcher; this
     * firmware is in a launcher's slot then (the button shows only where
     * one is), and goes back to it. */
    const feckless_box_wish_t wish = feckless_box_calls_wish();
    feckless_box_calls_end();
    if (wish == FECKLESS_BOX_WISH_LAUNCHER) feckless_launcher_exit();
    /* 0048: a flat pack; the map has said so on the panel. */
    if (wish == FECKLESS_BOX_WISH_POWER_OFF) power_off();
}
