/* Host tests for the Remote ID decoder. Messages are built here field by
 * field from the published layout (ASTM F3411 / Open Drone ID), so the
 * test does not share code with the decoder. */
#include <stdio.h>
#include <string.h>

#include "remoteid.h"

static int s_run, s_fail;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        s_run++;                                                                                                       \
        if (!(cond)) {                                                                                                 \
            s_fail++;                                                                                                  \
            printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);                                                     \
        }                                                                                                              \
    } while (0)

static void put_i32(uint8_t *p, int32_t v)
{
    uint32_t u = (uint32_t)v;
    p[0] = (uint8_t)u;
    p[1] = (uint8_t)(u >> 8);
    p[2] = (uint8_t)(u >> 16);
    p[3] = (uint8_t)(u >> 24);
}

static void put_u16(uint8_t *p, unsigned v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void msg_basic(uint8_t m[25], int id_type, int ua_type, const char *id)
{
    memset(m, 0, 25);
    m[0] = 0x02; /* type 0, protocol version 2 */
    m[1] = (uint8_t)(id_type << 4 | ua_type);
    memcpy(&m[2], id, strlen(id));
}

/* alt/height in metres; speed in quarter m/s steps. */
static void msg_location(uint8_t m[25], int status, int heading, int speed_raw, int fast, int32_t lat, int32_t lon,
                         int alt_m, int height_m, int above_ground)
{
    memset(m, 0, 25);
    m[0] = 0x12;
    m[1] = (uint8_t)(status << 4 | (above_ground ? 4 : 0) | (heading >= 180 ? 2 : 0) | (fast ? 1 : 0));
    m[2] = (uint8_t)(heading >= 180 ? heading - 180 : heading);
    m[3] = (uint8_t)speed_raw;
    put_i32(&m[5], lat);
    put_i32(&m[9], lon);
    put_u16(&m[15], alt_m == -9999 ? 0 : (unsigned)((alt_m + 1000) * 2));
    put_u16(&m[17], height_m == -9999 ? 0 : (unsigned)((height_m + 1000) * 2));
}

static void msg_system(uint8_t m[25], int loc_type, int32_t lat, int32_t lon)
{
    memset(m, 0, 25);
    m[0] = 0x42;
    m[1] = (uint8_t)loc_type;
    put_i32(&m[2], lat);
    put_i32(&m[6], lon);
}

/* Wrap a payload as an advert: a flags field, then the service data. (A
 * real Bluetooth 4 drone leaves the flags out so the 25-byte message fits
 * in 31 bytes; keeping them here checks that other fields are skipped.) */
static size_t as_advert(uint8_t *ad, const uint8_t *payload, size_t n)
{
    size_t at = 0;
    ad[at++] = 2;
    ad[at++] = 0x01;
    ad[at++] = 0x06;
    ad[at++] = (uint8_t)(n + 5);
    ad[at++] = 0x16;
    ad[at++] = 0xFA;
    ad[at++] = 0xFF;
    ad[at++] = 0x0D;
    ad[at++] = 0x07; /* counter */
    memcpy(&ad[at], payload, n);
    return at + n;
}

int main(void)
{
    uint8_t m[25], ad[255];
    remoteid_t r;
    char buf[32];

    /* Basic ID */
    memset(&r, 0, sizeof(r));
    msg_basic(m, 1, 2, "1581F4XYZ00000000123");
    CHECK(remoteid_message(m, 25, &r));
    CHECK(r.have == REMOTEID_HAVE_ID);
    CHECK(r.id_type == 1 && r.ua_type == 2);
    CHECK(strcmp(r.id, "1581F4XYZ00000000123") == 0); /* all 20 characters, terminated */
    CHECK(strcmp(remoteid_ua_type_name(r.ua_type), "Multirotor") == 0);

    /* A second Basic ID of another kind does not replace a serial number. */
    msg_basic(m, 4, 2, "SESSION");
    CHECK(!remoteid_message(m, 25, &r));
    CHECK(strcmp(r.id, "1581F4XYZ00000000123") == 0);

    /* Non-printable bytes and trailing spaces in text. */
    memset(&r, 0, sizeof(r));
    msg_basic(m, 2, 1,
              "AB\x01"
              "C  ");
    CHECK(remoteid_message(m, 25, &r));
    CHECK(strcmp(r.id, "AB?C") == 0);

    /* Location: airborne, heading 270, 5.25 m/s, 43 m above takeoff. */
    msg_location(m, 2, 270, 21, 0, 515074000, -1278000, 120, 43, 0);
    CHECK(remoteid_message(m, 25, &r));
    CHECK(r.have & REMOTEID_HAVE_LOCATION);
    CHECK(r.status == 2 && r.heading_deg == 270);
    CHECK(r.speed_dms == 52);
    CHECK(r.has_position && r.lat_e7 == 515074000 && r.lon_e7 == -1278000);
    CHECK(r.alt_m == 120 && r.height_m == 43 && !r.height_above_ground);
    CHECK(strcmp(remoteid_status_name(r.status), "in the air") == 0);

    /* Location with nothing known: no fix, unknown speed, altitude, heading. */
    msg_location(m, 0, 0, 255, 1, 0, 0, -9999, -9999, 1);
    m[2] = 181; /* 181 + east/west 0 = 181: valid; force an invalid one below */
    m[1] |= 2;  /* 181 + 180 = 361: unknown */
    CHECK(remoteid_message(m, 25, &r));
    CHECK(!r.has_position);
    CHECK(r.speed_dms == REMOTEID_UNKNOWN && r.heading_deg == REMOTEID_UNKNOWN);
    CHECK(r.alt_m == REMOTEID_UNKNOWN && r.height_m == REMOTEID_UNKNOWN && r.height_above_ground);

    /* Fast speed range: 100 * 0.75 + 63.75 = 138.75 m/s. */
    msg_location(m, 2, 10, 100, 1, 1, 1, 0, 0, 0);
    CHECK(remoteid_message(m, 25, &r));
    CHECK(r.speed_dms == 1387);
    CHECK(r.alt_m == 0 && r.height_m == 0); /* sea level is a value, not "unknown" */

    /* Negative altitude: 100 m below the ellipsoid. */
    msg_location(m, 2, 10, 0, 0, 1, 1, -100, -5, 0);
    CHECK(remoteid_message(m, 25, &r));
    CHECK(r.alt_m == -100 && r.height_m == -5);

    /* System: where the pilot is. */
    msg_system(m, 1, 515080000, -1270000);
    CHECK(remoteid_message(m, 25, &r));
    CHECK((r.have & REMOTEID_HAVE_SYSTEM) && r.op_location_type == 1);
    CHECK(r.has_op_position && r.op_lat_e7 == 515080000 && r.op_lon_e7 == -1270000);

    /* Operator ID and Self ID. */
    memset(m, 0, 25);
    m[0] = 0x52;
    memcpy(&m[2], "GBR-OP-1234ABCD", 15);
    CHECK(remoteid_message(m, 25, &r));
    CHECK(strcmp(r.operator_id, "GBR-OP-1234ABCD") == 0);
    memset(m, 0, 25);
    m[0] = 0x32;
    memcpy(&m[2], "Roof survey", 11);
    CHECK(remoteid_message(m, 25, &r));
    CHECK(strcmp(r.description, "Roof survey") == 0);

    /* Authentication and unknown types are skipped; short input is refused. */
    memset(m, 0, 25);
    m[0] = 0x22;
    CHECK(!remoteid_message(m, 25, &r));
    m[0] = 0x92;
    CHECK(!remoteid_message(m, 25, &r));
    msg_basic(m, 1, 2, "X");
    CHECK(!remoteid_message(m, 24, &r));
    CHECK(!remoteid_message(NULL, 25, &r));

    /* Bluetooth 4 advert: one message per advert, building up. */
    memset(&r, 0, sizeof(r));
    msg_basic(m, 1, 2, "SERIAL1");
    size_t n = as_advert(ad, m, 25);
    CHECK(n == 34);
    CHECK(remoteid_ble_present(ad, n));
    CHECK(remoteid_from_ble(ad, n, &r));
    msg_location(m, 2, 90, 4, 0, 100000000, 200000000, 50, 10, 0);
    n = as_advert(ad, m, 25);
    CHECK(remoteid_from_ble(ad, n, &r));
    CHECK(r.have == (REMOTEID_HAVE_ID | REMOTEID_HAVE_LOCATION));
    CHECK(strcmp(r.id, "SERIAL1") == 0 && r.height_m == 10);

    /* Not Remote ID: another UUID, another app code, an ordinary advert. */
    n = as_advert(ad, m, 25);
    ad[5] = 0x5A; /* UUID FF5A */
    CHECK(!remoteid_ble_present(ad, n) && !remoteid_from_ble(ad, n, &r));
    n = as_advert(ad, m, 25);
    ad[7] = 0x0E;
    CHECK(!remoteid_ble_present(ad, n));
    static const uint8_t airtag[] = {0x1E, 0xFF, 0x4C, 0x00, 0x12, 0x19, 0x10, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                     0,    0,    0,    0,    0,    0,    0,    0, 0, 0, 0, 0, 0, 0, 0};
    CHECK(!remoteid_ble_present(airtag, sizeof(airtag)));
    CHECK(!remoteid_ble_present(NULL, 0));
    /* A field that claims to run past the end of the advert. */
    n = as_advert(ad, m, 25);
    CHECK(!remoteid_ble_present(ad, n - 4));

    /* Bluetooth 5 message pack: three messages in one advert. */
    uint8_t pack[3 + 3 * 25];
    pack[0] = 0xF2;
    pack[1] = 25;
    pack[2] = 3;
    msg_basic(&pack[3], 1, 2, "PACKED");
    msg_location(&pack[28], 2, 0, 8, 0, 515074000, -1278000, 80, 30, 0);
    msg_system(&pack[53], 0, 515074000, -1278000 + 14400);
    memset(&r, 0, sizeof(r));
    n = as_advert(ad, pack, sizeof(pack));
    CHECK(remoteid_from_ble(ad, n, &r));
    CHECK(r.have == (REMOTEID_HAVE_ID | REMOTEID_HAVE_LOCATION | REMOTEID_HAVE_SYSTEM));
    CHECK(strcmp(r.id, "PACKED") == 0 && r.speed_dms == 20 && r.op_location_type == 0);

    /* A pack cut short keeps the messages that arrived whole. */
    memset(&r, 0, sizeof(r));
    CHECK(remoteid_message(pack, 3 + 25 + 10, &r));
    CHECK(r.have == REMOTEID_HAVE_ID);
    /* Bad pack headers. */
    pack[1] = 24;
    CHECK(!remoteid_message(pack, sizeof(pack), &r));
    pack[1] = 25;
    pack[2] = 10;
    CHECK(!remoteid_message(pack, sizeof(pack), &r));

    /* Distance. 0.0144 degrees of longitude at 51.5074 N is about 1 km. */
    int32_t d = remoteid_distance_m(515074000, -1278000, 515074000, -1278000 + 144000);
    CHECK(d > 985 && d < 1010);
    /* 0.001 degrees of latitude is 111.3 m, anywhere. */
    d = remoteid_distance_m(-338688000, 1512093000, -338678000, 1512093000);
    CHECK(d >= 110 && d <= 112);
    CHECK(remoteid_distance_m(10, 10, 10, 10) == 0);
    /* On the equator longitude is full size. */
    d = remoteid_distance_m(0, 0, 0, 10000);
    CHECK(d >= 110 && d <= 112);

    /* Position text. */
    remoteid_format_position(515074000, -1278000, buf, sizeof(buf));
    CHECK(strcmp(buf, "51.50740, -0.12780") == 0);
    remoteid_format_position(-338688123, 1512093456, buf, sizeof(buf));
    CHECK(strcmp(buf, "-33.86881, 151.20935") == 0);
    remoteid_format_position(-500, 0, buf, sizeof(buf)); /* small and negative keeps its sign */
    CHECK(strcmp(buf, "-0.00005, 0.00000") == 0);
    char tiny[6];
    remoteid_format_position(515074000, -1278000, tiny, sizeof(tiny));
    CHECK(strlen(tiny) < sizeof(tiny));

    printf("%d/%d passed\n", s_run - s_fail, s_run);
    return s_fail ? 1 : 0;
}
