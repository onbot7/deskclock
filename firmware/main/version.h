#pragma once
#include "esp_app_desc.h"

/* The image version: ESP-IDF stamps `git describe --tags --dirty` into the
 * app description at build time (a release build from tag v2.1.0 reads
 * "v2.1.0"). /status, the root page, mDNS and the app's update check all
 * read it from here, so they change together after an OTA. */
#define FW_VERSION (esp_app_get_description()->version)
