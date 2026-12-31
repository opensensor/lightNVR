/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/**
 * @file csv_parse.h
 * @brief Minimal RFC 4180 CSV parser used by the camera CSV import.
 *
 * The parser walks the caller's buffer in place and never copies the whole
 * input. Each call to csv_parser_next() decodes exactly one record; quoted
 * fields may span multiple physical lines. Unquoted cells are trimmed of
 * leading/trailing ASCII spaces and tabs; quoted cells are preserved
 * verbatim. Lines starting with '#' are treated as comments and skipped, as
 * are blank lines and whitespace-only lines.
 */

#ifndef UTILS_CSV_PARSE_H
#define UTILS_CSV_PARSE_H

#include <stddef.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CSV_MAX_CELLS_PER_ROW 256
#define CSV_MAX_CELL_LEN (1024 * 1024)

typedef struct {
    char **cells;             /* heap-allocated array of heap-allocated cells */
    size_t n_cells;
} csv_row_t;

void csv_row_free(csv_row_t *row);

typedef struct {
    const char *input;        /* borrowed buffer owned by the caller */
    size_t input_len;
    size_t pos;               /* current byte offset into input */
    size_t line;              /* 1-based physical line number of the current record */
    char error[256];          /* set when csv_parser_next() returns -1 */
} csv_parser_t;

void csv_parser_init(csv_parser_t *parser, const char *input, size_t input_len);

/**
 * Decode the next record.
 *
 * @return 1 if a record was read, 0 on end of input, -1 on parse error
 *         (details in parser->error, line number in parser->line).
 * On success the row owns its cells and must be released with csv_row_free().
 */
int csv_parser_next(csv_parser_t *parser, csv_row_t *row);

/**
 * Write one cell to stream with RFC 4180 quoting (always quoted, embedded
 * quotes doubled). A cell whose first non-blank character is one of
 * = + - @ is prefixed with a single quote so spreadsheet applications do
 * not interpret it as a formula.
 */
void csv_write_cell(FILE *stream, const char *value);

/**
 * Write one row of cells (comma-separated, newline-terminated) using
 * csv_write_cell() for each cell.
 */
void csv_write_row(FILE *stream, const char *const *cells, size_t n_cells);

#ifdef __cplusplus
}
#endif

#endif /* UTILS_CSV_PARSE_H */
