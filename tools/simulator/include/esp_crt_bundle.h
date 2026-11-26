#pragma once
#include "esp_err.h"
/* On the PC the system CA store is used; this call only exists for source compatibility. */
esp_err_t esp_crt_bundle_attach(void *conf);
