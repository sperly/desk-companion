#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>
#include "esp_err.h"

/* Blocking TLS client (OpenSSL) with the same calls the firmware uses on ESP-IDF. */
typedef struct esp_tls esp_tls_t;

#define ESP_TLS_ERR_SSL_WANT_READ  -0x8012
#define ESP_TLS_ERR_SSL_WANT_WRITE -0x8013

typedef struct {
    esp_err_t (*crt_bundle_attach)(void *conf);
    int timeout_ms;             /* socket send and receive timeout, 0 = default */
} esp_tls_cfg_t;

esp_tls_t *esp_tls_init(void);
int esp_tls_conn_new_sync(const char *hostname, int hostlen, int port, const esp_tls_cfg_t *cfg, esp_tls_t *tls);
ssize_t esp_tls_conn_read(esp_tls_t *tls, void *buf, size_t len);
ssize_t esp_tls_conn_write(esp_tls_t *tls, const void *buf, size_t len);
void esp_tls_conn_destroy(esp_tls_t *tls);
