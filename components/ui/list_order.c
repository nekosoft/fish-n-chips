#include "list_order.h"

#include <ctype.h>
#include <stdio.h>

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

list_section_t list_key_section(const list_key_t *k)
{
    return k->group > 0 ? LIST_SEC_MATCHED : k->group == 0 ? LIST_SEC_OTHERS : LIST_SEC_IGNORED;
}

void list_divider_text(list_section_t s, unsigned count, char *out, int out_len)
{
    static const char *const names[LIST_SEC_COUNT] = {"MATCHED", "OTHERS", "IGNORED"};
    snprintf(out, (size_t)out_len, "%s (%u)", names[s < LIST_SEC_COUNT ? s : LIST_SEC_OTHERS], count);
}

int list_layout(const list_section_t *sec, int n, int *lines, int *counts)
{
    int nl = 0, div = -1;
    for (int i = 0; i < n; i++) {
        if (i == 0 || sec[i] != sec[i - 1]) {
            div = nl;
            counts[nl] = 0;
            lines[nl++] = -1 - (int)sec[i];
        }
        counts[div]++;
        counts[nl] = 0;
        lines[nl++] = i;
    }
    return nl;
}

int list_line_of_row(const int *lines, int nlines, int row)
{
    if (row < 0) /* the mode row; dividers are negative too */
        return -1;
    for (int j = 0; j < nlines; j++)
        if (lines[j] == row)
            return j;
    return -1;
}

int list_scroll_top(const int *h, int nlines, int sel, int avail)
{
    if (sel < 0 || sel >= nlines)
        return 0;
    int top = sel, above = 0, budget = (avail - h[sel]) / 2;
    while (top > 0 && above + h[top - 1] <= budget)
        above += h[--top];
    /* Near the end: pull earlier lines down into any space left below. */
    int used = 0;
    for (int j = top; j < nlines; j++)
        used += h[j];
    while (top > 0 && used + h[top - 1] <= avail)
        used += h[--top];
    return top;
}
