/* esp_tls on OpenSSL: blocking TLS client with certificate and host name checks against the system CA store. */
#include <netdb.h>
#include <stdbool.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "esp_crt_bundle.h"
#include "esp_tls.h"

struct esp_tls {
    int fd;
    SSL_CTX *ctx;
    SSL *ssl;
};

static bool s_ssl_ready;

esp_err_t esp_crt_bundle_attach(void *conf)
{
    (void)conf;
    return ESP_OK;
}

esp_tls_t *esp_tls_init(void)
{
    if (!s_ssl_ready) {
        SSL_library_init();
        SSL_load_error_strings();
        s_ssl_ready = true;
    }
    return calloc(1, sizeof(esp_tls_t));
}

int esp_tls_conn_new_sync(const char *hostname, int hostlen, int port, const esp_tls_cfg_t *cfg, esp_tls_t *tls)
{
    if (!tls || !hostname) {
        return -1;
    }
    char host[256];
    snprintf(host, sizeof(host), "%.*s", hostlen, hostname);
    char service[16];
    snprintf(service, sizeof(service), "%d", port);

    struct addrinfo hints = { .ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM };
    struct addrinfo *res = NULL;
    if (getaddrinfo(host, service, &hints, &res) != 0 || !res) {
        return -1;
    }
    int fd = -1;
    for (struct addrinfo *ai = res; ai && fd < 0; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd >= 0 && connect(fd, ai->ai_addr, ai->ai_addrlen) != 0) {
            close(fd);
            fd = -1;
        }
    }
    freeaddrinfo(res);
    if (fd < 0) {
        return -1;
    }
    const int timeout_ms = (cfg && cfg->timeout_ms > 0) ? cfg->timeout_ms : 15000;
    struct timeval tv = { .tv_sec = timeout_ms / 1000, .tv_usec = (timeout_ms % 1000) * 1000 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    tls->fd = fd;
    tls->ctx = SSL_CTX_new(TLS_client_method());
    if (!tls->ctx) {
        return -1;
    }
    SSL_CTX_set_verify(tls->ctx, SSL_VERIFY_PEER, NULL);
    SSL_CTX_set_default_verify_paths(tls->ctx);
    tls->ssl = SSL_new(tls->ctx);
    if (!tls->ssl) {
        return -1;
    }
    SSL_set_fd(tls->ssl, fd);
    SSL_set_tlsext_host_name(tls->ssl, host);
    X509_VERIFY_PARAM_set1_host(SSL_get0_param(tls->ssl), host, 0);
    if (SSL_connect(tls->ssl) != 1) {
        ERR_print_errors_fp(stderr);
        return -1;
    }
    return 1;
}

ssize_t esp_tls_conn_read(esp_tls_t *tls, void *buf, size_t len)
{
    const int n = SSL_read(tls->ssl, buf, (int)len);
    if (n > 0) {
        return n;
    }
    return SSL_get_error(tls->ssl, n) == SSL_ERROR_ZERO_RETURN ? 0 : -1;
}

ssize_t esp_tls_conn_write(esp_tls_t *tls, const void *buf, size_t len)
{
    const int n = SSL_write(tls->ssl, buf, (int)len);
    return n > 0 ? n : -1;
}

void esp_tls_conn_destroy(esp_tls_t *tls)
{
    if (!tls) {
        return;
    }
    if (tls->ssl) {
        SSL_shutdown(tls->ssl);
        SSL_free(tls->ssl);
    }
    if (tls->ctx) {
        SSL_CTX_free(tls->ctx);
    }
    if (tls->fd >= 0 && tls->fd != 0) {
        close(tls->fd);
    }
    free(tls);
}
