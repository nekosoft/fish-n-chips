#pragma once

/* Drone Remote ID decoder (ASTM F3411 / EN 4709-002, "Open Drone ID").
 *
 * Drones above 250 g must broadcast who and where they are. Over Bluetooth
 * that is a service-data field for UUID 0xFFFA: an application code (0x0D),
 * a counter, then one 25-byte message. Bluetooth 4 adverts carry one
 * message each, so a drone cycles through them; Bluetooth 5 long-range
 * adverts carry a "message pack" of several. Either way the picture of one
 * drone builds up over a few adverts, which is why every function here
 * merges into a remoteid_t rather than returning a fresh one.
 *
 * Pure: no ESP-IDF, no allocation, no globals. Host-tested in
 * tests/host/test_remoteid.c. Authentication messages are skipped: the
 * signature can't be checked without the manufacturer's keys.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define REMOTEID_MSG_LEN 25
#define REMOTEID_ID_LEN  20
#define REMOTEID_UNKNOWN INT16_MIN /* an altitude, height, speed or heading that was not sent */

/* remoteid_t.have */
#define REMOTEID_HAVE_ID       0x01 /* id, id_type, ua_type */
#define REMOTEID_HAVE_LOCATION 0x02 /* the drone: status, position, height, speed */
#define REMOTEID_HAVE_SYSTEM   0x04 /* the operator's position */
#define REMOTEID_HAVE_OPERATOR 0x08 /* operator_id */
#define REMOTEID_HAVE_SELF     0x10 /* description */

typedef struct {
    uint8_t have; /* REMOTEID_HAVE_* */

    /* Basic ID */
    uint8_t id_type;              /* 1 serial number, 2 registration, 3 UTM id, 4 session id */
    uint8_t ua_type;              /* 2 = helicopter or multirotor; see remoteid_ua_type_name() */
    char id[REMOTEID_ID_LEN + 1]; /* printable ASCII, NUL-terminated */

    /* Location */
    uint8_t status;    /* 0 undeclared, 1 on the ground, 2 airborne, 3 emergency, 4 system failure */
    bool has_position; /* false if the drone sent 0, 0 (no fix) */
    int32_t lat_e7;    /* degrees x 10^7 */
    int32_t lon_e7;
    int16_t alt_m;            /* above the WGS84 ellipsoid, or REMOTEID_UNKNOWN */
    int16_t height_m;         /* above takeoff or ground, or REMOTEID_UNKNOWN */
    bool height_above_ground; /* else above the takeoff point */
    int16_t speed_dms;        /* horizontal, in 0.1 m/s, or REMOTEID_UNKNOWN */
    int16_t heading_deg;      /* 0..359 from true north, or REMOTEID_UNKNOWN */

    /* System */
    uint8_t op_location_type; /* 0 takeoff point, 1 live position, 2 fixed position */
    bool has_op_position;
    int32_t op_lat_e7;
    int32_t op_lon_e7;

    /* Operator ID, Self ID */
    char operator_id[REMOTEID_ID_LEN + 1];
    char description[24];
} remoteid_t;

/* Decode one message, or a message pack, into `io`. Returns true if it
 * added anything. Unknown message types and short buffers return false. */
bool remoteid_message(const uint8_t *msg, size_t len, remoteid_t *io);

/* Look through a Bluetooth advert's fields for Remote ID service data and
 * decode it into `io`. Returns true if it added anything. */
bool remoteid_from_ble(const uint8_t *ad, size_t ad_len, remoteid_t *io);

/* Does this advert carry Remote ID at all? Cheap; for the scan callback. */
bool remoteid_ble_present(const uint8_t *ad, size_t ad_len);

/* Distance in metres between two positions (flat-earth approximation,
 * good to well under 1% at the ranges a drone flies from its pilot).
 * Returns -1 if it would not fit. */
int32_t remoteid_distance_m(int32_t lat1_e7, int32_t lon1_e7, int32_t lat2_e7, int32_t lon2_e7);

/* "51.50740, -0.12780": 5 decimal places, about 1 m. */
void remoteid_format_position(int32_t lat_e7, int32_t lon_e7, char *out, size_t out_sz);

const char *remoteid_ua_type_name(uint8_t ua_type);
const char *remoteid_status_name(uint8_t status);
const char *remoteid_id_type_name(uint8_t id_type);
