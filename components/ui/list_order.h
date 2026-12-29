#pragma once

/*
 * Row order for the ALERT / SNIFF lists, and SNIFF's sort and filter modes.
 * Pure C (no ESP-IDF) so the host tests can check it.
 *
 * Every mode keeps the same groups in the same order: behaviour alerts,
 * then matches by severity (and network-name rows), then unmatched
 * devices, with ignored ones last. The mode only orders rows within a
 * group, or leaves one radio out.
 */

#include <stdbool.h>

typedef enum {
    SNIFF_STRONGEST, /* strongest signal first: the default, and ALERT's order */
    SNIFF_WEAKEST,
    SNIFF_AZ,
    SNIFF_ZA,
    SNIFF_WIFI_ONLY, /* strongest first */
    SNIFF_BT_ONLY,   /* strongest first */
    SNIFF_MODE_COUNT
} sniff_mode_t;

typedef struct {
    int group;        /* higher sorts first; see the comment above */
    int rssi;         /* 0 for rows without one (behaviour alerts, network names) */
    const char *name; /* what the row shows: match label, name, SSID */
    bool unnamed;     /* no name to sort by (a bare address, <hidden>): after the named ones, by signal */
    bool wifi;        /* Wi-Fi device or network-name row */
    bool bt;          /* Bluetooth device */
} list_key_t;

/* Short label for the mode row, at most 15 characters (the v1.1 row). */
const char *sniff_mode_label(sniff_mode_t m);

/* False if the mode leaves this row out. */
bool sniff_mode_keeps(sniff_mode_t m, const list_key_t *k);

/* < 0 if `a` goes above `b`, > 0 if below, 0 if either order will do. */
int list_key_cmp(sniff_mode_t m, const list_key_t *a, const list_key_t *b);

/*
 * SNIFF's sections, each under a divider line ("MATCHED (3)"): matched
 * devices and network-name rows, then unmatched ones, then ignored ones.
 */
typedef enum { LIST_SEC_MATCHED, LIST_SEC_OTHERS, LIST_SEC_IGNORED, LIST_SEC_COUNT } list_section_t;

list_section_t list_key_section(const list_key_t *k);

/* Divider text for a section with `count` rows, e.g. "MATCHED (3)": at
 * most 15 characters (the v1.1 row) for counts below 1000. */
void list_divider_text(list_section_t s, unsigned count, char *out, int out_len);

/*
 * The lines SNIFF draws for `n` sorted rows whose sections are `sec[i]`:
 * a divider before each run of rows in one section, then the rows.
 * lines[j] >= 0 is a row index; < 0 is a divider, for section -1 - lines[j],
 * whose row count is counts[j]. `lines` and `counts` need room for
 * n + LIST_SEC_COUNT entries. Returns the number of lines.
 */
int list_layout(const list_section_t *sec, int n, int *lines, int *counts);

/* The line showing row `row`, or -1. */
int list_line_of_row(const int *lines, int nlines, int row);

/*
 * First line to draw so line `sel` sits near the middle of `avail` pixels
 * of lines `h[0..nlines)` high, without leaving space at the bottom that
 * earlier lines could fill. sel < 0 (nothing selected below the mode row):
 * the top.
 */
int list_scroll_top(const int *h, int nlines, int sel, int avail);
