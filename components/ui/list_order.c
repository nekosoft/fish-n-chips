#include "list_order.h"

#include <ctype.h>

const char *sniff_mode_label(sniff_mode_t m)
{
    switch (m) {
    case SNIFF_WEAKEST:
        return "Sort: weakest";
    case SNIFF_AZ:
        return "Sort: A-Z";
    case SNIFF_ZA:
        return "Sort: Z-A";
    case SNIFF_WIFI_ONLY:
        return "Only Wi-Fi";
    case SNIFF_BT_ONLY:
        return "Only BT";
    default:
        return "Sort: strongest";
    }
}

bool sniff_mode_keeps(sniff_mode_t m, const list_key_t *k)
{
    if (m == SNIFF_WIFI_ONLY)
        return k->wifi;
    if (m == SNIFF_BT_ONLY)
        return k->bt;
    return true;
}

static int name_cmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        int ca = tolower((unsigned char)*a), cb = tolower((unsigned char)*b);
        if (ca != cb || ca == 0)
            return ca - cb;
    }
}

int list_key_cmp(sniff_mode_t m, const list_key_t *a, const list_key_t *b)
{
    if (a->group != b->group)
        return a->group > b->group ? -1 : 1;
    if (m == SNIFF_AZ || m == SNIFF_ZA) {
        if (a->unnamed != b->unnamed) /* named first, in both directions */
            return a->unnamed ? 1 : -1;
        if (a->unnamed) /* a hex address isn't worth sorting by: strongest first */
            return b->rssi - a->rssi;
        int c = name_cmp(a->name, b->name);
        if (c != 0)
            return m == SNIFF_AZ ? c : -c;
        return b->rssi - a->rssi; /* same name: strongest first */
    }
    return m == SNIFF_WEAKEST ? a->rssi - b->rssi : b->rssi - a->rssi;
}
