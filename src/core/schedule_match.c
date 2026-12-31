/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#define _POSIX_C_SOURCE 200809L

#include "core/schedule_match.h"

#include <cjson/cJSON.h>
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "core/logger.h"

static uint32_t read_be32(const unsigned char *input) {
    return ((uint32_t)input[0] << 24) | ((uint32_t)input[1] << 16) |
           ((uint32_t)input[2] << 8) | (uint32_t)input[3];
}

static int32_t read_be32_signed(const unsigned char *input) {
    uint32_t value = read_be32(input);
    if (value <= INT32_MAX) return (int32_t)value;
    uint32_t magnitude = (~value) + 1U;
    if (magnitude == 0x80000000U) return INT32_MIN;
    return -(int32_t)magnitude;
}

static int64_t read_be64_signed(const unsigned char *input) {
    uint64_t value = 0;
    for (int index = 0; index < 8; index++) {
        value = (value << 8) | input[index];
    }
    if (value <= INT64_MAX) return (int64_t)value;
    uint64_t magnitude = (~value) + 1U;
    if (magnitude == (UINT64_C(1) << 63)) return INT64_MIN;
    return -(int64_t)magnitude;
}

typedef struct {
    int ttisgmt_count;
    int ttisstd_count;
    int leap_count;
    int time_count;
    int type_count;
    int character_count;
} tzif_counts_t;

static bool parse_tzif_header(const unsigned char *bytes, size_t size,
                              size_t offset, tzif_counts_t *counts,
                              char *version) {
    if (!bytes || !counts || offset > size || size - offset < 44 ||
        memcmp(bytes + offset, "TZif", 4) != 0) {
        return false;
    }
    if (version) *version = (char)bytes[offset + 4];
    uint32_t raw[6];
    for (int index = 0; index < 6; index++) {
        raw[index] = read_be32(bytes + offset + 20 + (size_t)index * 4);
        if (raw[index] > INT_MAX) return false;
    }
    counts->ttisgmt_count = (int)raw[0];
    counts->ttisstd_count = (int)raw[1];
    counts->leap_count = (int)raw[2];
    counts->time_count = (int)raw[3];
    counts->type_count = (int)raw[4];
    counts->character_count = (int)raw[5];
    return counts->time_count >= 0 &&
           counts->time_count <= SCHEDULE_TZ_MAX_TRANSITIONS &&
           counts->type_count >= 1 &&
           counts->type_count <= SCHEDULE_TZ_MAX_TYPES &&
           counts->character_count >= 0;
}

static bool add_size(size_t *total, size_t count, size_t width) {
    if (!total || (count > 0 && width > (SIZE_MAX - *total) / count)) {
        return false;
    }
    *total += count * width;
    return true;
}

static bool tzif_block_size(const tzif_counts_t *counts, size_t time_width,
                            size_t *size) {
    size_t result = 0;
    bool valid = add_size(&result, (size_t)counts->time_count, time_width) &&
        add_size(&result, (size_t)counts->time_count, 1) &&
        add_size(&result, (size_t)counts->type_count, 6) &&
        add_size(&result, (size_t)counts->character_count, 1) &&
        add_size(&result, (size_t)counts->leap_count, time_width + 4) &&
        add_size(&result, (size_t)counts->ttisstd_count, 1) &&
        add_size(&result, (size_t)counts->ttisgmt_count, 1);
    if (valid) *size = result;
    return valid;
}

static void timezone_clear(schedule_timezone_t *timezone) {
    if (!timezone) return;
    free(timezone->transitions);
    free(timezone->transition_types);
    memset(timezone, 0, sizeof(*timezone));
}

static bool timezone_name_is_safe(const char *name) {
    if (!name || name[0] == '\0' || name[0] == '/') return false;

    const char *component = name;
    const char *p = name;
    while (1) {
        if (*p == '/' || *p == '\0') {
            size_t len = (size_t)(p - component);
            if (len == 0) return false; /* empty component ("//" or trailing "/") */
            if ((len == 1 && component[0] == '.') ||
                (len == 2 && component[0] == '.' && component[1] == '.')) {
                return false;
            }
            if (*p == '\0') break;
            component = p + 1;
        } else if (!(isalnum((unsigned char)*p) || *p == '_' || *p == '-' ||
                     *p == '+' || *p == '.' || *p == '/')) {
            return false;
        }
        p++;
    }

    return true;
}

static bool timezone_load_tzif(const char *name,
                               schedule_timezone_t *timezone) {
    if (!name || !timezone) return false;
    if (!timezone_name_is_safe(name)) return false;
    memset(timezone, 0, sizeof(*timezone));
    if (strcmp(name, "UTC") == 0 || strcmp(name, "Etc/UTC") == 0 ||
        strcmp(name, "GMT") == 0) {
        timezone->utc = true;
        timezone->type_count = 1;
        return true;
    }

    char path[256];
    int path_length = snprintf(path, sizeof(path), "/usr/share/zoneinfo/%s",
                               name);
    if (path_length < 0 || (size_t)path_length >= sizeof(path)) return false;
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return false;
    }
    long file_length = ftell(file);
    if (file_length < 44 || (unsigned long)file_length >
            SCHEDULE_TZ_MAX_FILE_BYTES ||
        fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return false;
    }
    size_t size = (size_t)file_length;
    unsigned char *bytes = malloc(size);
    if (!bytes || fread(bytes, 1, size, file) != size) {
        free(bytes);
        fclose(file);
        return false;
    }
    fclose(file);

    tzif_counts_t counts;
    char version = '\0';
    size_t header_offset = 0;
    size_t time_width = 4;
    if (!parse_tzif_header(bytes, size, 0, &counts, &version)) {
        free(bytes);
        return false;
    }
    if (version == '2' || version == '3' || version == '4') {
        size_t first_block = 0;
        if (!tzif_block_size(&counts, 4, &first_block) ||
            first_block > size - 44) {
            free(bytes);
            return false;
        }
        header_offset = 44 + first_block;
        if (!parse_tzif_header(bytes, size, header_offset, &counts, NULL)) {
            free(bytes);
            return false;
        }
        time_width = 8;
    }

    size_t block_size = 0;
    size_t data_offset = header_offset + 44;
    if (!tzif_block_size(&counts, time_width, &block_size) ||
        data_offset > size || block_size > size - data_offset) {
        free(bytes);
        return false;
    }
    if (counts.time_count < 0) {
        free(bytes);
        return false;
    }
    /* Bound the local size_t actually passed to calloc(). parse_tzif_header()
     * enforces the same limit on the struct field, but static analysis does
     * not carry a bound on a struct member through to the allocation size. */
    size_t transition_count = (size_t)counts.time_count;
    if (transition_count > (size_t)SCHEDULE_TZ_MAX_TRANSITIONS) {
        free(bytes);
        return false;
    }
    if (transition_count > 0) {
        timezone->transitions = calloc(transition_count,
                                       sizeof(*timezone->transitions));
        timezone->transition_types = calloc(
            transition_count, sizeof(*timezone->transition_types));
        if (!timezone->transitions || !timezone->transition_types) {
            free(bytes);
            timezone_clear(timezone);
            return false;
        }
    }
    const unsigned char *transition_data = bytes + data_offset;
    const unsigned char *type_indices = transition_data +
        (size_t)counts.time_count * time_width;
    const unsigned char *type_data = type_indices + counts.time_count;
    for (int index = 0; index < counts.time_count; index++) {
        timezone->transitions[index] = time_width == 8
            ? read_be64_signed(transition_data + (size_t)index * 8)
            : read_be32_signed(transition_data + (size_t)index * 4);
        timezone->transition_types[index] = type_indices[index];
        if (type_indices[index] >= counts.type_count) {
            free(bytes);
            timezone_clear(timezone);
            return false;
        }
    }
    timezone->type_count = counts.type_count;
    timezone->transition_count = counts.time_count;
    timezone->default_type = 0;
    bool default_found = false;
    for (int index = 0; index < counts.type_count; index++) {
        timezone->offsets[index] =
            read_be32_signed(type_data + (size_t)index * 6);
        timezone->is_dst[index] = type_data[(size_t)index * 6 + 4];
        if (!default_found && timezone->is_dst[index] == 0) {
            timezone->default_type = index;
            default_found = true;
        }
    }
    free(bytes);
    return true;
}

static int32_t timezone_offset_at(const schedule_timezone_t *timezone,
                                  int64_t epoch) {
    if (!timezone || timezone->utc || timezone->transition_count == 0) {
        return timezone && timezone->type_count > 0
            ? timezone->offsets[timezone->default_type] : 0;
    }
    int low = 0;
    int high = timezone->transition_count;
    while (low < high) {
        int middle = low + (high - low) / 2;
        if (timezone->transitions[middle] <= epoch) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    int type = low == 0 ? timezone->default_type
                        : timezone->transition_types[low - 1];
    return timezone->offsets[type];
}

static int clock_minute(const char *value) {
    if (!value || strlen(value) != 5 || value[2] != ':') return -1;
    for (int index = 0; index < 5; index++) {
        if (index != 2 && !isdigit((unsigned char)value[index])) return -1;
    }
    int hour = (value[0] - '0') * 10 + value[1] - '0';
    int minute = (value[3] - '0') * 10 + value[4] - '0';
    if (hour > 23 || minute > 59) return -1;
    return hour * 60 + minute;
}

int schedule_match_compile(const char *json, schedule_match_t *out,
                           const char *log_label) {
    if (!out) return -1;
    memset(out, 0, sizeof(*out));
    cJSON *root = cJSON_Parse(json);
    const cJSON *timezone =
        cJSON_GetObjectItemCaseSensitive(root, "timezone");
    const cJSON *windows = cJSON_GetObjectItemCaseSensitive(root, "windows");
    int count = cJSON_IsArray(windows) ? cJSON_GetArraySize(windows) : -1;
    if (!cJSON_IsObject(root) || !cJSON_IsString(timezone) || count < 0 ||
        count > SCHEDULE_MAX_WINDOWS) {
        cJSON_Delete(root);
        return -1;
    }
    out->window_count = count;
    for (int index = 0; index < count; index++) {
        const cJSON *window = cJSON_GetArrayItem(windows, index);
        const cJSON *days = cJSON_GetObjectItemCaseSensitive(window, "days");
        const cJSON *start = cJSON_GetObjectItemCaseSensitive(window, "start");
        const cJSON *end = cJSON_GetObjectItemCaseSensitive(window, "end");
        int day_count = cJSON_IsArray(days) ? cJSON_GetArraySize(days) : -1;
        if (!cJSON_IsString(start) || !cJSON_IsString(end) || day_count < 1) {
            cJSON_Delete(root);
            memset(out, 0, sizeof(*out));
            return -1;
        }
        schedule_window_t *destination = &out->windows[index];
        destination->start_minute = clock_minute(start->valuestring);
        destination->end_minute = clock_minute(end->valuestring);
        /* The caller (route or grant validation) checks bounds ahead of
         * time, but the compiler reads persisted rows: refuse rather than
         * schedule on a garbage minute if a row was edited outside the API. */
        if (destination->start_minute < 0 || destination->end_minute < 0 ||
            destination->start_minute == destination->end_minute) {
            cJSON_Delete(root);
            memset(out, 0, sizeof(*out));
            return -1;
        }
        for (int day_index = 0; day_index < day_count; day_index++) {
            const cJSON *day = cJSON_GetArrayItem(days, day_index);
            if (!cJSON_IsNumber(day) || day->valueint < 0 ||
                day->valueint > 6) {
                cJSON_Delete(root);
                memset(out, 0, sizeof(*out));
                return -1;
            }
            destination->days |= (unsigned char)(1U << day->valueint);
        }
    }
    bool valid = count == 0 ||
        timezone_load_tzif(timezone->valuestring, &out->timezone);
    if (!valid) {
        if (log_label) {
            log_error("Schedule %s uses unavailable timezone %s",
                      log_label, timezone->valuestring);
        } else {
            log_error("Schedule uses unavailable timezone %s",
                      timezone->valuestring);
        }
        cJSON_Delete(root);
        schedule_match_clear(out);
        return -1;
    }
    cJSON_Delete(root);
    return 0;
}

void schedule_match_clear(schedule_match_t *schedule) {
    if (!schedule) return;
    timezone_clear(&schedule->timezone);
    memset(schedule, 0, sizeof(*schedule));
}

bool schedule_match_epoch(const schedule_match_t *schedule, int64_t epoch) {
    if (!schedule) return false;
    if (schedule->window_count == 0) return true;
    int32_t offset = timezone_offset_at(&schedule->timezone, epoch);
    if ((offset > 0 && epoch > INT64_MAX - offset) ||
        (offset < 0 && epoch < INT64_MIN - offset)) {
        return false;
    }
    time_t local_epoch = (time_t)(epoch + offset);
    if ((int64_t)local_epoch != epoch + offset) return false;
    struct tm local;
    if (!gmtime_r(&local_epoch, &local)) return false;
    int minute = local.tm_hour * 60 + local.tm_min;
    unsigned char today = (unsigned char)(1U << local.tm_wday);
    int previous_day = (local.tm_wday + 6) % 7;
    unsigned char previous = (unsigned char)(1U << previous_day);
    for (int index = 0; index < schedule->window_count; index++) {
        const schedule_window_t *window = &schedule->windows[index];
        if (window->start_minute < window->end_minute) {
            if ((window->days & today) && minute >= window->start_minute &&
                minute < window->end_minute) {
                return true;
            }
        } else if (((window->days & today) &&
                    minute >= window->start_minute) ||
                   ((window->days & previous) &&
                    minute < window->end_minute)) {
            return true;
        }
    }
    return false;
}

/* Days from 1970-01-01 (Thursday). Hinnant's days_from_civil. */
static int64_t days_from_civil(int64_t year, unsigned month, unsigned day) {
    year -= (month <= 2) ? 1 : 0;
    int64_t era = (year >= 0 ? year : year - 399) / 400;
    unsigned yoe = (unsigned)(year - era * 400);
    unsigned mp = month > 2 ? month - 3 : month + 9;
    unsigned doy = (153 * mp + 2) / 5 + day - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

static bool is_leap_year(int64_t year) {
    return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
}

static const unsigned month_days[12] = {
    31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
};

int schedule_parse_iso8601_utc(const char *value, int64_t *epoch_out) {
    if (!value || !epoch_out) return -1;
    if (strlen(value) != 20) return -1;
    if (value[4] != '-' || value[7] != '-' || value[10] != 'T' ||
        value[13] != ':' || value[16] != ':' || value[19] != 'Z') {
        return -1;
    }
    /* Verify the digit positions of YYYY-MM-DDTHH:MM:SSZ */
    const int digit_positions[14] = {0, 1, 2, 3, 5, 6, 8, 9, 11, 12, 14, 15,
                                     17, 18};
    for (int i = 0; i < 14; i++) {
        if (!isdigit((unsigned char)value[digit_positions[i]])) return -1;
    }
    int year = (value[0] - '0') * 1000 + (value[1] - '0') * 100 +
               (value[2] - '0') * 10 + (value[3] - '0');
    int month = (value[5] - '0') * 10 + (value[6] - '0');
    int day = (value[8] - '0') * 10 + (value[9] - '0');
    int hour = (value[11] - '0') * 10 + (value[12] - '0');
    int minute = (value[14] - '0') * 10 + (value[15] - '0');
    int second = (value[17] - '0') * 10 + (value[18] - '0');
    if (month < 1 || month > 12) return -1;
    unsigned max_day = month_days[month - 1];
    if (month == 2 && is_leap_year(year)) max_day = 29;
    if (day < 1 || (unsigned)day > max_day) return -1;
    if (hour > 23 || minute > 59 || second > 59) return -1;
    int64_t days = days_from_civil(year, (unsigned)month, (unsigned)day);
    *epoch_out = days * 86400LL + (int64_t)hour * 3600 +
                 (int64_t)minute * 60 + second;
    return 0;
}
