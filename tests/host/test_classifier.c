/* Host tests for components/classifier against the real signature catalogue.
 * Run: tests/host/run.sh
 * Each case is a hand-built advert / SSID and the category + confidence the
 * catalogue should give it. Update when signatures change on purpose. */
#include <stdio.h>
#include <string.h>

#include "classifier.h"

static int s_fails, s_total;

#define ANY_CONF (-1)

/* `mac` is written MSB first (as printed); the classifier takes NimBLE order. */
static void ble(const char *what, const uint8_t mac_msb[6], const uint8_t *ad, size_t n, sig_category_t want,
                int want_conf)
{
    uint8_t nimble[6];
    for (int i = 0; i < 6; i++)
        nimble[i] = mac_msb[5 - i];
    sig_confidence_t c;
    sig_category_t got = classifier_ble(nimble, ad, n, &c, NULL);
    int ok = got == want && (want == SIG_CAT_NONE || want_conf == ANY_CONF || (int)c == want_conf);
    printf("%s ble  %-36s -> %-12s conf=%d\n", ok ? "ok  " : "FAIL", what, got ? sig_labels[got] : "(none)", c);
    s_fails += !ok;
    s_total++;
}

static void wifi(const char *ssid, const uint8_t bssid[6], sig_category_t want, int want_conf)
{
    sig_confidence_t c;
    sig_category_t got = classifier_wifi(ssid, bssid, &c, NULL);
    int ok = got == want && (want == SIG_CAT_NONE || want_conf == ANY_CONF || (int)c == want_conf);
    printf("%s wifi %-36s -> %-12s conf=%d\n", ok ? "ok  " : "FAIL", ssid, got ? sig_labels[got] : "(none)", c);
    s_fails += !ok;
    s_total++;
}

static void check(const char *what, int ok)
{
    printf("%s      %s\n", ok ? "ok  " : "FAIL", what);
    s_fails += !ok;
    s_total++;
}

#define AD(...) (const uint8_t[]){__VA_ARGS__}, sizeof((const uint8_t[]){__VA_ARGS__})
#define LOW     SIG_CONF_LOW
#define MED     SIG_CONF_MEDIUM
#define HIGH    SIG_CONF_HIGH

static const uint8_t MAC0[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55}; /* random, matches no OUI */

int main(void)
{
    /* --- Apple Find My --- */
    ble("AirTag separated 4C00 12 19", MAC0, AD(2, 1, 6, 7, 0xFF, 0x4C, 0x00, 0x12, 0x19, 0xAA, 0xBB), SIG_CAT_AIRTAG,
        MED);
    ble("Apple near-owner 4C00 12 02", MAC0, AD(7, 0xFF, 0x4C, 0x00, 0x12, 0x02, 0x00, 0x01), SIG_CAT_APPLE_FINDMY,
        LOW);
    ble("Apple other 4C00 10", MAC0, AD(5, 0xFF, 0x4C, 0x00, 0x10, 0x05), SIG_CAT_NONE, 0);

    /* --- Samsung / Google / Tile / Chipolo --- */
    ble("SmartTag service data FD5A", MAC0, AD(5, 0x16, 0x5A, 0xFD, 0x01, 0x02), SIG_CAT_SMARTTAG, HIGH);
    ble("Samsung UUID list FD59 (unregistered)", MAC0, AD(3, 0x03, 0x59, 0xFD), SIG_CAT_SMARTTAG, MED);
    ble("SmartTag overmature 0x13", MAC0, AD(5, 0x16, 0x5A, 0xFD, 0x13, 0x00), SIG_CAT_SMARTTAG_AWAY, MED);
    ble("SmartTag connected 0x15", MAC0, AD(5, 0x16, 0x5A, 0xFD, 0x15, 0x00), SIG_CAT_SMARTTAG, HIGH);
    ble("DULT FCB2", MAC0, AD(5, 0x16, 0xB2, 0xFC, 0x01, 0x00), SIG_CAT_DULT, MED);
    ble("Chipolo company id 0x08C3", MAC0, AD(4, 0xFF, 0xC3, 0x08, 0x01), SIG_CAT_CHIPOLO, MED);
    ble("IQAir 0x060A is not Chipolo", MAC0, AD(4, 0xFF, 0x0A, 0x06, 0x01), SIG_CAT_NONE, 0);
    ble("Tile unactivated FEEC", MAC0, AD(3, 0x03, 0xEC, 0xFE), SIG_CAT_TILE, LOW);
    ble("Samsung phone, manuf 7500 only", MAC0, AD(5, 0xFF, 0x75, 0x00, 0x01, 0x02), SIG_CAT_NONE, 0);
    ble("Google FMDN frame 0x41 (separated)", MAC0, AD(5, 0x16, 0xAA, 0xFE, 0x41, 0x99), SIG_CAT_GOOGLE_AWAY, HIGH);
    ble("Google FMDN frame 0x40", MAC0, AD(4, 0x16, 0xAA, 0xFE, 0x40), SIG_CAT_GOOGLE_FINDMY, MED);
    ble("Eddystone-UID FEAA frame 0x00", MAC0, AD(4, 0x16, 0xAA, 0xFE, 0x00), SIG_CAT_NONE, 0);
    ble("Google device, manuf E000 only", MAC0, AD(4, 0xFF, 0xE0, 0x00, 0x01), SIG_CAT_NONE, 0);
    ble("Fast Pair FE2C", MAC0, AD(6, 0x16, 0x2C, 0xFE, 0x01, 0x02, 0x03), SIG_CAT_GOOGLE_FASTPAIR, LOW);
    ble("Tile FEED in UUID list", MAC0, AD(5, 0x03, 0x0F, 0x18, 0xED, 0xFE), SIG_CAT_TILE, HIGH);
    ble("Chipolo name", MAC0, AD(8, 0x09, 'C', 'H', 'I', 'P', 'O', 'L', 'O'), SIG_CAT_CHIPOLO, LOW);
    ble("Chipolo FE33 outranks name", MAC0, AD(3, 0x03, 0x33, 0xFE, 8, 0x09, 'C', 'H', 'I', 'P', 'O', 'L', 'O'),
        SIG_CAT_CHIPOLO, HIGH);

    /* --- drones / wearables / cameras --- */
    ble("Remote ID FFFA 0D + counter", MAC0, AD(6, 0x16, 0xFA, 0xFF, 0x0D, 0x07, 0x02), SIG_CAT_DRONE_RID, HIGH);
    ble("FFFA with other app code", MAC0, AD(5, 0x16, 0xFA, 0xFF, 0x01, 0x07), SIG_CAT_NONE, 0);
    ble("Luxottica company id", MAC0, AD(4, 0xFF, 0x53, 0x0D, 0x01), SIG_CAT_META_GLASSES, MED);
    ble("Meta company id (Quest too)", MAC0, AD(4, 0xFF, 0x8E, 0x05, 0x01), SIG_CAT_META_GLASSES, LOW);
    ble("GoPro FEA6", MAC0, AD(3, 0x02, 0xA6, 0xFE), SIG_CAT_GOPRO, HIGH);

    /* --- police --- */
    ble("Axon OUI 00:25:DF", (const uint8_t[6]){0x00, 0x25, 0xDF, 1, 2, 3}, AD(2, 1, 6), SIG_CAT_AXON, MED);
    ble("TASER company id 0x034D", MAC0, AD(4, 0xFF, 0x4D, 0x03, 0x00), SIG_CAT_AXON, MED);
    ble("Flock battery name", MAC0, AD(15, 0x09, 'F', 'S', ' ', 'E', 'x', 't', ' ', 'B', 'a', 't', 't', 'e', 'r', 'y'),
        SIG_CAT_FLOCK_BLE, MED);

    /* --- Flipper Zero --- */
    ble("Flipper service 3082 (white)", MAC0, AD(3, 0x03, 0x82, 0x30), SIG_CAT_FLIPPER, HIGH);
    ble("Flipper name", MAC0, AD(12, 0x09, 'F', 'l', 'i', 'p', 'p', 'e', 'r', ' ', 'B', 'o', 'b'), SIG_CAT_FLIPPER,
        MED);
    ble("Flipper OUI 0C:FA:22 (byte order)", (const uint8_t[6]){0x0C, 0xFA, 0x22, 1, 2, 3}, AD(2, 1, 6),
        SIG_CAT_FLIPPER, MED);
    ble("reversed OUI must not match", (const uint8_t[6]){3, 2, 1, 0x22, 0xFA, 0x0C}, AD(2, 1, 6), SIG_CAT_NONE, 0);
    ble("ST prefix 80:E1:26", (const uint8_t[6]){0x80, 0xE1, 0x26, 1, 2, 3}, AD(2, 1, 6), SIG_CAT_FLIPPER, LOW);

    /* --- Tesla --- */
    ble("Tesla phone key name", MAC0,
        AD(19, 0x09, 'S', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'a', 'b', 'c', 'd', 'e', 'f', 'C'),
        SIG_CAT_TESLA, MED);
    ble("Tesla-like name, bad suffix", MAC0,
        AD(19, 0x09, 'S', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'a', 'b', 'c', 'd', 'e', 'f', 'X'),
        SIG_CAT_NONE, 0);

    /* --- BLE serial modules --- */
    ble("HM-10: HMSoft + FFE0", MAC0, AD(3, 0x03, 0xE0, 0xFF, 7, 0x09, 'H', 'M', 'S', 'o', 'f', 't'),
        SIG_CAT_BLE_SERIAL, HIGH);
    ble("FFE0 only (cheap gadget)", MAC0, AD(3, 0x03, 0xE0, 0xFF), SIG_CAT_BLE_SERIAL, LOW);
    ble("HMSoftX is not HMSoft", MAC0, AD(8, 0x09, 'H', 'M', 'S', 'o', 'f', 't', 'X'), SIG_CAT_NONE, 0);

    /* --- malformed adverts --- */
    ble("service data shorter than UUID", MAC0, AD(2, 0x16, 0x5A), SIG_CAT_NONE, 0);
    ble("length runs past end", MAC0, AD(9, 0xFF, 0x4C), SIG_CAT_NONE, 0);
    ble("zero-length field", MAC0, AD(0), SIG_CAT_NONE, 0);

    /* --- Wi-Fi --- */
    static const uint8_t B0[6] = {0x02, 0, 0, 0, 0, 1};
    wifi("Flock-a1B2c3", B0, SIG_CAT_FLOCK, MED);
    wifi("Flock-a1B2c (5 chars)", B0, SIG_CAT_NONE, 0);
    wifi("FlockAP-1234 (dropped, unsourced)", B0, SIG_CAT_NONE, 0);
    wifi("any SSID on Flock OUI", (const uint8_t[6]){0xB4, 0x1E, 0x52, 1, 2, 3}, SIG_CAT_FLOCK, HIGH);
    wifi("Ring Setup 12", B0, SIG_CAT_RING, HIGH);
    wifi("Ring-ab12", B0, SIG_CAT_RING, LOW);
    wifi("NEST-1234 (dropped, unsourced)", B0, SIG_CAT_NONE, 0);
    wifi("Nest Labs OUI", (const uint8_t[6]){0x18, 0xB4, 0x30, 1, 2, 3}, SIG_CAT_NEST, MED);
    wifi("Hikvision OUI 44:19:B6", (const uint8_t[6]){0x44, 0x19, 0xB6, 1, 2, 3}, SIG_CAT_HIKVISION, MED);
    wifi("Dahua OUI 3C:EF:8C", (const uint8_t[6]){0x3C, 0xEF, 0x8C, 1, 2, 3}, SIG_CAT_DAHUA, MED);
    /* Professional CCTV (medium) and plate readers / enforcement (high), by IEEE prefix. */
    wifi("Axis OUI", (const uint8_t[6]){0xAC, 0xCC, 0x8E, 1, 2, 3}, SIG_CAT_AXIS, MED);
    wifi("Bosch Security Systems OUI", (const uint8_t[6]){0x00, 0x04, 0x63, 1, 2, 3}, SIG_CAT_BOSCH_CCTV, MED);
    wifi("Robert Bosch (cars, tools) is not a camera", (const uint8_t[6]){0x44, 0x36, 0x59, 1, 2, 3}, SIG_CAT_NONE, 0);
    wifi("Mobotix OUI", (const uint8_t[6]){0x00, 0x03, 0xC5, 1, 2, 3}, SIG_CAT_MOBOTIX, MED);
    wifi("Dallmeier OUI", (const uint8_t[6]){0x00, 0x0B, 0x02, 1, 2, 3}, SIG_CAT_DALLMEIER, MED);
    wifi("Hanwha Vision OUI", (const uint8_t[6]){0xE4, 0x30, 0x22, 1, 2, 3}, SIG_CAT_HANWHA, MED);
    wifi("Samsung Techwin OUI", (const uint8_t[6]){0x00, 0x09, 0x18, 1, 2, 3}, SIG_CAT_HANWHA, MED);
    wifi("Verkada OUI", (const uint8_t[6]){0xE0, 0xA7, 0x00, 1, 2, 3}, SIG_CAT_VERKADA, MED);
    wifi("Avigilon Alta OUI", (const uint8_t[6]){0x70, 0x1A, 0xD5, 1, 2, 3}, SIG_CAT_AVIGILON, MED);
    wifi("Uniview OUI", (const uint8_t[6]){0x88, 0x26, 0x3F, 1, 2, 3}, SIG_CAT_UNIVIEW, MED);
    wifi("Genetec Inc OUI", (const uint8_t[6]){0x0C, 0xBF, 0x15, 1, 2, 3}, SIG_CAT_GENETEC, MED);
    wifi("GENETEC Corporation (Japan) is not Genetec", (const uint8_t[6]){0x00, 0x0A, 0xB1, 1, 2, 3}, SIG_CAT_NONE, 0);
    wifi("Jenoptik OUI", (const uint8_t[6]){0x00, 0x04, 0x4C, 1, 2, 3}, SIG_CAT_JENOPTIK, LOW);
    wifi("Gatsometer OUI", (const uint8_t[6]){0x00, 0x18, 0x29, 1, 2, 3}, SIG_CAT_GATSO, MED);
    wifi("Sensys Traffic OUI", (const uint8_t[6]){0x00, 0x22, 0x9F, 1, 2, 3}, SIG_CAT_GATSO, MED);
    wifi("Arvoo OUI", (const uint8_t[6]){0x00, 0x1E, 0x22, 1, 2, 3}, SIG_CAT_ARVOO, MED);
    wifi("Q-Free OUI", (const uint8_t[6]){0x64, 0x55, 0x63, 1, 2, 3}, SIG_CAT_QFREE, LOW);
    wifi("EZVIZ_C12345678", B0, SIG_CAT_EZVIZ, HIGH);
    wifi("Tapo_Cam_1A2B", B0, SIG_CAT_TAPO, HIGH);
    wifi("70mai_M300_ab12", B0, SIG_CAT_DASHCAM, MED);
    wifi("GP24500702", B0, SIG_CAT_GOPRO_WIFI, MED);
    wifi("Axon OUI on Wi-Fi", (const uint8_t[6]){0x00, 0x25, 0xDF, 1, 2, 3}, SIG_CAT_AXON_WIFI, MED);
    wifi("Cradlepoint OUI", (const uint8_t[6]){0x00, 0x30, 0x44, 1, 2, 3}, SIG_CAT_FLEET_MODEM, LOW);
    wifi("Pineapple_1A2B", B0, SIG_CAT_PINEAPPLE, HIGH);
    wifi("pineapple1a2b (Mark V)", B0, SIG_CAT_NONE, 0); /* regex needs the exact 4-hex tail */
    wifi("pineapple1A2B", B0, SIG_CAT_PINEAPPLE, MED);
    wifi("HomeWifi on 00:13:37", (const uint8_t[6]){0x00, 0x13, 0x37, 1, 2, 3}, SIG_CAT_PINEAPPLE, LOW);
    wifi("HomeWifi", B0, SIG_CAT_NONE, 0);

    /* --- saying why something matched --- */
    {
        char why[64];
        uint8_t type = 0;
        sig_match_t m = {0};
        sig_confidence_t c;
        const uint8_t tag[] = {5, 0x16, 0x5A, 0xFD, 0x13, 0x00};
        classifier_ble(MAC0, tag, sizeof(tag), &c, &m);
        classifier_describe(m, why, sizeof(why), &type);
        printf("       why: %s\n", why);
        check("describe: SmartTag away names the service data", strstr(why, "service data FD5A") && type == 0x16);
        const uint8_t airtag[] = {7, 0xFF, 0x4C, 0x00, 0x12, 0x19, 0xAA, 0xBB};
        classifier_ble(MAC0, airtag, sizeof(airtag), &c, &m);
        classifier_describe(m, why, sizeof(why), &type);
        check("describe: Apple away names the maker data", strcmp(why, "maker data 4C 00 12 19") == 0 && type == 0xFF);
        classifier_wifi("x", (const uint8_t[6]){0xB4, 0x1E, 0x52, 1, 2, 3}, &c, &m);
        classifier_describe(m, why, sizeof(why), &type);
        check("describe: Flock by address prefix", strcmp(why, "address B4:1E:52") == 0 && type == 0);
        char tiny[8];
        classifier_describe(m, tiny, sizeof(tiny), NULL);
        check("describe: truncates safely", strlen(tiny) == 7);
        classifier_describe((sig_match_t){.entry = 250}, why, sizeof(why), NULL);
        check("describe: bad index gives empty text", why[0] == 0);
    }

    /* --- relabelling a device whose adverts change --- */
    check("relabel: unlabelled device takes its first match", classifier_should_relabel(SIG_CAT_NONE, SIG_CAT_TILE, 0));
    check("relabel: a non-matching advert never unlabels",
          !classifier_should_relabel(SIG_CAT_TILE, SIG_CAT_NONE, 10 * 60 * 1000));
    check("relabel: SmartTag -> away at once (higher priority)",
          classifier_should_relabel(SIG_CAT_SMARTTAG, SIG_CAT_SMARTTAG_AWAY, 0));
    check("relabel: away -> SmartTag not while away is still heard",
          !classifier_should_relabel(SIG_CAT_SMARTTAG_AWAY, SIG_CAT_SMARTTAG, 5000));
    check("relabel: away -> SmartTag once away has gone quiet",
          classifier_should_relabel(SIG_CAT_SMARTTAG_AWAY, SIG_CAT_SMARTTAG, CLASSIFIER_RELABEL_AFTER_MS));
    check("relabel: Apple FM -> Apple away at once",
          classifier_should_relabel(SIG_CAT_APPLE_FINDMY, SIG_CAT_AIRTAG, 0));
    check("relabel: same category is not a change", !classifier_should_relabel(SIG_CAT_TILE, SIG_CAT_TILE, 60000));

    printf("\n%d/%d passed\n", s_total - s_fails, s_total);
    return s_fails != 0;
}
