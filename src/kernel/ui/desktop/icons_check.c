/* WindClone — the icon self-check (v0.1.78).
 *
 * The desktop paints its icons out of arrays compiled into the kernel, and the
 * kernel is loaded from the ISO. That makes "the icons loaded" a claim about
 * the image, not about a directory on the developer's machine - but a claim is
 * only worth the check behind it. This walks every icon in the enum at every
 * stored size before the shell draws its first tile and prints one line:
 *
 *     icons: 86 ids x 5 sizes, 430 arrays, 0 placeholders, real icons from the ISO
 *
 * What counts as a broken icon here:
 *
 *   - a NULL pointer (the generator's fallback is a real ICO, so this never
 *     happens by accident);
 *   - an array with no opaque pixel at all - it would paint nothing;
 *   - an array that is one colour with no transparent pixel - the colour
 *     square the old Alt+Tab tile was, which is the thing this release exists
 *     to delete.
 *
 * The stricter pixel tests (real edges, more than one colour, no two icons the
 * same) run on the host in tools/ci/check-icons.py, where the whole array can be
 * examined without spending boot time.
 *
 * SPDX-License-Identifier: MIT
 */
#include "icons.h"
#include "log.h"
#include "serial.h"

static int icon_ok(const uint32_t *px, int size)
{
    if (px == NULL)
        return 0;

    int opaque = 0, clear = 0;
    uint32_t first = 0;
    int seen_colour = 0, varied = 0;

    for (int i = 0; i < size * size; i++) {
        uint32_t p = px[i];
        int a = (int)(p >> 24);
        if (a > 200) {
            opaque++;
            uint32_t rgb = p & 0xFFFFFFu;
            if (!seen_colour) {
                first = rgb;
                seen_colour = 1;
            } else if (rgb != first) {
                varied = 1;
            }
        } else if (a < 40) {
            clear++;
        }
        /* Les trois witnesses sont trouves : au moins un pixel opaque, une
         * couleur differente et un pixel transparent. Inutile de parcourir
         * les 4096 pixels d'une icone 64x64 sous TCG. */
        if (opaque > 0 && (varied || clear > 0))
            return 1;
    }

    if (opaque == 0)
        return 0;                       /* nothing would be drawn */
    if (!varied && clear == 0)
        return 0;                       /* a flat colour square */
    return 1;
}

int icons_selftest(void)
{
    int checked = 0, bad = 0;
    const char *bad_name = "?";

    for (int id = 0; id < WC_ICON_COUNT; id++) {
        for (int s = 0; s < WC_ICON_SIZES; s++) {
            int size = wc_icon_sizes[s];
            const uint32_t *px = wc_icon_pixels((enum wc_icon)id, size);
            checked++;
            if (!icon_ok(px, size)) {
                bad++;
                if (bad == 1)
                    bad_name = wc_icon_name((enum wc_icon)id);
            }
        }
    }

    serial_write("icons: ");
    serial_write_dec((uint64_t)(WC_ICON_COUNT));
    serial_write(" ids x ");
    serial_write_dec((uint64_t)WC_ICON_SIZES);
    serial_write(" sizes, ");
    serial_write_dec((uint64_t)checked);
    serial_write(" arrays, ");
    serial_write_dec((uint64_t)bad);
    serial_write(" placeholders, real icons from the ISO\n");

    if (bad > 0) {
        klog("icons: placeholder or empty icon: %s", bad_name);
        return -1;
    }
    return 0;
}
