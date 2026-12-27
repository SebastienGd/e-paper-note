#pragma once
#include <stdbool.h>

// Retry transport failures and temporary API failures, not invalid credentials,
// missing migrations, or malformed successful responses.
static inline bool sync_retryable(int http_status, bool transport_failed)
{
    return http_status == 408 || http_status == 429 || http_status >= 500 ||
           (transport_failed && (http_status <= 0 || http_status == 200));
}
