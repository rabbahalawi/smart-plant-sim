#include "channels.h"
#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "cJSON.h"
#include "esp_log.h"
#include "esp_random.h"
#include "mbedtls/base64.h"
#include "mbedtls/md.h"
#include "secrets.h"

static const char *TAG = "xauth";
#define X_POST_URL "https://api.x.com/2/tweets"

/* OAuth requires "percent-encoding": keep A-Z a-z 0-9 - . _ ~ ; encode everything else as %XX */
static void percent_encode(const char *in, char *out, size_t out_size)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    for (; *in != '\0' && o + 3 < out_size; in++) {
        unsigned char c = (unsigned char)*in;
        if (isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~') {
            out[o++] = (char)c;
        } else {
            out[o++] = '%';
            out[o++] = hex[c >> 4];
            out[o++] = hex[c & 0x0F];
        }
    }
    out[o] = '\0';
}

/* Builds the OAuth 1.0a "Authorization" header (HMAC-SHA1 signature).
 * Needs a correct clock (the notifier waits for SNTP before calling us). */
static bool build_oauth_header(char *header, size_t header_size)
{
    static const char alphabet[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    char nonce[33];
    for (int i = 0; i < 32; i++) nonce[i] = alphabet[esp_random() % 62];
    nonce[32] = '\0';

    char timestamp[24];
    snprintf(timestamp, sizeof timestamp, "%lld", (long long)time(NULL));

    /* Parameters in alphabetical order. The JSON body is NOT part of the signature. */
    char params[384];
    snprintf(params, sizeof params,
             "oauth_consumer_key=%s&oauth_nonce=%s&oauth_signature_method=HMAC-SHA1"
             "&oauth_timestamp=%s&oauth_token=%s&oauth_version=1.0",
             X_API_KEY, nonce, timestamp, X_ACCESS_TOKEN);

    char enc_url[96], enc_params[640], base[768];
    percent_encode(X_POST_URL, enc_url, sizeof enc_url);
    percent_encode(params, enc_params, sizeof enc_params);
    snprintf(base, sizeof base, "POST&%s&%s", enc_url, enc_params);

    char enc_cs[128], enc_ts[128], key[272];
    percent_encode(X_API_SECRET, enc_cs, sizeof enc_cs);
    percent_encode(X_ACCESS_TOKEN_SECRET, enc_ts, sizeof enc_ts);
    snprintf(key, sizeof key, "%s&%s", enc_cs, enc_ts);

    unsigned char mac[20];
    const mbedtls_md_info_t *info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA1);
    if (info == NULL ||
        mbedtls_md_hmac(info, (const unsigned char *)key, strlen(key),
                        (const unsigned char *)base, strlen(base), mac) != 0) {
        ESP_LOGE(TAG, "HMAC-SHA1 not available (enable SHA-1 in menuconfig > mbedTLS)");
        return false;
    }

    unsigned char sig_b64[48];
    size_t olen = 0;
    if (mbedtls_base64_encode(sig_b64, sizeof sig_b64 - 1, &olen, mac, sizeof mac) != 0) return false;
    sig_b64[olen] = '\0';

    char sig_enc[96];
    percent_encode((const char *)sig_b64, sig_enc, sizeof sig_enc);

    snprintf(header, header_size,
             "OAuth oauth_consumer_key=\"%s\", oauth_nonce=\"%s\", oauth_signature=\"%s\", "
             "oauth_signature_method=\"HMAC-SHA1\", oauth_timestamp=\"%s\", oauth_token=\"%s\", "
             "oauth_version=\"1.0\"",
             X_API_KEY, nonce, sig_enc, timestamp, X_ACCESS_TOKEN);
    return true;
}

ch_result_t channel_x_send(const char *text)
{
    static char auth[768];   /* static: keeps the task stack small. Only one task calls this. */
    if (!build_oauth_header(auth, sizeof auth)) {
        ESP_LOGE(TAG, "could not sign the request");
        return CH_FATAL;
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "text", text);
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (body == NULL) return CH_RETRY;

    ch_result_t r = https_post_json("x", X_POST_URL, auth, body);   /* success = HTTP 201 */
    cJSON_free(body);
    return r;
}