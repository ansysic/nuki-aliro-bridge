#include "remote_log.h"

#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <lwip/netdb.h>
#include <lwip/sockets.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#include "remote_log_format.h"

#define PORT          "514"
#define STACK_SIZE    4096 // 3072 left only 644 bytes on the device
#define MAX_WAITING   8    // more are dropped, for example during a long Wi-Fi outage
#define TEXT_SIZE     256
#define QUIET_MS      5000 // leaves the radio to the Nuki while the door opens
#define MIN_RETRY_MS  10000
#define MAX_RETRY_MS  300000
#define CLOCK_VALID_S 1767225600 // 2026-01-01, an earlier time means the clock is not set yet

typedef struct {
    remote_log_severity_t severity;
    const char *tag;
    int64_t at_us; // since the start
    char text[];
} message_t;

static const char *TAG = "remote_log";
static QueueHandle_t s_queue;
static char s_host[64];

void remote_log(remote_log_severity_t severity, const char *tag, const char *format, ...)
{
    if (!s_queue) {
        return;
    }
    va_list args;
    va_start(args, format);
    va_list again;
    va_copy(again, args);
    int len = vsnprintf(NULL, 0, format, args);
    va_end(args);
    len = len < 0 ? 0 : len < TEXT_SIZE ? len : TEXT_SIZE - 1;
    message_t *m = malloc(sizeof(*m) + len + 1);
    if (m) {
        m->severity = severity;
        m->tag = tag;
        m->at_us = esp_timer_get_time();
        vsnprintf(m->text, len + 1, format, again);
        if (xQueueSend(s_queue, &m, 0) != pdTRUE) {
            free(m);
        }
    }
    va_end(again);
}

static int64_t unix_ms(int64_t at_us)
{
    struct timeval now;
    gettimeofday(&now, NULL);
    if (now.tv_sec < CLOCK_VALID_S) {
        return 0;
    }
    return (int64_t)now.tv_sec * 1000 + now.tv_usec / 1000 - (esp_timer_get_time() - at_us) / 1000;
}

// true: handed over to the network. UDP does not tell whether it has arrived.
static bool send_message(const message_t *m)
{
    const struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_DGRAM};
    struct addrinfo *addr = NULL;
    if (getaddrinfo(s_host, PORT, &hints, &addr) != 0 || !addr) {
        return false;
    }
    bool ok = false;
    const int sock = socket(addr->ai_family, addr->ai_socktype, 0);
    if (sock >= 0) {
        char line[TEXT_SIZE + 96];
        const size_t len = remote_log_format(line, sizeof(line), m->severity, m->tag, unix_ms(m->at_us), m->text);
        ok = sendto(sock, line, len, 0, addr->ai_addr, addr->ai_addrlen) == (ssize_t)len;
        close(sock);
    }
    freeaddrinfo(addr);
    return ok;
}

static void task(void *arg)
{
    for (bool first = true;;) {
        message_t *m;
        xQueueReceive(s_queue, &m, portMAX_DELAY);
        vTaskDelay(pdMS_TO_TICKS(QUIET_MS));
        for (uint32_t retry_ms = MIN_RETRY_MS; !send_message(m);) {
            vTaskDelay(pdMS_TO_TICKS(retry_ms));
            retry_ms = retry_ms * 2 < MAX_RETRY_MS ? retry_ms * 2 : MAX_RETRY_MS;
        }
        free(m);
        if (first) {
            first = false;
            ESP_LOGI(TAG, "Sending to %s, stack reserve %u bytes", s_host, (unsigned)uxTaskGetStackHighWaterMark(NULL));
        }
    }
}

esp_err_t remote_log_start(const char *host)
{
    if (!host[0] || s_queue) {
        return ESP_OK;
    }
    strlcpy(s_host, host, sizeof(s_host));
    s_queue = xQueueCreate(MAX_WAITING, sizeof(message_t *));
    if (!s_queue) {
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreate(task, "remote_log", STACK_SIZE, NULL, 1, NULL) != pdPASS) {
        vQueueDelete(s_queue);
        s_queue = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
