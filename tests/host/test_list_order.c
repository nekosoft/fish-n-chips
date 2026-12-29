/* Host tests for the ALERT / SNIFF row order and SNIFF's sort and filter
 * modes (components/ui/list_order.c). */
#include <stdio.h>
#include <string.h>

#include "list_order.h"

static int s_run, s_fail;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        s_run++;                                                                                                       \
        if (!(cond)) {                                                                                                 \
            s_fail++;                                                                                                  \
            printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);                                                     \
        }                                                                                                              \
    } while (0)

/* Groups as ui.c gives them. */
enum { G_UNMATCHED = 0, G_INFO = 20, G_WARN = 30, G_ALERT = 40 };

static list_key_t bt(int group, int rssi, const char *name, bool unnamed)
{
    return (list_key_t){.group = group, .rssi = rssi, .name = name, .unnamed = unnamed, .bt = true};
}
static list_key_t wifi(int group, int rssi, const char *name, bool unnamed)
{
    return (list_key_t){.group = group, .rssi = rssi, .name = name, .unnamed = unnamed, .wifi = true};
}

/* Filter and sort like collect_rows (stable insertion sort); returns the count. */
static size_t order(sniff_mode_t m, list_key_t *k, size_t n)
{
    size_t kept = 0;
    for (size_t i = 0; i < n; i++)
        if (sniff_mode_keeps(m, &k[i]))
            k[kept++] = k[i];
    for (size_t i = 1; i < kept; i++) {
        list_key_t tmp = k[i];
        size_t j = i;
        while (j > 0 && list_key_cmp(m, &k[j - 1], &tmp) > 0) {
            k[j] = k[j - 1];
            j--;
        }
        k[j] = tmp;
    }
    return kept;
}

/* The names in order, space-separated. */
static const char *names(const list_key_t *k, size_t n)
{
    static char buf[256];
    buf[0] = 0;
    for (size_t i = 0; i < n; i++) {
        if (i)
            strcat(buf, " ");
        strcat(buf, k[i].name);
    }
    return buf;
}

static size_t fixture(list_key_t *k)
{
    size_t n = 0;
    k[n++] = bt(G_UNMATCHED, -70, "beacon", false);
    k[n++] = wifi(G_UNMATCHED, -40, "Office", false);
    k[n++] = bt(G_ALERT, -90, "AirTag", false); /* a match: above everything unmatched, whatever its signal */
    k[n++] = bt(G_UNMATCHED, -50, "A1B2C3", true);
    k[n++] = wifi(G_UNMATCHED, -80, "<hidden>", true);
    k[n++] = wifi(G_UNMATCHED, -60, "cafe", false);
    k[n++] = bt(G_WARN, -30, "Tile", false);
    return n;
}

int main(void)
{
    list_key_t k[16];
    size_t n;

    n = order(SNIFF_STRONGEST, k, fixture(k));
    CHECK(n == 7);
    CHECK(strcmp(names(k, n), "AirTag Tile Office A1B2C3 cafe beacon <hidden>") == 0);

    n = order(SNIFF_WEAKEST, k, fixture(k));
    CHECK(strcmp(names(k, n), "AirTag Tile <hidden> beacon cafe A1B2C3 Office") == 0);

    /* Case-insensitive; unnamed after named both ways, strongest first. */
    n = order(SNIFF_AZ, k, fixture(k));
    CHECK(strcmp(names(k, n), "AirTag Tile beacon cafe Office A1B2C3 <hidden>") == 0);
    n = order(SNIFF_ZA, k, fixture(k));
    CHECK(strcmp(names(k, n), "AirTag Tile Office cafe beacon A1B2C3 <hidden>") == 0);

    n = order(SNIFF_WIFI_ONLY, k, fixture(k));
    CHECK(strcmp(names(k, n), "Office cafe <hidden>") == 0);
    n = order(SNIFF_BT_ONLY, k, fixture(k));
    CHECK(strcmp(names(k, n), "AirTag Tile A1B2C3 beacon") == 0);

    /* Severity order holds in every sort, including A-Z. */
    list_key_t s[3] = {bt(G_INFO, -40, "Apple", false), bt(G_ALERT, -90, "Zeta", false), bt(G_WARN, -60, "Mid", false)};
    for (int m = 0; m < SNIFF_WIFI_ONLY; m++) {
        list_key_t t[3];
        memcpy(t, s, sizeof(s));
        n = order((sniff_mode_t)m, t, 3);
        CHECK(n == 3 && strcmp(names(t, n), "Zeta Mid Apple") == 0);
    }

    /* Same name: strongest first, in both directions. */
    list_key_t d[2] = {bt(G_UNMATCHED, -80, "tv", false), bt(G_UNMATCHED, -40, "TV", false)};
    order(SNIFF_ZA, d, 2);
    CHECK(d[0].rssi == -40);

    /* Labels fit the v1.1's 15-column row. */
    for (int m = 0; m < SNIFF_MODE_COUNT; m++)
        CHECK(strlen(sniff_mode_label((sniff_mode_t)m)) <= 15);

    /* Sections: matched (twins included), others, ignored. */
    CHECK(list_key_section(&(list_key_t){.group = G_INFO}) == LIST_SEC_MATCHED);
    CHECK(list_key_section(&(list_key_t){.group = 25}) == LIST_SEC_MATCHED); /* network-name row */
    CHECK(list_key_section(&(list_key_t){.group = G_UNMATCHED}) == LIST_SEC_OTHERS);
    CHECK(list_key_section(&(list_key_t){.group = G_ALERT - 100}) == LIST_SEC_IGNORED);
    CHECK(list_key_section(&(list_key_t){.group = G_UNMATCHED - 100}) == LIST_SEC_IGNORED);

    /* A divider before each section, with that section's count. */
    {
        list_section_t sec[6] = {LIST_SEC_MATCHED, LIST_SEC_MATCHED, LIST_SEC_OTHERS,
                                 LIST_SEC_OTHERS,  LIST_SEC_OTHERS,  LIST_SEC_IGNORED};
        int lines[6 + LIST_SEC_COUNT], counts[6 + LIST_SEC_COUNT];
        int nl = list_layout(sec, 6, lines, counts);
        int want[] = {-1 - LIST_SEC_MATCHED, 0, 1, -1 - LIST_SEC_OTHERS, 2, 3, 4, -1 - LIST_SEC_IGNORED, 5};
        CHECK(nl == 9 && memcmp(lines, want, sizeof(want)) == 0);
        CHECK(counts[0] == 2 && counts[3] == 3 && counts[7] == 1);
        CHECK(list_line_of_row(lines, nl, 0) == 1);
        CHECK(list_line_of_row(lines, nl, 2) == 4);
        CHECK(list_line_of_row(lines, nl, 5) == 8);
        CHECK(list_line_of_row(lines, nl, -1) == -1); /* the mode row isn't a line */
        CHECK(list_line_of_row(lines, nl, 6) == -1);

        /* Only one section (e.g. nothing matched): one divider. */
        list_section_t one[2] = {LIST_SEC_OTHERS, LIST_SEC_OTHERS};
        nl = list_layout(one, 2, lines, counts);
        CHECK(nl == 3 && lines[0] == -1 - LIST_SEC_OTHERS && counts[0] == 2 && lines[1] == 0 && lines[2] == 1);
        CHECK(list_layout(one, 0, lines, counts) == 0); /* nothing: no dividers */
    }

    /* Divider text, and it fits the v1.1's 15 columns. */
    {
        char t[24];
        list_divider_text(LIST_SEC_MATCHED, 3, t, sizeof(t));
        CHECK(strcmp(t, "MATCHED (3)") == 0);
        list_divider_text(LIST_SEC_OTHERS, 25, t, sizeof(t));
        CHECK(strcmp(t, "OTHERS (25)") == 0);
        for (int s2 = 0; s2 < LIST_SEC_COUNT; s2++) {
            list_divider_text((list_section_t)s2, 999, t, sizeof(t));
            CHECK(strlen(t) <= 15);
        }
    }

    /* Scrolling: rows 18 px, dividers 13 px, 130 px to fill. */
    {
        int h[20];
        for (int j = 0; j < 20; j++)
            h[j] = (j == 0 || j == 4) ? 13 : 18;
        CHECK(list_scroll_top(h, 20, -1, 130) == 0); /* mode row: the top, divider showing */
        CHECK(list_scroll_top(h, 20, 1, 130) == 0);  /* first row: its divider still shows */
        CHECK(list_scroll_top(h, 20, 5, 130) == 2);  /* near the middle: 49 px above, 63 below */
        int top = list_scroll_top(h, 20, 19, 130);   /* the last row: the screen stays full */
        int used = 0;
        for (int j = top; j < 20; j++)
            used += h[j];
        CHECK(used <= 130 && used + h[top - 1] > 130);
        /* Everything fits: never scrolled. */
        CHECK(list_scroll_top(h, 5, 4, 130) == 0);
        /* Whichever line is selected stays on screen. */
        for (int sel = 0; sel < 20; sel++) {
            top = list_scroll_top(h, 20, sel, 130);
            used = 0;
            for (int j = top; j <= sel; j++)
                used += h[j];
            CHECK(top <= sel && used <= 130);
        }
    }

    printf("%d/%d passed\n", s_run - s_fail, s_run);
    return s_fail ? 1 : 0;
}
