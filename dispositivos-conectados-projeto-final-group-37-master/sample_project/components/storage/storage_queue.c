#include "storage_queue.h"
#include "esp_rom_crc.h"
#include "esp_log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stddef.h>
#include <errno.h>
#include <time.h>

static const char *TAG = "SQUEUE";

#define QUEUE_DIR            "/sdcard/queue"
#define CURSOR_PATH          QUEUE_DIR "/cursor.dat"
#define SEGMENT_RECORDS      1000          /* ~70 KB per segment */
#define RECORD_LEN           70            /* fixed width: 24-char ISO 8601 UTC field */
#define UTC_ISO_LEN          24            /* "YYYY-MM-DDTHH:MM:SS.mmmZ" */
#define UTC_NOT_SYNCED       "0000-00-00T00:00:00.000Z"   /* before the first SNTP sync */
#define CURSOR_MAGIC         0x45435552u   /* "ECUR" */

static const char RECORD_HEADER[] = "format_version,seq,utc,uptime_ms,flags,temp_c,hum_pct\n";
#define HEADER_LEN (sizeof(RECORD_HEADER) - 1)

typedef struct {               /* one of two slots (A/B) in cursor.dat */
    uint32_t magic;
    uint32_t generation;       /* the valid slot with the highest generation wins */
    uint32_t read_segment;     /* next record to deliver */
    uint32_t read_index;
    uint32_t last_acked_seq;
    uint32_t crc32;            /* over the five fields above */
} cursor_slot_t;

static bool     s_open = false;
static uint32_t s_first_segment, s_write_segment, s_write_count;
static uint32_t s_read_segment, s_read_index, s_last_acked_seq, s_cursor_generation;

static void segment_path(uint32_t segment, char *buf, size_t len) {
    snprintf(buf, len, QUEUE_DIR "/q%06lu.csv", (unsigned long)segment);
}

/* ---------- UTC <-> ISO 8601 (RF4': human-readable date and time on the card) ---------- */

static void utc_to_iso(int64_t utc_ms, bool valid, char out[UTC_ISO_LEN + 1]) {
    if (!valid || utc_ms <= 0) {
        memcpy(out, UTC_NOT_SYNCED, UTC_ISO_LEN + 1);
        return;
    }
    time_t secs = (time_t)(utc_ms / 1000);
    struct tm tm;
    gmtime_r(&secs, &tm);
    /* unsigned modulo bounds every field, so -Werror=format-truncation is satisfied */
    snprintf(out, UTC_ISO_LEN + 1, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
             (unsigned)(tm.tm_year + 1900) % 10000u, (unsigned)(tm.tm_mon + 1) % 100u,
             (unsigned)tm.tm_mday % 100u, (unsigned)tm.tm_hour % 100u, (unsigned)tm.tm_min % 100u,
             (unsigned)tm.tm_sec % 100u, (unsigned)(utc_ms % 1000) % 1000u);
}

/* Days since 1970-01-01 for a proleptic Gregorian date (newlib has no timegm). */
static int64_t days_from_civil(int y, int m, int d) {
    y -= (m <= 2);
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const int yoe = y - (int)(era * 400);
    const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static int64_t iso_to_utc(const char *iso) {
    int y, mo, d, h, mi, s, ms;
    if (sscanf(iso, "%4d-%2d-%2dT%2d:%2d:%2d.%3dZ", &y, &mo, &d, &h, &mi, &s, &ms) != 7 || y == 0) {
        return 0;                                   /* UTC_NOT_SYNCED */
    }
    return ((days_from_civil(y, mo, d) * 86400LL) + h * 3600LL + mi * 60LL + s) * 1000LL + ms;
}

static bool format_record(const sensor_sample_t *s, char out[RECORD_LEN + 1]) {
    char temp[8], hum[7];
    if (s->flags & SAMPLE_FLAG_VALID) {
        snprintf(temp, sizeof(temp), "%+07.2f", fminf(fmaxf(s->temperature, -99.99f), 999.99f));
        snprintf(hum, sizeof(hum), "%06.2f", fminf(fmaxf(s->humidity, 0.0f), 100.0f));
    } else {
        snprintf(temp, sizeof(temp), "%7s", "nan");
        snprintf(hum, sizeof(hum), "%6s", "nan");
    }
    char utc[UTC_ISO_LEN + 1];
    utc_to_iso(s->utc_ms, (s->flags & SAMPLE_FLAG_TIME_VALID) != 0, utc);
    int n = snprintf(out, RECORD_LEN + 1, "%1u,%010lu,%s,%012lld,%03u,%s,%s\n",
                     (unsigned)s->format_version, (unsigned long)s->seq,
                     utc, (long long)s->uptime_ms, (unsigned)s->flags, temp, hum);
    return n == RECORD_LEN;
}

static bool parse_record(const char *line, sensor_sample_t *s) {
    unsigned version, flags;
    unsigned long seq;
    long long uptime;
    char utc[UTC_ISO_LEN + 1], temp[16], hum[16];
    if (sscanf(line, "%u,%lu,%24[^,],%lld,%u,%15[^,],%15[^\n]",
               &version, &seq, utc, &uptime, &flags, temp, hum) != 7) {
        return false;
    }
    *s = (sensor_sample_t){
        .uptime_ms = uptime, .utc_ms = iso_to_utc(utc), .seq = (uint32_t)seq,
        .temperature = strtof(temp, NULL), .humidity = strtof(hum, NULL),
        .format_version = (uint8_t)version, .flags = (uint8_t)flags,
    };
    return true;
}

static bool before_write_position(uint32_t segment, uint32_t index) {
    return segment < s_write_segment || (segment == s_write_segment && index < s_write_count);
}

static esp_err_t create_segment(uint32_t segment) {
    char path[48];
    segment_path(segment, path, sizeof(path));
    FILE *f = fopen(path, "w");
    if (!f) return ESP_FAIL;
    bool ok = fputs(RECORD_HEADER, f) >= 0 && fflush(f) == 0 && fsync(fileno(f)) == 0;
    return (fclose(f) == 0 && ok) ? ESP_OK : ESP_FAIL;
}

/* ---------- cursor (two slots: a power cut while writing one leaves the other intact) ---------- */

static uint32_t slot_crc(const cursor_slot_t *slot) {
    return esp_rom_crc32_le(0, (const uint8_t *)slot, offsetof(cursor_slot_t, crc32));
}

static bool cursor_load(void) {
    FILE *f = fopen(CURSOR_PATH, "rb");
    if (!f) return false;
    cursor_slot_t slots[2] = {0};
    size_t got = fread(slots, sizeof(cursor_slot_t), 2, f);
    fclose(f);

    const cursor_slot_t *best = NULL;
    for (size_t i = 0; i < got; i++) {
        if (slots[i].magic == CURSOR_MAGIC && slots[i].crc32 == slot_crc(&slots[i]) &&
            (best == NULL || slots[i].generation > best->generation)) {
            best = &slots[i];
        }
    }
    if (!best) return false;
    s_cursor_generation = best->generation;
    s_read_segment = best->read_segment;
    s_read_index = best->read_index;
    s_last_acked_seq = best->last_acked_seq;
    return true;
}

static esp_err_t cursor_save(void) {
    cursor_slot_t slot = {
        .magic = CURSOR_MAGIC, .generation = s_cursor_generation + 1,
        .read_segment = s_read_segment, .read_index = s_read_index,
        .last_acked_seq = s_last_acked_seq,
    };
    slot.crc32 = slot_crc(&slot);

    FILE *f = fopen(CURSOR_PATH, "r+b");
    if (!f) {                                       /* first time: create both slots empty */
        f = fopen(CURSOR_PATH, "w+b");
        cursor_slot_t empty[2] = {0};
        if (!f || fwrite(empty, sizeof(empty), 1, f) != 1) { if (f) fclose(f); return ESP_FAIL; }
    }
    long offset = (long)(slot.generation % 2) * (long)sizeof(cursor_slot_t);
    bool ok = fseek(f, offset, SEEK_SET) == 0 && fwrite(&slot, sizeof(slot), 1, f) == 1 &&
              fflush(f) == 0 && fsync(fileno(f)) == 0;
    ok = (fclose(f) == 0) && ok;
    if (ok) s_cursor_generation = slot.generation;
    return ok ? ESP_OK : ESP_FAIL;
}

/* ---------- public (component-private) API ---------- */

esp_err_t squeue_open(void) {
    s_open = false;
    if (mkdir(QUEUE_DIR, 0775) != 0 && errno != EEXIST) return ESP_FAIL;

    /* Find the oldest and newest segment */
    uint32_t min_seg = UINT32_MAX, max_seg = 0;
    DIR *dir = opendir(QUEUE_DIR);
    if (!dir) return ESP_FAIL;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        unsigned long n;
        if ((entry->d_name[0] == 'q' || entry->d_name[0] == 'Q') && sscanf(entry->d_name + 1, "%6lu", &n) == 1) {
            if (n < min_seg) min_seg = (uint32_t)n;
            if (n > max_seg) max_seg = (uint32_t)n;
        }
    }
    closedir(dir);

    if (max_seg == 0) {                              /* empty card */
        min_seg = max_seg = 1;
        if (create_segment(1) != ESP_OK) return ESP_FAIL;
    }
    s_first_segment = min_seg;
    s_write_segment = max_seg;

    /* Count records in the newest segment; cut a record left half-written by a power cut */
    char path[48];
    segment_path(s_write_segment, path, sizeof(path));
    struct stat st;
    if (stat(path, &st) != 0 || (size_t)st.st_size < HEADER_LEN) {
        if (create_segment(s_write_segment) != ESP_OK) return ESP_FAIL;
        s_write_count = 0;
    } else {
        size_t body = (size_t)st.st_size - HEADER_LEN;
        s_write_count = body / RECORD_LEN;
        if (body % RECORD_LEN != 0) {
            ESP_LOGW(TAG, "Truncating partial record in %s", path);
            truncate(path, (off_t)(HEADER_LEN + (size_t)s_write_count * RECORD_LEN));
        }
    }

    /* Delivery cursor */
    if (!cursor_load()) {
        s_cursor_generation = 0;
        s_read_segment = s_first_segment;
        s_read_index = 0;
        s_last_acked_seq = 0;
    }
    if (s_read_segment < s_first_segment) { s_read_segment = s_first_segment; s_read_index = 0; }
    if (!before_write_position(s_read_segment, s_read_index)) {
        s_read_segment = s_write_segment;            /* never ahead of the writer */
        s_read_index = s_write_count;
    }
    s_open = true;
    ESP_LOGI(TAG, "Queue open: segments %lu..%lu, %lu pending", (unsigned long)s_first_segment,
             (unsigned long)s_write_segment, (unsigned long)squeue_pending());
    return ESP_OK;
}

void squeue_close(void) { s_open = false; }

esp_err_t squeue_append(const sensor_sample_t *sample) {
    if (!s_open) return ESP_ERR_INVALID_STATE;
    char record[RECORD_LEN + 1];
    if (!format_record(sample, record)) return ESP_ERR_INVALID_SIZE;

    if (s_write_count >= SEGMENT_RECORDS) {          /* rotate */
        if (create_segment(s_write_segment + 1) != ESP_OK) return ESP_FAIL;
        s_write_segment++;
        s_write_count = 0;
    }
    char path[48];
    segment_path(s_write_segment, path, sizeof(path));
    FILE *f = fopen(path, "a");
    if (!f) return ESP_FAIL;
    /* fsync: once append returns, the record survives a power cut (RF4') */
    bool ok = fputs(record, f) >= 0 && fflush(f) == 0 && fsync(fileno(f)) == 0;
    ok = (fclose(f) == 0) && ok;
    if (!ok) return ESP_FAIL;
    s_write_count++;
    return ESP_OK;
}

esp_err_t squeue_peek(sensor_sample_t *out, size_t max, size_t *count) {
    *count = 0;
    if (!s_open) return ESP_ERR_INVALID_STATE;

    uint32_t segment = s_read_segment, index = s_read_index, open_segment = 0;
    FILE *f = NULL;
    char line[RECORD_LEN + 1];
    esp_err_t result = ESP_OK;

    while (*count < max && before_write_position(segment, index)) {
        if (index >= SEGMENT_RECORDS) { segment++; index = 0; continue; }
        if (f == NULL || open_segment != segment) {
            if (f) fclose(f);
            char path[48];
            segment_path(segment, path, sizeof(path));
            f = fopen(path, "rb");
            if (!f) { result = ESP_FAIL; break; }
            open_segment = segment;
        }
        if (fseek(f, (long)(HEADER_LEN + (size_t)index * RECORD_LEN), SEEK_SET) != 0 ||
            fread(line, 1, RECORD_LEN, f) != RECORD_LEN) { result = ESP_FAIL; break; }
        line[RECORD_LEN] = '\0';
        if (!parse_record(line, &out[*count])) { result = ESP_ERR_INVALID_RESPONSE; break; }
        (*count)++;
        index++;
    }
    if (f) fclose(f);
    return result;
}

esp_err_t squeue_ack_up_to(uint32_t seq, size_t *acked) {
    *acked = 0;
    if (!s_open) return ESP_ERR_INVALID_STATE;

    sensor_sample_t batch[8];
    for (;;) {
        size_t n = 0;
        esp_err_t err = squeue_peek(batch, 8, &n);
        if (err != ESP_OK) return err;
        size_t i = 0;
        for (; i < n && batch[i].seq <= seq; i++) {       /* delivery is in order */
            s_last_acked_seq = batch[i].seq;
            if (++s_read_index >= SEGMENT_RECORDS && s_read_segment < s_write_segment) {
                s_read_segment++;
                s_read_index = 0;
            }
            (*acked)++;
        }
        if (n == 0 || i < n) break;
    }
    return (*acked > 0) ? cursor_save() : ESP_OK;
}

esp_err_t squeue_delete_acked_segments(size_t *deleted) {
    *deleted = 0;
    if (!s_open) return ESP_ERR_INVALID_STATE;
    while (s_first_segment < s_read_segment) {           /* never a segment with pending records */
        char path[48];
        segment_path(s_first_segment, path, sizeof(path));
        unlink(path);
        s_first_segment++;
        (*deleted)++;
    }
    return ESP_OK;
}

uint32_t squeue_pending(void) {
    if (!s_open) return 0;
    return (s_write_segment - s_read_segment) * SEGMENT_RECORDS + s_write_count - s_read_index;
}