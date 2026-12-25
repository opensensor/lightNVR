/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2025-2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/**
 * @file api_handlers_health.h
 * @brief Health check API handlers for the web server
 */

#ifndef API_HANDLERS_HEALTH_H
#define API_HANDLERS_HEALTH_H

#include <stdbool.h>
#include <pthread.h>
#include "web/request_response.h"

/**
 * @brief Initialize health check system
 */
void init_health_check_system(void);

/**
 * @brief Cleanup health check system during shutdown
 */
void cleanup_health_check_system(void);

/**
 * @brief Update health check metrics for a request
 *
 * @param request_succeeded true if the request was successful, false otherwise
 */
void update_health_metrics(bool request_succeeded);

/**
 * @brief Check if the web server is healthy
 *
 * @return true if healthy, false otherwise
 */
bool is_web_server_healthy(void);

/**
 * @brief Get the number of consecutive failed health checks
 *
 * @return int Number of consecutive failed health checks
 */
int get_failed_health_checks(void);

/**
 * @brief Reset health check metrics
 */
void reset_health_metrics(void);

/**
 * @brief Return LightNVR process uptime in seconds.
 *
 * Measures elapsed time from health initialization using CLOCK_MONOTONIC.
 * Returns zero if the startup timestamp or current time is unavailable.
 */
double get_process_uptime_seconds(void);

/**
 * @brief Check if the server needs to be restarted
 *
 * @return true if server needs restart, false otherwise
 */
bool check_server_restart_needed(void);

/**
 * @brief Mark the server as needing restart
 */
void mark_server_for_restart(void);

/**
 * @brief Reset the restart flag after successful restart
 */
void reset_server_restart_flag(void);

/**
 * @brief Set the web server thread ID
 *
 * @param thread_id The thread ID of the web server thread
 */
void set_web_server_thread_id(pthread_t thread_id);

/**
 * @brief Mark the registered web server event-loop thread as stopped
 */
void mark_web_server_thread_stopped(void);

/**
 * @brief Backend-agnostic handler for GET /api/health
 */
void handle_get_health(const http_request_t *req, http_response_t *res);

/**
 * @brief Backend-agnostic handler for GET /api/health/hls
 */
void handle_get_hls_health(const http_request_t *req, http_response_t *res);

#endif /* API_HANDLERS_HEALTH_H */
