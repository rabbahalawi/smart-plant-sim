#include "channels.h"
#include <stdio.h>
#include <string.h>
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "app_config.h"
#include "secrets.h"

static const char *TAG = "http";

ch_result_t https_post_json(const char *tag, const char *url, const char *auth_header, const char *json_body)
{
    ch_result_t result = CH_RETRY;
    char resp[160] = {0};
    int status = 0;
    int body_len = (int)strlen(json_body);

    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = HTTP_TIMEOUT_MS,
        .crt_bundle_attach = esp_crt_bundle_attach,   /* verify the server certificate */
        .buffer_size = 2048,                          /* big headers from some servers */
        .buffer_size_tx = 1536,                       /* long Authorization headers */
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (client == NULL) {
        ESP_LOGE(TAG, "[%s] could not create HTTP client", tag);
        return CH_RETRY;
    }
    esp_http_client_set_header(client, "Content-Type", "application/json");
    if (auth_header != NULL) esp_http_client_set_header(client, "Authorization", auth_header);

    esp_err_t err = esp_http_client_open(client, body_len);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "[%s] connection failed: %s", tag, esp_err_to_name(err));
        goto cleanup;
    }
    if (esp_http_client_write(client, json_body, body_len) != body_len) {
        ESP_LOGE(TAG, "[%s] failed to send request body", tag);
        goto cleanup;
    }
    if (esp_http_client_fetch_headers(client) < 0) {
        ESP_LOGE(TAG, "[%s] no valid response from server", tag);
        goto cleanup;
    }
    status = esp_http_client_get_status_code(client);
    int r = esp_http_client_read(client, resp, sizeof resp - 1);
    if (r < 0) r = 0;
    resp[r] = '\0';

    if (status >= 200 && status < 300) {
        result = CH_OK;
        ESP_LOGI(TAG, "[%s] HTTP %d OK", tag, status);
    } else if (status == 429 || status >= 500) {
        result = CH_RETRY;
        ESP_LOGW(TAG, "[%s] HTTP %d (rate limit or server busy): %.120s", tag, status, resp);
    } else {
        result = CH_FATAL;
        ESP_LOGE(TAG, "[%s] HTTP %d rejected: %.120s", tag, status, resp);
        if (status == 401 || status == 403) {
            ESP_LOGE(TAG, "[%s] check credentials, token expiry and app permissions", tag);
        }
    }

cleanup:
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return result;
}

ch_result_t channel_telegram_send(const char *text)
{
    char url[192];
    snprintf(url, sizeof url, "https://api.telegram.org/bot%s/sendMessage", TELEGRAM_BOT_TOKEN);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "chat_id", TELEGRAM_CHAT_ID);
    cJSON_AddStringToObject(root, "text", text);
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (body == NULL) return CH_RETRY;

    ch_result_t r = https_post_json("telegram", url, NULL, body);   /* URL contains the token: never log it */
    cJSON_free(body);
    return r;
}

ch_result_t channel_whatsapp_send(const char *text)
{
    char url[160];
    char auth[640];
    snprintf(url, sizeof url, "https://graph.facebook.com/%s/%s/messages",
             WHATSAPP_API_VERSION, WHATSAPP_PHONE_NUMBER_ID);
    snprintf(auth, sizeof auth, "Bearer %s", WHATSAPP_ACCESS_TOKEN);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "messaging_product", "whatsapp");
    cJSON_AddStringToObject(root, "recipient_type", "individual");
    cJSON_AddStringToObject(root, "to", WHATSAPP_RECIPIENT);
    cJSON_AddStringToObject(root, "type", "text");
    cJSON *t = cJSON_AddObjectToObject(root, "text");
    cJSON_AddBoolToObject(t, "preview_url", 0);
    cJSON_AddStringToObject(t, "body", text);
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (body == NULL) return CH_RETRY;

    ch_result_t r = https_post_json("whatsapp", url, auth, body);
    cJSON_free(body);
    return r;
}

ch_result_t channel_discord_send(const char *text)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "username", "Smart Plant");
    cJSON_AddStringToObject(root, "content", text);
    /* An empty "parse" list means this message can never ping @everyone or users. */
    cJSON *am = cJSON_AddObjectToObject(root, "allowed_mentions");
    cJSON_AddItemToObject(am, "parse", cJSON_CreateArray());
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (body == NULL) return CH_RETRY;

    /* The webhook URL itself is the credential, so there is no Authorization header.
     * Discord answers HTTP 204 on success. 429 means "slow down" and is retried with backoff. */
    ch_result_t r = https_post_json("discord", DISCORD_WEBHOOK_URL, NULL, body);
    cJSON_free(body);
    return r;
}