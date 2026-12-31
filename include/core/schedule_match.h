/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#ifndef LIGHTNVR_SCHEDULE_MATCH_H
#define LIGHTNVR_SCHEDULE_MATCH_H

#include <stdbool.h>
#include <stdint.h>

/*
 * Shared implementation of the "schedule" JSON document used by event
 * routes and authorization grants:
 *
 *   {"version":1,"timezone":"<IANA name>",
 *    "windows":[{"days":[0-6],"start":"HH:MM","end":"HH:MM"}]}
 *
 * days uses 0 = Sunday .. 6 = Saturday. Overnight windows (start >= end)
 * wrap past midnight. An empty windows array matches every epoch. The parsed
 * form holds no references to the input JSON; call schedule_match_clear() to
 * release the owned timezone transition table.
 */

#define SCHEDULE_MAX_WINDOWS 64
#define SCHEDULE_TZ_MAX_FILE_BYTES (1024U * 1024U)
#define SCHEDULE_TZ_MAX_TRANSITIONS 4096
#define SCHEDULE_TZ_MAX_TYPES 256

typedef struct {
    unsigned char days; /* bit N set => active on weekday N (0 == Sunday) */
    int start_minute;   /* minutes since local midnight, inclusive */
    int end_minute;     /* minutes since local midnight, exclusive */
} schedule_window_t;

typedef struct {
    int64_t *transitions;
    unsigned char *transition_types;
    int transition_count;
    int32_t offsets[SCHEDULE_TZ_MAX_TYPES];
    unsigned char is_dst[SCHEDULE_TZ_MAX_TYPES];
    int type_count;
    int default_type;
    bool utc;
} schedule_timezone_t;

typedef struct {
    schedule_window_t windows[SCHEDULE_MAX_WINDOWS];
    int window_count;
    schedule_timezone_t timezone;
} schedule_match_t;

/*
 * Parse and validate a schedule document. On success returns 0 and *out
 * owns a timezone transition table (if any); call schedule_match_clear().
 * On failure returns -1, *out is zeroed, and an error is logged. log_label
 * is included in the log message when non-NULL (e.g. the owning route or
 * grant UUID).
 */
int schedule_match_compile(const char *json, schedule_match_t *out,
                           const char *log_label);
void schedule_match_clear(schedule_match_t *schedule);

/* True when the epoch falls inside at least one window (or there are no
 * windows). A zeroed/never-compiled schedule matches everything. */
bool schedule_match_epoch(const schedule_match_t *schedule, int64_t epoch);

/*
 * Parse a strict ISO-8601 UTC timestamp of the form YYYY-MM-DDTHH:MM:SSZ
 * (exactly 20 chars) into seconds since the Unix epoch. Returns 0 on success,
 * -1 when the input is not in that exact shape or out of range.
 */
int schedule_parse_iso8601_utc(const char *value, int64_t *epoch_out);

#endif /* LIGHTNVR_SCHEDULE_MATCH_H */
