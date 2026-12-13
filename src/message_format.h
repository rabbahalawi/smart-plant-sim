#pragma once
#include <stddef.h>
#include "app_types.h"

const char *soil_state_str(soil_state_t s);
void msg_format_subject(const notify_event_t *ev, char *out, size_t n);
void msg_format_full(const notify_event_t *ev, char *out, size_t n);    /* Gmail, WhatsApp, Telegram */
void msg_format_short(const notify_event_t *ev, char *out, size_t n);   /* X (limit 280 chars, no URLs) */