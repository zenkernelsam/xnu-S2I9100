#ifndef I9100_GPS_NMEA_H
#define I9100_GPS_NMEA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define I9100_NMEA_MAX_SENTENCE_LEN     128U
#define I9100_NMEA_MAX_LAT_UDEG         90000000
#define I9100_NMEA_MAX_LON_UDEG         180000000

typedef enum {
    I9100_NMEA_OK = 0,
    I9100_NMEA_ERR_INVAL = -1,
    I9100_NMEA_ERR_CHECKSUM = -2,
    I9100_NMEA_ERR_UNSUPPORTED = -3,
    I9100_NMEA_ERR_MALFORMED = -4,
    I9100_NMEA_ERR_RANGE = -5
} i9100_nmea_status_t;

typedef enum {
    I9100_NMEA_TYPE_UNKNOWN = 0,
    I9100_NMEA_TYPE_GPGGA = 1,
    I9100_NMEA_TYPE_GPRMC = 2
} i9100_nmea_type_t;

typedef struct {
    i9100_nmea_type_t type;
    bool valid;
    bool has_time;
    bool has_date;
    bool has_position;
    bool has_fix_info;

    uint8_t utc_hour;
    uint8_t utc_min;
    uint8_t utc_sec;
    uint16_t utc_ms;

    uint8_t date_day;
    uint8_t date_month;
    uint8_t date_year; /* 0..99 (20YY) */

    int32_t lat_udeg;  /* signed micro-degrees: -90000000 .. +90000000 */
    int32_t lon_udeg;  /* signed micro-degrees: -180000000 .. +180000000 */

    uint8_t fix_quality; /* GPGGA field 6 (0..8) */
    uint8_t satellites;  /* GPGGA field 7 (0..99) */
} i9100_gps_fix_t;

/* Verify leading '$', '*XX' hex checksum, and XOR integrity. */
i9100_nmea_status_t i9100_nmea_verify_checksum(const char *sentence,
                                               size_t len,
                                               size_t *out_star_pos);

/* Parse $GPGGA or $GPRMC sentence into fixed-point micro-degree fix struct. */
i9100_nmea_status_t i9100_nmea_parse(const char *sentence,
                                     size_t len,
                                     i9100_gps_fix_t *out_fix);

#ifdef __cplusplus
}
#endif

#endif /* I9100_GPS_NMEA_H */
