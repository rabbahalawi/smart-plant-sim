#pragma once

typedef enum { CH_OK = 0, CH_RETRY, CH_FATAL } ch_result_t;   /* retry later / do not retry */

/* Shared HTTPS POST helper (TLS certificate verification ON). */
ch_result_t https_post_json(const char *tag, const char *url, const char *auth_header, const char *json_body);

ch_result_t channel_smtp_send(const char *subject, const char *body);   /* Gmail  */
ch_result_t channel_whatsapp_send(const char *text);                    /* WhatsApp Cloud API */
ch_result_t channel_telegram_send(const char *text);                    /* Telegram Bot API */
ch_result_t channel_x_send(const char *text);                           /* X API */
ch_result_t channel_discord_send(const char *text);                     /* Discord webhook */