#include "channels.h"
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "esp_tls.h"
#include "lwip/sockets.h"
#include "mbedtls/base64.h"
#include "app_config.h"
#include "secrets.h"

static const char *TAG = "smtp";

static int smtp_write(esp_tls_t *tls, const char *data, size_t len)
{
    size_t sent = 0;
    while (sent < len) {
        int w = esp_tls_conn_write(tls, data + sent, len - sent);
        if (w <= 0) {
            ESP_LOGE(TAG, "TLS write failed (%d)", w);
            return -1;
        }
        sent += (size_t)w;
    }
    return 0;
}

/* Reads one full SMTP reply (it may have several lines like "250-...") and checks its 3-digit code. */
static ch_result_t smtp_read_reply(esp_tls_t *tls, const char *expect)
{
    char buf[512];
    size_t len = 0;
    buf[0] = '\0';

    while (len < sizeof buf - 1) {
        int r = esp_tls_conn_read(tls, buf + len, sizeof buf - 1 - len);
        if (r <= 0) {
            ESP_LOGE(TAG, "read failed or timed out (%d)", r);
            return CH_RETRY;
        }
        len += (size_t)r;
        buf[len] = '\0';
        if (len >= 2 && buf[len - 2] == '\r' && buf[len - 1] == '\n') {
            size_t end = len - 2, start = end;
            while (start > 0 && buf[start - 1] != '\n') start--;
            if (end - start >= 4 && buf[start + 3] == ' ') break;   /* last line: "250 text" */
        }
    }
    if (strncmp(buf, expect, 3) != 0) {
        ESP_LOGE(TAG, "expected %s, server said: %.80s", expect, buf);
        return (buf[0] == '4') ? CH_RETRY : CH_FATAL;   /* 4xx = temporary, 5xx = permanent */
    }
    return CH_OK;
}

static ch_result_t smtp_command(esp_tls_t *tls, const char *cmd, const char *expect)
{
    if (cmd != NULL && smtp_write(tls, cmd, strlen(cmd)) != 0) return CH_RETRY;
    return smtp_read_reply(tls, expect);
}

static bool base64_line(const char *in, char *out, size_t out_size)
{
    size_t olen = 0;
    if (mbedtls_base64_encode((unsigned char *)out, out_size - 3, &olen,
                              (const unsigned char *)in, strlen(in)) != 0) return false;
    out[olen++] = '\r';
    out[olen++] = '\n';
    out[olen] = '\0';
    return true;
}

/* Sends the body line by line using CRLF line ends and "dot-stuffing" (SMTP rule). */
static int smtp_send_body(esp_tls_t *tls, const char *body)
{
    const char *p = body;
    while (*p != '\0') {
        const char *nl = strchr(p, '\n');
        size_t n = (nl != NULL) ? (size_t)(nl - p) : strlen(p);
        if (n > 0 && p[0] == '.' && smtp_write(tls, ".", 1) != 0) return -1;
        if (smtp_write(tls, p, n) != 0 || smtp_write(tls, "\r\n", 2) != 0) return -1;
        if (nl == NULL) break;
        p = nl + 1;
    }
    return 0;
}

ch_result_t channel_smtp_send(const char *subject, const char *body)
{
    char line[320];
    ch_result_t res;

    esp_tls_cfg_t cfg = {
        .crt_bundle_attach = esp_crt_bundle_attach,   /* verify Gmail's certificate */
        .timeout_ms = SMTP_TIMEOUT_MS,
    };
    esp_tls_t *tls = esp_tls_init();
    if (tls == NULL) return CH_RETRY;

    if (esp_tls_conn_new_sync(SMTP_HOST, (int)strlen(SMTP_HOST), SMTP_PORT, &cfg, tls) != 1) {
        ESP_LOGE(TAG, "TLS connection to %s:%d failed", SMTP_HOST, SMTP_PORT);
        esp_tls_conn_destroy(tls);
        return CH_RETRY;
    }
    int fd = -1;
    if (esp_tls_get_conn_sockfd(tls, &fd) == ESP_OK) {   /* never wait forever for the server */
        struct timeval tv = { .tv_sec = SMTP_TIMEOUT_MS / 1000, .tv_usec = 0 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    }

    if ((res = smtp_command(tls, NULL, "220")) != CH_OK) goto done;
    if ((res = smtp_command(tls, "EHLO esp32-plant\r\n", "250")) != CH_OK) goto done;
    if ((res = smtp_command(tls, "AUTH LOGIN\r\n", "334")) != CH_OK) goto done;

    /* Login: username, then app password, both base64. They are never logged. */
    if (!base64_line(SMTP_USER, line, sizeof line)) { res = CH_FATAL; goto done; }
    if ((res = smtp_command(tls, line, "334")) != CH_OK) goto done;
    if (!base64_line(SMTP_APP_PASSWORD, line, sizeof line)) { res = CH_FATAL; goto done; }
    res = smtp_command(tls, line, "235");
    memset(line, 0, sizeof line);
    if (res != CH_OK) goto done;

    snprintf(line, sizeof line, "MAIL FROM:<%s>\r\n", SMTP_USER);
    if ((res = smtp_command(tls, line, "250")) != CH_OK) goto done;
    snprintf(line, sizeof line, "RCPT TO:<%s>\r\n", ALERT_EMAIL_TO);
    if ((res = smtp_command(tls, line, "250")) != CH_OK) goto done;
    if ((res = smtp_command(tls, "DATA\r\n", "354")) != CH_OK) goto done;

    snprintf(line, sizeof line,
             "From: Smart Plant <%s>\r\nTo: <%s>\r\nSubject: %s\r\n"
             "MIME-Version: 1.0\r\nContent-Type: text/plain; charset=UTF-8\r\n\r\n",
             SMTP_USER, ALERT_EMAIL_TO, subject);
    if (smtp_write(tls, line, strlen(line)) != 0 || smtp_send_body(tls, body) != 0 ||
        smtp_write(tls, ".\r\n", 3) != 0) { res = CH_RETRY; goto done; }
    if ((res = smtp_read_reply(tls, "250")) != CH_OK) goto done;

    smtp_command(tls, "QUIT\r\n", "221");   /* polite goodbye, result ignored */
    ESP_LOGI(TAG, "email accepted by %s", SMTP_HOST);
    res = CH_OK;

done:
    esp_tls_conn_destroy(tls);
    return res;
}