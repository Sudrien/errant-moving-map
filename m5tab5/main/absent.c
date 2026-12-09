/* SPDX-License-Identifier: MIT
 *
 * u-errant-0002: what a box does not answer, as the app's own functions.
 * (In boxed/main/ until u-errant-0005 made the map's one build the boxed
 * one.)
 *
 * The map still calls the network, a
 * GPIO interrupt and the flash's partitions, which a feckless box
 * (feckless-libs' umode branch) has no host call for. Each is defined
 * here to fail the way the map already copes with on a trusted run:
 *
 *   the network      since feckless-libs' u-feckless-0083/0084 the box
 *                    answers it; only the portal's DNS offer, the quiet
 *                    scan and feckless_net_started() are left here.
 *   GPIO interrupts  no service and no handler: no PPS count. (The pin's
 *                    configuration is the box's since u-errant-0003.)
 *   partitions       none: no M5Launcher in the factory slot, so nothing
 *                    to import from it.
 *
 * u-errant-0003: the UART driver and I2C devices were here until
 * feckless-libs' u-feckless-0062 answered them in a box; the GNSS and the
 * accelerometer are the real ones now.
 *
 * Each of these comes out of this file when a box answers it -- the box's
 * call then replaces it at the next build, and boxcheck says which are
 * left. Not a stub of the map's own code: every name here is a library's.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#include "driver/gpio.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_wifi.h"

#include "feckless_net.h"
#include "wifi.h"

/* ---- GPIO: the PPS pin's interrupt ------------------------------------- */

esp_err_t gpio_install_isr_service(int intr_alloc_flags)
{
    (void)intr_alloc_flags;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t gpio_isr_handler_add(gpio_num_t gpio_num, gpio_isr_t isr_handler, void *args)
{
    (void)gpio_num; (void)isr_handler; (void)args;
    return ESP_ERR_NOT_SUPPORTED;
}

/* ---- the flash's partitions -------------------------------------------- */

const esp_partition_t *esp_ota_get_running_partition(void) { return NULL; }

esp_partition_iterator_t esp_partition_find(esp_partition_type_t type,
                                            esp_partition_subtype_t subtype, const char *label)
{
    (void)type; (void)subtype; (void)label;
    return NULL;
}

const esp_partition_t *esp_partition_find_first(esp_partition_type_t type,
                                                esp_partition_subtype_t subtype, const char *label)
{
    (void)type; (void)subtype; (void)label;
    return NULL;
}

const esp_partition_t *esp_partition_get(esp_partition_iterator_t iterator)
{
    (void)iterator;
    return NULL;
}

esp_partition_iterator_t esp_partition_next(esp_partition_iterator_t iterator)
{
    (void)iterator;
    return NULL;
}

void esp_partition_iterator_release(esp_partition_iterator_t iterator) { (void)iterator; }

esp_err_t esp_partition_read(const esp_partition_t *partition, size_t src_offset, void *dst,
                             size_t size)
{
    (void)partition; (void)src_offset; (void)dst; (void)size;
    return ESP_ERR_NOT_SUPPORTED;
}

/* ---- the network handler ----------------------------------------------- */

/* The box answers the network now (feckless-libs' u-feckless-0083/0084:
 * box_wifi.c, box_net.c), the radio, the saved list, sockets, HTTP and
 * the portal's server; what is left here is what it still does not.
 *
 * feckless_net_started(): no host call, and in a box the host is the one
 * that started it -- standalone.c calls feckless_net_start() before the
 * box is made, as a launcher does. */
bool feckless_net_started(void) { return true; }

/* wifiloc's scan: no quiet scan in the box yet; none, as before. */
int wifi_scan_list_quiet(wifi_seen_t *out, int max) { (void)out; (void)max; return 0; }

/* The portal's DNS offer in the AP's lease (portal.c dhcp_offer_dns()):
 * no host call. Each fails before touching anything, so the AP's DHCP
 * server runs as the host started it; the setup page is reached at the
 * AP's address rather than by a captive-portal prompt. */
esp_err_t esp_netif_set_dns_info(esp_netif_t *esp_netif, esp_netif_dns_type_t type,
                                 esp_netif_dns_info_t *dns)
{
    (void)esp_netif; (void)type; (void)dns;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t esp_netif_dhcps_start(esp_netif_t *esp_netif) { (void)esp_netif; return ESP_ERR_NOT_SUPPORTED; }
esp_err_t esp_netif_dhcps_stop(esp_netif_t *esp_netif) { (void)esp_netif; return ESP_ERR_NOT_SUPPORTED; }

esp_err_t esp_netif_dhcps_option(esp_netif_t *esp_netif, esp_netif_dhcp_option_mode_t opt_op,
                                 esp_netif_dhcp_option_id_t opt_id, void *opt_val, uint32_t opt_len)
{
    (void)esp_netif; (void)opt_op; (void)opt_id; (void)opt_val; (void)opt_len;
    return ESP_ERR_NOT_SUPPORTED;
}
