#include "i9100_gps_nmea.h"

typedef struct {
    const char *ptr;
    size_t len;
} nmea_field_t;

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') {
        return (int)(c - '0');
    }
    if (c >= 'A' && c <= 'F') {
        return (int)(c - 'A') + 10;
    }
    if (c >= 'a' && c <= 'f') {
        return (int)(c - 'a') + 10;
    }
    return -1;
}

static bool parse_u32_fixed(const char *s, size_t n, uint32_t *out_val)
{
    uint32_t v = 0U;
    size_t i;

    if (n == 0U) {
        return false;
    }
    for (i = 0U; i < n; i++) {
        char c = s[i];
        if (c < '0' || c > '9') {
            return false;
        }
        v = (v * 10U) + (uint32_t)(c - '0');
    }
    *out_val = v;
    return true;
}

static bool field_eq5(const nmea_field_t *f, const char lit[5])
{
    size_t i;
    if (f->len != 5U) {
        return false;
    }
    for (i = 0U; i < 5U; i++) {
        if (f->ptr[i] != lit[i]) {
            return false;
        }
    }
    return true;
}

static size_t split_fields(const char *body, size_t body_len,
                           nmea_field_t *fields, size_t max_fields)
{
    size_t count = 0U;
    size_t start = 0U;
    size_t i;

    for (i = 0U; i <= body_len; i++) {
        if (i == body_len || body[i] == ',') {
            if (count < max_fields) {
                fields[count].ptr = body + start;
                fields[count].len = i - start;
            }
            count++;
            start = i + 1U;
        }
    }
    return count;
}

static i9100_nmea_status_t parse_utc_time(const nmea_field_t *f,
                                          uint8_t *out_h,
                                          uint8_t *out_m,
                                          uint8_t *out_s,
                                          uint16_t *out_ms,
                                          bool *out_has_time)
{
    uint32_t hh = 0U;
    uint32_t mm = 0U;
    uint32_t ss = 0U;
    uint32_t ms = 0U;

    if (f->len == 0U) {
        *out_has_time = false;
        return I9100_NMEA_OK;
    }
    if (f->len < 6U) {
        return I9100_NMEA_ERR_MALFORMED;
    }
    if (!parse_u32_fixed(f->ptr, 2U, &hh) ||
        !parse_u32_fixed(f->ptr + 2U, 2U, &mm) ||
        !parse_u32_fixed(f->ptr + 4U, 2U, &ss)) {
        return I9100_NMEA_ERR_MALFORMED;
    }
    if (hh > 23U || mm > 59U || ss > 60U) {
        return I9100_NMEA_ERR_RANGE;
    }

    if (f->len > 6U) {
        size_t i;
        uint32_t scale = 100U;
        if (f->ptr[6] != '.') {
            return I9100_NMEA_ERR_MALFORMED;
        }
        for (i = 7U; i < f->len; i++) {
            char c = f->ptr[i];
            if (c < '0' || c > '9') {
                return I9100_NMEA_ERR_MALFORMED;
            }
            if (scale > 0U) {
                ms += (uint32_t)(c - '0') * scale;
                if (scale == 100U) {
                    scale = 10U;
                } else if (scale == 10U) {
                    scale = 1U;
                } else {
                    scale = 0U;
                }
            }
        }
    }

    *out_h = (uint8_t)hh;
    *out_m = (uint8_t)mm;
    *out_s = (uint8_t)ss;
    *out_ms = (uint16_t)ms;
    *out_has_time = true;
    return I9100_NMEA_OK;
}

static i9100_nmea_status_t parse_utc_date(const nmea_field_t *f,
                                          uint8_t *out_day,
                                          uint8_t *out_mon,
                                          uint8_t *out_yr,
                                          bool *out_has_date)
{
    uint32_t dd = 0U;
    uint32_t mo = 0U;
    uint32_t yy = 0U;

    if (f->len == 0U) {
        *out_has_date = false;
        return I9100_NMEA_OK;
    }
    if (f->len != 6U) {
        return I9100_NMEA_ERR_MALFORMED;
    }
    if (!parse_u32_fixed(f->ptr, 2U, &dd) ||
        !parse_u32_fixed(f->ptr + 2U, 2U, &mo) ||
        !parse_u32_fixed(f->ptr + 4U, 2U, &yy)) {
        return I9100_NMEA_ERR_MALFORMED;
    }
    if (dd < 1U || dd > 31U || mo < 1U || mo > 12U || yy > 99U) {
        return I9100_NMEA_ERR_RANGE;
    }

    *out_day = (uint8_t)dd;
    *out_mon = (uint8_t)mo;
    *out_yr = (uint8_t)yy;
    *out_has_date = true;
    return I9100_NMEA_OK;
}

/*
 * Convert NMEA DDMM.mmmmm (deg_digits=2) or DDDMM.mmmmm (deg_digits=3)
 * into signed integer micro-degrees using zero floating-point and zero runtime division.
 *
 * min_e5 is minutes scaled by 10^5 (range 0..5999999).
 * Micro-degrees = round(min_e5 / 6) = ((min_e5 + 3) * 0x2AAAAAABULL) >> 32.
 */
static i9100_nmea_status_t parse_coord_udeg(const nmea_field_t *coord_f,
                                            const nmea_field_t *hemi_f,
                                            size_t deg_digits,
                                            char pos_hemi,
                                            char neg_hemi,
                                            int32_t max_udeg,
                                            int32_t *out_udeg,
                                            bool *out_present)
{
    uint32_t deg = 0U;
    uint32_t min_int = 0U;
    uint32_t frac_e5 = 0U;
    uint32_t min_e5;
    uint32_t min_udeg;
    uint32_t abs_udeg;
    size_t min_pos = deg_digits;
    size_t dot_pos = deg_digits + 2U;
    int32_t signed_udeg;

    if (coord_f->len == 0U && hemi_f->len == 0U) {
        *out_present = false;
        return I9100_NMEA_OK;
    }
    if (coord_f->len < dot_pos || hemi_f->len != 1U) {
        return I9100_NMEA_ERR_MALFORMED;
    }
    if (!parse_u32_fixed(coord_f->ptr, deg_digits, &deg) ||
        !parse_u32_fixed(coord_f->ptr + min_pos, 2U, &min_int)) {
        return I9100_NMEA_ERR_MALFORMED;
    }
    if (min_int >= 60U) {
        return I9100_NMEA_ERR_RANGE;
    }

    if (coord_f->len > dot_pos) {
        size_t i;
        uint32_t scale = 10000U;
        if (coord_f->ptr[dot_pos] != '.') {
            return I9100_NMEA_ERR_MALFORMED;
        }
        for (i = dot_pos + 1U; i < coord_f->len; i++) {
            char c = coord_f->ptr[i];
            if (c < '0' || c > '9') {
                return I9100_NMEA_ERR_MALFORMED;
            }
            if (scale > 0U) {
                frac_e5 += (uint32_t)(c - '0') * scale;
                if (scale == 10000U) {
                    scale = 1000U;
                } else if (scale == 1000U) {
                    scale = 100U;
                } else if (scale == 100U) {
                    scale = 10U;
                } else if (scale == 10U) {
                    scale = 1U;
                } else {
                    scale = 0U;
                }
            }
        }
    }

    min_e5 = (min_int * 100000U) + frac_e5;
    min_udeg = (uint32_t)((((uint64_t)min_e5 + 3ULL) * 0x2AAAAAABULL) >> 32U);
    abs_udeg = (deg * 1000000U) + min_udeg;
    if (abs_udeg > (uint32_t)max_udeg) {
        return I9100_NMEA_ERR_RANGE;
    }

    if (hemi_f->ptr[0] == pos_hemi) {
        signed_udeg = (int32_t)abs_udeg;
    } else if (hemi_f->ptr[0] == neg_hemi) {
        signed_udeg = -(int32_t)abs_udeg;
    } else {
        return I9100_NMEA_ERR_MALFORMED;
    }

    *out_udeg = signed_udeg;
    *out_present = true;
    return I9100_NMEA_OK;
}

i9100_nmea_status_t i9100_nmea_verify_checksum(const char *sentence,
                                               size_t len,
                                               size_t *out_star_pos)
{
    size_t trimmed_len = len;
    size_t star_pos = 0U;
    size_t i;
    uint8_t calc_xor = 0U;
    int hi;
    int lo;
    uint8_t expected;

    if (sentence == NULL || len == 0U || len > I9100_NMEA_MAX_SENTENCE_LEN) {
        return I9100_NMEA_ERR_INVAL;
    }

    while (trimmed_len > 0U &&
           (sentence[trimmed_len - 1U] == '\r' || sentence[trimmed_len - 1U] == '\n')) {
        trimmed_len--;
    }

    /* Minimum valid sentence: "$GPGGA*XX" (at least 9 bytes) */
    if (trimmed_len < 9U || sentence[0] != '$') {
        return I9100_NMEA_ERR_CHECKSUM;
    }

    star_pos = trimmed_len - 3U;
    if (sentence[star_pos] != '*') {
        return I9100_NMEA_ERR_CHECKSUM;
    }

    hi = hex_nibble(sentence[star_pos + 1U]);
    lo = hex_nibble(sentence[star_pos + 2U]);
    if (hi < 0 || lo < 0) {
        return I9100_NMEA_ERR_CHECKSUM;
    }
    expected = (uint8_t)(((uint32_t)hi << 4U) | (uint32_t)lo);

    for (i = 1U; i < star_pos; i++) {
        if (sentence[i] == '$' || sentence[i] == '*') {
            return I9100_NMEA_ERR_CHECKSUM;
        }
        calc_xor ^= (uint8_t)sentence[i];
    }

    if (calc_xor != expected) {
        return I9100_NMEA_ERR_CHECKSUM;
    }

    if (out_star_pos != NULL) {
        *out_star_pos = star_pos;
    }
    return I9100_NMEA_OK;
}

i9100_nmea_status_t i9100_nmea_parse(const char *sentence,
                                     size_t len,
                                     i9100_gps_fix_t *out_fix)
{
    size_t star_pos = 0U;
    nmea_field_t fields[16];
    size_t nfields;
    i9100_nmea_status_t st;
    bool has_lat = false;
    bool has_lon = false;

    if (sentence == NULL || out_fix == NULL) {
        return I9100_NMEA_ERR_INVAL;
    }

    out_fix->type = I9100_NMEA_TYPE_UNKNOWN;
    out_fix->valid = false;
    out_fix->has_time = false;
    out_fix->has_date = false;
    out_fix->has_position = false;
    out_fix->has_fix_info = false;
    out_fix->utc_hour = 0U;
    out_fix->utc_min = 0U;
    out_fix->utc_sec = 0U;
    out_fix->utc_ms = 0U;
    out_fix->date_day = 0U;
    out_fix->date_month = 0U;
    out_fix->date_year = 0U;
    out_fix->lat_udeg = 0;
    out_fix->lon_udeg = 0;
    out_fix->fix_quality = 0U;
    out_fix->satellites = 0U;

    st = i9100_nmea_verify_checksum(sentence, len, &star_pos);
    if (st != I9100_NMEA_OK) {
        return st;
    }

    nfields = split_fields(sentence + 1U, star_pos - 1U, fields, 16U);
    if (nfields < 1U) {
        return I9100_NMEA_ERR_MALFORMED;
    }

    if (field_eq5(&fields[0], "GPGGA")) {
        uint32_t fq = 0U;
        uint32_t sats = 0U;

        if (nfields < 8U) {
            return I9100_NMEA_ERR_MALFORMED;
        }
        out_fix->type = I9100_NMEA_TYPE_GPGGA;

        st = parse_utc_time(&fields[1],
                            &out_fix->utc_hour, &out_fix->utc_min,
                            &out_fix->utc_sec, &out_fix->utc_ms,
                            &out_fix->has_time);
        if (st != I9100_NMEA_OK) {
            return st;
        }

        st = parse_coord_udeg(&fields[2], &fields[3], 2U, 'N', 'S',
                              I9100_NMEA_MAX_LAT_UDEG,
                              &out_fix->lat_udeg, &has_lat);
        if (st != I9100_NMEA_OK) {
            return st;
        }
        st = parse_coord_udeg(&fields[4], &fields[5], 3U, 'E', 'W',
                              I9100_NMEA_MAX_LON_UDEG,
                              &out_fix->lon_udeg, &has_lon);
        if (st != I9100_NMEA_OK) {
            return st;
        }
        out_fix->has_position = has_lat && has_lon;

        if (fields[6].len > 0U) {
            if (!parse_u32_fixed(fields[6].ptr, fields[6].len, &fq) || fq > 8U) {
                return I9100_NMEA_ERR_RANGE;
            }
            out_fix->fix_quality = (uint8_t)fq;
            out_fix->has_fix_info = true;
        }
        if (fields[7].len > 0U) {
            if (!parse_u32_fixed(fields[7].ptr, fields[7].len, &sats) || sats > 99U) {
                return I9100_NMEA_ERR_RANGE;
            }
            out_fix->satellites = (uint8_t)sats;
        }

        out_fix->valid = (out_fix->fix_quality > 0U) && out_fix->has_position;
        return I9100_NMEA_OK;
    }

    if (field_eq5(&fields[0], "GPRMC")) {
        bool status_active = false;

        if (nfields < 10U) {
            return I9100_NMEA_ERR_MALFORMED;
        }
        out_fix->type = I9100_NMEA_TYPE_GPRMC;

        st = parse_utc_time(&fields[1],
                            &out_fix->utc_hour, &out_fix->utc_min,
                            &out_fix->utc_sec, &out_fix->utc_ms,
                            &out_fix->has_time);
        if (st != I9100_NMEA_OK) {
            return st;
        }

        if (fields[2].len != 1U) {
            return I9100_NMEA_ERR_MALFORMED;
        }
        if (fields[2].ptr[0] == 'A') {
            status_active = true;
        } else if (fields[2].ptr[0] == 'V') {
            status_active = false;
        } else {
            return I9100_NMEA_ERR_MALFORMED;
        }

        st = parse_coord_udeg(&fields[3], &fields[4], 2U, 'N', 'S',
                              I9100_NMEA_MAX_LAT_UDEG,
                              &out_fix->lat_udeg, &has_lat);
        if (st != I9100_NMEA_OK) {
            return st;
        }
        st = parse_coord_udeg(&fields[5], &fields[6], 3U, 'E', 'W',
                              I9100_NMEA_MAX_LON_UDEG,
                              &out_fix->lon_udeg, &has_lon);
        if (st != I9100_NMEA_OK) {
            return st;
        }
        out_fix->has_position = has_lat && has_lon;

        st = parse_utc_date(&fields[9],
                            &out_fix->date_day, &out_fix->date_month,
                            &out_fix->date_year, &out_fix->has_date);
        if (st != I9100_NMEA_OK) {
            return st;
        }

        out_fix->valid = status_active && out_fix->has_position;
        return I9100_NMEA_OK;
    }

    return I9100_NMEA_ERR_UNSUPPORTED;
}
