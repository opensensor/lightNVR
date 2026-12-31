/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#include "utils/csv_parse.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void csv_row_free(csv_row_t *row) {
    if (!row) return;
    if (row->cells) {
        for (size_t i = 0; i < row->n_cells; i++) {
            free(row->cells[i]);
        }
        free(row->cells);
    }
    row->cells = NULL;
    row->n_cells = 0;
}

void csv_parser_init(csv_parser_t *parser, const char *input, size_t input_len) {
    parser->input = input;
    parser->input_len = input_len;
    parser->pos = 0;
    parser->line = 1;
    parser->error[0] = '\0';
}

static void parser_set_error(csv_parser_t *parser, const char *message) {
    snprintf(parser->error, sizeof(parser->error), "%s", message);
}

static bool is_space_or_tab(char c) {
    return c == ' ' || c == '\t';
}

/* Consume a record separator (\r\n, \n or \r) starting at *pos. Counts lines. */
static void consume_newline(csv_parser_t *parser) {
    const char *input = parser->input;
    if (input[parser->pos] == '\r') {
        parser->pos++;
        if (parser->pos < parser->input_len && input[parser->pos] == '\n') {
            parser->pos++;
        }
        parser->line++;
        return;
    }
    if (input[parser->pos] == '\n') {
        parser->pos++;
        parser->line++;
    }
}

/* Skip comment ('#'), blank and whitespace-only lines before a record. */
static void skip_ignorable_lines(csv_parser_t *parser) {
    const char *input = parser->input;
    for (;;) {
        if (parser->pos >= parser->input_len) return;
        char c = input[parser->pos];
        if (c == '\r' || c == '\n') {
            consume_newline(parser);
            continue;
        }
        if (is_space_or_tab(c)) {
            /* Whitespace-only line? */
            size_t i = parser->pos;
            while (i < parser->input_len && is_space_or_tab(input[i])) i++;
            if (i < parser->input_len && (input[i] == '\n' || input[i] == '\r')) {
                parser->pos = i;
                consume_newline(parser);
                continue;
            }
            return; /* whitespace followed by data: record starts here */
        }
        if (c == '#') {
            while (parser->pos < parser->input_len &&
                   input[parser->pos] != '\n' && input[parser->pos] != '\r') {
                parser->pos++;
            }
            if (parser->pos < parser->input_len) consume_newline(parser);
            continue;
        }
        return;
    }
}

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} cell_buf_t;

static bool cell_buf_init(cell_buf_t *buf) {
    buf->cap = 32;
    buf->data = malloc(buf->cap);
    if (!buf->data) return false;
    buf->len = 0;
    return true;
}

static bool cell_buf_append(cell_buf_t *buf, char c) {
    if (buf->len + 1 > CSV_MAX_CELL_LEN) return false;
    if (buf->len + 1 >= buf->cap) {
        size_t new_cap = buf->cap * 2;
        if (new_cap > CSV_MAX_CELL_LEN + 1) new_cap = CSV_MAX_CELL_LEN + 1;
        char *new_data = realloc(buf->data, new_cap);
        if (!new_data) return false;
        buf->data = new_data;
        buf->cap = new_cap;
    }
    buf->data[buf->len++] = c;
    return true;
}

static char *cell_buf_finish(cell_buf_t *buf) {
    buf->data[buf->len] = '\0';
    return buf->data;
}

/* Parse one cell starting at parser->pos.
 * On success returns malloc'd cell string and sets *end_of_record to true
 * when the cell was the last in the record (terminated by a newline or EOF). */
static int parse_cell(csv_parser_t *parser, char **out_cell, bool *end_of_record) {
    const char *input = parser->input;
    cell_buf_t buf;
    if (!cell_buf_init(&buf)) {
        parser_set_error(parser, "out of memory");
        return -1;
    }

    if (input[parser->pos] == '"') {
        /* Quoted cell: content is verbatim; "" is an escaped quote. */
        parser->pos++;
        bool closed = false;
        while (parser->pos < parser->input_len) {
            char c = input[parser->pos];
            if (c == '"') {
                if (parser->pos + 1 < parser->input_len && input[parser->pos + 1] == '"') {
                    if (!cell_buf_append(&buf, '"')) goto oom;
                    parser->pos += 2;
                    continue;
                }
                parser->pos++;
                closed = true;
                break;
            }
            if (c == '\0') {
                parser_set_error(parser, "unexpected NUL byte in quoted field");
                free(buf.data);
                return -1;
            }
            if (c == '\r') {
                /* Treat CR and CRLF inside quotes as a single \n. */
                if (!cell_buf_append(&buf, '\n')) goto oom;
                parser->pos++;
                if (parser->pos < parser->input_len && input[parser->pos] == '\n') {
                    parser->pos++;
                }
                parser->line++;
                continue;
            }
            if (c == '\n') parser->line++;
            if (!cell_buf_append(&buf, c)) goto oom;
            parser->pos++;
        }
        if (!closed) {
            parser_set_error(parser, "unterminated quoted field");
            free(buf.data);
            return -1;
        }
        /* After the closing quote only a comma, a record terminator or EOF is legal. */
        if (parser->pos < parser->input_len) {
            char c = input[parser->pos];
            if (c != ',' && c != '\n' && c != '\r') {
                parser_set_error(parser, "unexpected character after closing quote");
                free(buf.data);
                return -1;
            }
        }
    } else {
        /* Unquoted cell: runs until comma, record terminator or EOF. */
        while (parser->pos < parser->input_len) {
            char c = input[parser->pos];
            if (c == ',' || c == '\n' || c == '\r') break;
            if (c == '\0') {
                parser_set_error(parser, "unexpected NUL byte in input");
                free(buf.data);
                return -1;
            }
            if (!cell_buf_append(&buf, c)) goto oom;
            parser->pos++;
        }
        /* Trim leading/trailing spaces and tabs from unquoted cells. */
        size_t start = 0, end = buf.len;
        while (start < end && is_space_or_tab(buf.data[start])) start++;
        while (end > start && is_space_or_tab(buf.data[end - 1])) end--;
        if (start > 0) {
            memmove(buf.data, buf.data + start, end - start);
        }
        buf.len = end - start;
    }

    /* Consume the delimiter after the cell. */
    if (parser->pos < parser->input_len && input[parser->pos] == ',') {
        parser->pos++;
        *end_of_record = false;
    } else if (parser->pos < parser->input_len) {
        consume_newline(parser); /* consumes the record terminator */
        *end_of_record = true;
    } else {
        *end_of_record = true; /* EOF ends the record */
    }

    *out_cell = cell_buf_finish(&buf);
    return 0;

oom:
    parser_set_error(parser, "field too large or out of memory");
    free(buf.data);
    return -1;
}

int csv_parser_next(csv_parser_t *parser, csv_row_t *row) {
    memset(row, 0, sizeof(*row));
    skip_ignorable_lines(parser);
    if (parser->pos >= parser->input_len) return 0;

    size_t capacity = 8;
    row->cells = malloc(capacity * sizeof(char *));
    if (!row->cells) {
        parser_set_error(parser, "out of memory");
        return -1;
    }
    row->n_cells = 0;

    bool end_of_record = false;
    while (!end_of_record) {
        if (row->n_cells >= CSV_MAX_CELLS_PER_ROW) {
            parser_set_error(parser, "too many columns in record");
            csv_row_free(row);
            return -1;
        }
        char *cell = NULL;
        if (parse_cell(parser, &cell, &end_of_record) != 0) {
            csv_row_free(row);
            return -1;
        }
        if (row->n_cells == capacity) {
            capacity *= 2;
            char **new_cells = realloc(row->cells, capacity * sizeof(char *));
            if (!new_cells) {
                free(cell);
                csv_row_free(row);
                parser_set_error(parser, "out of memory");
                return -1;
            }
            row->cells = new_cells;
        }
        row->cells[row->n_cells++] = cell;
    }

    return 1;
}

/* Escape one cell for RFC 4180 output. Every cell is quoted; embedded
 * quotes are doubled. A cell whose first non-blank character is one of
 * = + - @ is prefixed with a single quote so spreadsheet applications do
 * not interpret it as a formula. */
void csv_write_cell(FILE *stream, const char *value) {
    if (!stream) return;
    fputc('"', stream);
    if (value) {
        const char *cursor = value;
        while (*cursor &&
               ((unsigned char)*cursor <= 0x20 || (unsigned char)*cursor == 0x7f)) {
            cursor++;
        }
        if (*cursor && strchr("=+-@", *cursor)) {
            /* Keep spreadsheet applications from interpreting exported cells. */
            fputc('\'', stream);
        }
    }
    for (const char *cursor = value ? value : ""; *cursor; cursor++) {
        if (*cursor == '"') fputc('"', stream);
        fputc(*cursor, stream);
    }
    fputc('"', stream);
}

/* Write one row of cells followed by '\n'. */
void csv_write_row(FILE *stream, const char *const *cells, size_t n_cells) {
    if (!stream || !cells) return;
    for (size_t i = 0; i < n_cells; i++) {
        if (i > 0) fputc(',', stream);
        csv_write_cell(stream, cells[i]);
    }
    fputc('\n', stream);
}
