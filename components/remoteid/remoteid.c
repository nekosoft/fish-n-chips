#include "remoteid.h"

#include <stdio.h>
#include <string.h>

/* Message types: the top four bits of a message's first byte. */
enum {
    MSG_BASIC_ID = 0x0,
    MSG_LOCATION = 0x1,
    MSG_AUTH = 0x2,
    MSG_SELF_ID = 0x3,
    MSG_SYSTEM = 0x4,
    MSG_OPERATOR_ID = 0x5,
    MSG_PACK = 0xF,
};

#define PACK_MAX_MESSAGES 9

/* Bluetooth framing. */
#define AD_TYPE_SERVICE_DATA_16 0x16
#define RID_UUID_LO             0xFA /* 0xFFFA, ASTM International */
#define RID_UUID_HI             0xFF
#define RID_APP_CODE            0x0D

static int32_t rd_i32(const uint8_t *p)
{
    return (int32_t)((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24);
}

static uint16_t rd_u16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

/* Altitudes and heights are sent as (metres + 1000) * 2; 0 means unknown. */
static int16_t decode_altitude(uint16_t raw)
{
    if (raw == 0)
        return REMOTEID_UNKNOWN;
    return (int16_t)((int32_t)raw / 2 - 1000);
}

/* Copy a fixed-width text field: printable ASCII only, stop at NUL, trim
 * trailing spaces. `out` holds n + 1 bytes. */
static void copy_text(char *out, const uint8_t *in, size_t n)
{
    size_t len = 0;
    for (size_t i = 0; i < n && in[i]; i++)
        out[len++] = (in[i] >= 0x20 && in[i] < 0x7F) ? (char)in[i] : '?';
    while (len && out[len - 1] == ' ')
        len--;
    out[len] = 0;
}

static bool decode_one(const uint8_t *m, remoteid_t *io)
{
    switch (m[0] >> 4) {
    case MSG_BASIC_ID: {
        uint8_t id_type = m[1] >> 4;
        /* A drone may send two Basic IDs (say a serial number and a
         * session id). Keep the serial number if we already have it. */
        if ((io->have & REMOTEID_HAVE_ID) && io->id_type == 1 && id_type != 1)
            return false;
        io->id_type = id_type;
        io->ua_type = m[1] & 0x0F;
        copy_text(io->id, &m[2], REMOTEID_ID_LEN);
        io->have |= REMOTEID_HAVE_ID;
        return true;
    }
    case MSG_LOCATION: {
        io->status = m[1] >> 4;
        io->height_above_ground = (m[1] & 0x04) != 0;
        bool east_west = (m[1] & 0x02) != 0, fast = (m[1] & 0x01) != 0;
        /* Heading: 0..179 in the byte, plus 180 if the east/west bit is set. */
        unsigned heading = m[2] + (east_west ? 180u : 0u);
        io->heading_deg = heading < 360 ? (int16_t)heading : REMOTEID_UNKNOWN;
        /* Speed: 0.25 m/s steps, or 0.75 m/s steps above 63.75 m/s.
         * The top of the fast range (255 m/s) means unknown. */
        if (fast && m[3] == 255)
            io->speed_dms = REMOTEID_UNKNOWN;
        else if (fast)
            io->speed_dms = (int16_t)((m[3] * 75 + 255 * 25) / 10);
        else
            io->speed_dms = (int16_t)(m[3] * 25 / 10);
        io->lat_e7 = rd_i32(&m[5]);
        io->lon_e7 = rd_i32(&m[9]);
        io->has_position = io->lat_e7 != 0 || io->lon_e7 != 0;
        io->alt_m = decode_altitude(rd_u16(&m[15]));
        io->height_m = decode_altitude(rd_u16(&m[17]));
        io->have |= REMOTEID_HAVE_LOCATION;
        return true;
    }
    case MSG_SELF_ID:
        copy_text(io->description, &m[2], sizeof(io->description) - 1);
        io->have |= REMOTEID_HAVE_SELF;
        return true;
    case MSG_SYSTEM:
        io->op_location_type = m[1] & 0x03;
        io->op_lat_e7 = rd_i32(&m[2]);
        io->op_lon_e7 = rd_i32(&m[6]);
        io->has_op_position = io->op_lat_e7 != 0 || io->op_lon_e7 != 0;
        io->have |= REMOTEID_HAVE_SYSTEM;
        return true;
    case MSG_OPERATOR_ID:
        copy_text(io->operator_id, &m[2], REMOTEID_ID_LEN);
        io->have |= REMOTEID_HAVE_OPERATOR;
        return true;
    default: /* authentication, or a type from a newer version of the standard */
        return false;
    }
}

bool remoteid_message(const uint8_t *msg, size_t len, remoteid_t *io)
{
    if (!msg || !io || len < 3)
        return false;
    if ((msg[0] >> 4) != MSG_PACK)
        return len >= REMOTEID_MSG_LEN && decode_one(msg, io);

    /* Message pack: header, size of each message (always 25), how many. */
    if (msg[1] != REMOTEID_MSG_LEN || msg[2] == 0 || msg[2] > PACK_MAX_MESSAGES)
        return false;
    bool any = false;
    for (size_t i = 0; i < msg[2]; i++) {
        size_t at = 3 + i * REMOTEID_MSG_LEN;
        if (at + REMOTEID_MSG_LEN > len)
            break;                      /* cut short (we keep what arrived) */
        if ((msg[at] >> 4) != MSG_PACK) /* a pack inside a pack is not allowed */
            any |= decode_one(&msg[at], io);
    }
    return any;
}

/* Find the Remote ID payload (after UUID, app code and counter). */
static const uint8_t *find_payload(const uint8_t *ad, size_t ad_len, size_t *len_out)
{
    size_t i = 0;
    while (ad && i + 1 < ad_len) {
        size_t flen = ad[i];
        if (flen == 0 || i + flen >= ad_len)
            break;
        const uint8_t *f = &ad[i + 1]; /* type, then flen - 1 bytes */
        if (f[0] == AD_TYPE_SERVICE_DATA_16 && flen >= 5 && f[1] == RID_UUID_LO && f[2] == RID_UUID_HI &&
            f[3] == RID_APP_CODE) {
            *len_out = flen - 5; /* type, uuid x2, app code, counter */
            return &f[5];
        }
        i += flen + 1;
    }
    return NULL;
}

bool remoteid_ble_present(const uint8_t *ad, size_t ad_len)
{
    size_t n;
    return find_payload(ad, ad_len, &n) != NULL;
}

bool remoteid_from_ble(const uint8_t *ad, size_t ad_len, remoteid_t *io)
{
    size_t n = 0;
    const uint8_t *p = find_payload(ad, ad_len, &n);
    return p && remoteid_message(p, n, io);
}

/* cos(latitude) x 1024 for whole degrees 0..90, every 5 degrees; linear in
 * between. Enough for "the pilot is about 240 m from the drone". */
static int32_t cos_q10(int32_t lat_e7)
{
    static const uint16_t table[19] = {1024, 1020, 1008, 989, 962, 928, 887, 839, 784, 724,
                                       658,  587,  512,  433, 350, 265, 178, 89,  0};
    int64_t a = lat_e7 < 0 ? -(int64_t)lat_e7 : lat_e7;
    if (a >= 900000000)
        return 0;
    int32_t idx = (int32_t)(a / 50000000);
    int32_t rem = (int32_t)(a % 50000000);
    return table[idx] - (int32_t)(((int64_t)(table[idx] - table[idx + 1]) * rem) / 50000000);
}

static uint32_t isqrt64(uint64_t v)
{
    uint64_t r = 0, bit = (uint64_t)1 << 62;
    while (bit > v)
        bit >>= 2;
    while (bit) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return (uint32_t)r;
}

int32_t remoteid_distance_m(int32_t lat1_e7, int32_t lon1_e7, int32_t lat2_e7, int32_t lon2_e7)
{
    /* One degree of latitude is 111.32 km, so 1e-7 degrees is 1.1132 cm. */
    int64_t dlat = (int64_t)lat2_e7 - lat1_e7;
    int64_t dlon = (int64_t)lon2_e7 - lon1_e7;
    int64_t mid = ((int64_t)lat1_e7 + lat2_e7) / 2;
    int64_t north_cm = dlat * 11132 / 10000;
    int64_t east_cm = dlon * 11132 / 10000 * cos_q10((int32_t)mid) / 1024;
    if (north_cm > 2000000000 || north_cm < -2000000000 || east_cm > 2000000000 || east_cm < -2000000000)
        return -1; /* over 20 000 km: not a real answer */
    uint64_t sq = (uint64_t)(north_cm * north_cm) + (uint64_t)(east_cm * east_cm);
    return (int32_t)((isqrt64(sq) + 50) / 100);
}

static size_t format_degrees(int32_t e7, char *out, size_t out_sz)
{
    int64_t v = e7;
    bool neg = v < 0;
    if (neg)
        v = -v;
    v = (v + 50) / 100; /* to 5 decimal places */
    int n = snprintf(out, out_sz, "%s%d.%05d", neg ? "-" : "", (int)(v / 100000), (int)(v % 100000));
    return n < 0 ? 0 : (size_t)n;
}

void remoteid_format_position(int32_t lat_e7, int32_t lon_e7, char *out, size_t out_sz)
{
    if (!out || out_sz == 0)
        return;
    size_t at = format_degrees(lat_e7, out, out_sz);
    if (at + 2 < out_sz) {
        out[at++] = ',';
        out[at++] = ' ';
        format_degrees(lon_e7, out + at, out_sz - at);
    }
    out[out_sz - 1] = 0;
}

const char *remoteid_ua_type_name(uint8_t ua_type)
{
    static const char *const names[16] = {"Aircraft",        "Aeroplane",         "Multirotor",      "Gyroplane",
                                          "VTOL fixed wing", "Ornithopter",       "Glider",          "Kite",
                                          "Free balloon",    "Tethered balloon",  "Airship",         "Parachute",
                                          "Rocket",          "Tethered aircraft", "Ground obstacle", "Other aircraft"};
    return names[ua_type & 0x0F];
}

const char *remoteid_status_name(uint8_t status)
{
    static const char *const names[5] = {"status not sent", "on the ground", "in the air", "EMERGENCY",
                                         "system failure"};
    return status < 5 ? names[status] : names[0];
}

const char *remoteid_id_type_name(uint8_t id_type)
{
    static const char *const names[5] = {"ID", "Serial", "Registration", "UTM ID", "Session ID"};
    return id_type < 5 ? names[id_type] : names[0];
}
