#define _GNU_SOURCE
#include "../../src/web/api_handlers_health.c"
#include "unity.h"

config_t config;
http_server_handle_t http_server;
static pthread_mutex_t probe_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t probe_cond = PTHREAD_COND_INITIALIZER;
static bool probe_entered, release_probe, interval_entered;
static bool restart_delay_entered, release_restart, listener_started, restart_interval_entered;
static bool fail_create, fast_stop;
static unsigned creates, joins;
static atomic_int server_restarts;
void __wrap_http_server_stop(http_server_handle_t server) { (void)server; server_restarts++; }
int __wrap_http_server_start(http_server_handle_t server) {
    (void)server;
    server_restarts++;
    set_web_server_thread_id(pthread_self());
    pthread_mutex_lock(&probe_mutex);
    // Park the worker on its next interval instead of spinning on failed
    // probes or blocking inside curl while the test tries to join it.
    listener_started = true;
    pthread_cond_broadcast(&probe_cond);
    pthread_mutex_unlock(&probe_mutex);
    return 0;
}
static atomic_bool shutdown_requested;

bool __wrap_httpd_secure_cookies(void) { return false; }
bool __wrap_is_shutdown_initiated(void) { return shutdown_requested; }
void __wrap__log_message_ctx(log_level_t level, const char *component, const char *stream,
                            const char *format, ...) {
    (void)level; (void)component; (void)stream; (void)format;
}
int __real_pthread_create(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr,
                          void *(*entry)(void *), void *arg) {
    creates++;
    return fail_create ? EAGAIN : __real_pthread_create(thread, attr, entry, arg);
}
int __real_pthread_join(pthread_t thread, void **value);
int __wrap_pthread_join(pthread_t thread, void **value) {
    joins++;
    return __real_pthread_join(thread, value);
}
int __real_usleep(useconds_t duration);
int __wrap_usleep(useconds_t duration) {
    if (duration == 500000) {
        pthread_mutex_lock(&probe_mutex);
        restart_delay_entered = true;
        pthread_cond_broadcast(&probe_cond);
        while (!release_restart) pthread_cond_wait(&probe_cond, &probe_mutex);
        pthread_mutex_unlock(&probe_mutex);
        return 0;
    }
    return fast_stop ? 0 : __real_usleep(duration);
}

void __real_interruptible_sleep_wait(interruptible_sleep_t *sleep, int seconds);
void __wrap_interruptible_sleep_wait(interruptible_sleep_t *sleep, int seconds) {
    pthread_mutex_lock(&probe_mutex);
    if (listener_started) seconds = 3600;
    pthread_mutex_unlock(&probe_mutex);
    __real_interruptible_sleep_wait(sleep, seconds);
}

// Signal while the worker holds the sleep mutex. The stop path must acquire
// that mutex, so it cannot wake the worker before the timed wait releases it.
int __real_pthread_cond_timedwait(pthread_cond_t *, pthread_mutex_t *, const struct timespec *);
int __wrap_pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex,
                                  const struct timespec *deadline) {
    if (cond == &g_health_wake.cond) {
        pthread_mutex_lock(&probe_mutex);
        interval_entered = true;
        if (listener_started) restart_interval_entered = true;
        pthread_cond_broadcast(&probe_cond);
        pthread_mutex_unlock(&probe_mutex);
    }
    return __real_pthread_cond_timedwait(cond, mutex, deadline);
}
CURLcode __wrap_curl_easy_perform(CURL *curl) {
    (void)curl;
    pthread_mutex_lock(&probe_mutex);
    probe_entered = true;
    pthread_cond_broadcast(&probe_cond);
    while (!release_probe) pthread_cond_wait(&probe_cond, &probe_mutex);
    pthread_mutex_unlock(&probe_mutex);
    return CURLE_COULDNT_CONNECT;
}

static void wait_for_worker(const bool *flag) {
    struct timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_sec += 5;
    pthread_mutex_lock(&probe_mutex);
    int rc = 0;
    while (!*flag && rc == 0) rc = pthread_cond_timedwait(&probe_cond, &probe_mutex, &deadline);
    bool entered = *flag;
    pthread_mutex_unlock(&probe_mutex);
    TEST_ASSERT_TRUE(entered);
}

static void wait_for_exit(void) {
    for (int i = 0; i < 5000 && !g_health_thread_exited; i++) __real_usleep(1000);
    TEST_ASSERT_TRUE(g_health_thread_exited);
}
void setUp(void) {
    fail_create = fast_stop = false;
    shutdown_requested = false;
    creates = joins = 0;
    server_restarts = 0;
    http_server = (http_server_handle_t)&config;
    probe_entered = release_probe = interval_entered = false;
    restart_delay_entered = release_restart = listener_started = false;
    restart_interval_entered = false;
    load_default_config(&config);
    curl_global_init(CURL_GLOBAL_DEFAULT);
    init_health_check_system();
    g_health_check_interval = 3600;
}
void tearDown(void) {
    pthread_mutex_lock(&probe_mutex);
    release_restart = true;
    release_probe = true;
    pthread_cond_broadcast(&probe_cond);
    pthread_mutex_unlock(&probe_mutex);
    fast_stop = false;
    cleanup_health_check_system();
    pthread_mutex_lock(&g_web_server_thread_mutex);
    g_web_server_thread_id_set = false;
    g_web_server_thread_running = false;
    pthread_mutex_unlock(&g_web_server_thread_mutex);
    curl_global_cleanup();
}

static void test_never_started_and_create_failure_do_not_join_invalid_thread(void) {
    stop_health_check_thread();
    cleanup_health_check_system();
    TEST_ASSERT_EQUAL_UINT(0, joins);
    TEST_ASSERT_EQUAL_UINT(0, creates);
    fail_create = true;
    start_health_check_thread();
    TEST_ASSERT_EQUAL_UINT(1, creates);
    TEST_ASSERT_FALSE(g_health_thread_created);
    TEST_ASSERT_FALSE(g_health_thread_running);
    stop_health_check_thread();
    TEST_ASSERT_EQUAL_UINT(0, joins);

    fail_create = false;
    start_health_check_thread();
    TEST_ASSERT_EQUAL_UINT(2, creates);
    stop_health_check_thread();
    TEST_ASSERT_EQUAL_UINT(1, joins);
}

static void test_stop_wakes_interval_sleep_and_repeated_stop_joins_once(void) {
    start_health_check_thread();
    wait_for_worker(&interval_entered);
    start_health_check_thread();
    TEST_ASSERT_EQUAL_UINT(1, creates);
    stop_health_check_thread();
    TEST_ASSERT_FALSE(g_health_thread_created);
    stop_health_check_thread();
    cleanup_health_check_system();
    TEST_ASSERT_EQUAL_UINT(1, joins);
    start_health_check_thread();
    stop_health_check_thread();
    TEST_ASSERT_EQUAL_UINT(2, creates);
    TEST_ASSERT_EQUAL_UINT(2, joins);
}

static void test_timed_out_probe_retains_ownership_until_exit_then_can_restart(void) {
    g_health_check_interval = 0;
    start_health_check_thread();
    wait_for_worker(&probe_entered);
    set_web_server_thread_id(pthread_self());
    mark_web_server_thread_stopped();
    TEST_ASSERT_FALSE(is_web_server_thread_running());
    g_failed_health_checks = 7;
    g_server_needs_restart = true;
    fast_stop = true; // Exercise the production timeout without a five-second delay.
    cleanup_health_check_system();
    TEST_ASSERT_TRUE(g_health_thread_created);
    TEST_ASSERT_TRUE(g_health_thread_stopping);
    TEST_ASSERT_FALSE(is_web_server_healthy());
    TEST_ASSERT_EQUAL_INT(7, get_failed_health_checks());
    reset_health_metrics();
    config.web_port++;
    char old_url[sizeof(g_health_check_url)];
    strcpy(old_url, g_health_check_url);
    init_health_check_system();
    TEST_ASSERT_EQUAL_STRING(old_url, g_health_check_url);
    TEST_ASSERT_EQUAL_INT(7, get_failed_health_checks());
    start_health_check_thread();
    stop_health_check_thread();
    TEST_ASSERT_EQUAL_UINT(1, creates);
    TEST_ASSERT_EQUAL_UINT(0, joins);
    pthread_mutex_lock(&probe_mutex);
    release_probe = true;
    pthread_cond_broadcast(&probe_cond);
    pthread_mutex_unlock(&probe_mutex);
    wait_for_exit();
    TEST_ASSERT_EQUAL_INT(0, server_restarts);
    fast_stop = false;
    cleanup_health_check_system();
    TEST_ASSERT_FALSE(g_health_thread_created);
    TEST_ASSERT_FALSE(g_health_thread_stopping);
    TEST_ASSERT_EQUAL_UINT(1, joins);
    TEST_ASSERT_EQUAL_INT(0, get_failed_health_checks());
    init_health_check_system();
    g_health_check_interval = 3600;
    start_health_check_thread();
    stop_health_check_thread();
    TEST_ASSERT_EQUAL_UINT(2, creates);
    TEST_ASSERT_EQUAL_UINT(2, joins);
}

static void test_failed_probe_restarts_stopped_listener(void) {
    set_web_server_thread_id(pthread_self());
    mark_web_server_thread_stopped();
    g_health_check_interval = 0;
    release_probe = release_restart = true;
    start_health_check_thread();
    wait_for_worker(&restart_interval_entered);
    TEST_ASSERT_FALSE(is_web_server_healthy());
    TEST_ASSERT_EQUAL_INT(1, get_failed_health_checks());
    stop_health_check_thread();
    TEST_ASSERT_EQUAL_UINT(1, joins);
    TEST_ASSERT_EQUAL_INT(2, server_restarts);  // One stop and one start.
    TEST_ASSERT_FALSE(check_server_restart_needed());
}

static void test_stop_during_restart_delay_keeps_listener_down(void) {
    set_web_server_thread_id(pthread_self());
    mark_web_server_thread_stopped();
    g_health_check_interval = 0;
    release_probe = true;
    start_health_check_thread();
    wait_for_worker(&restart_delay_entered);
    TEST_ASSERT_EQUAL_INT(1, server_restarts);  // Only http_server_stop ran.
    fast_stop = true;
    // A busy listener operation must not prevent publication of stop.
    pthread_mutex_lock(&g_restart_mutex);
    stop_health_check_thread();
    pthread_mutex_unlock(&g_restart_mutex);
    TEST_ASSERT_FALSE(g_health_thread_running);
    TEST_ASSERT_TRUE(g_health_thread_stopping);
    pthread_mutex_lock(&probe_mutex);
    release_restart = true;
    pthread_cond_broadcast(&probe_cond);
    pthread_mutex_unlock(&probe_mutex);
    wait_for_exit();
    TEST_ASSERT_EQUAL_INT(1, server_restarts);
}

static void test_worker_exit_during_shutdown_is_reaped(void) {
    shutdown_requested = true;
    start_health_check_thread();
    wait_for_exit();
    stop_health_check_thread();
    TEST_ASSERT_FALSE(g_health_thread_created);
    TEST_ASSERT_EQUAL_UINT(1, joins);
}
static void test_uptime_includes_time_before_first_request_and_survives_reinit(void) {
    __real_usleep(20000);
    double before = get_process_uptime_seconds();
    TEST_ASSERT_TRUE(before >= 0.01);
    init_health_check_system();
    TEST_ASSERT_TRUE(get_process_uptime_seconds() >= before);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_uptime_includes_time_before_first_request_and_survives_reinit);
    RUN_TEST(test_never_started_and_create_failure_do_not_join_invalid_thread);
    RUN_TEST(test_stop_wakes_interval_sleep_and_repeated_stop_joins_once);
    RUN_TEST(test_timed_out_probe_retains_ownership_until_exit_then_can_restart);
    RUN_TEST(test_failed_probe_restarts_stopped_listener);
    RUN_TEST(test_stop_during_restart_delay_keeps_listener_down);
    RUN_TEST(test_worker_exit_during_shutdown_is_reaped);
    return UNITY_END();
}
