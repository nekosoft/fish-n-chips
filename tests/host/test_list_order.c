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

    printf("%d/%d passed\n", s_run - s_fail, s_run);
    return s_fail ? 1 : 0;
}
