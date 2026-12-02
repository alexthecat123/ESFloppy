#include <Arduino.h>
#include <nvs.h>
#include "types.h"

// This file contains all of ESFloppy's routines for handling configuration settings
// All of the settings are stored in the ESP32's non-volatile storage so that they persist across power cycles

static nvs_handle_t configHandle;
static bool configOpen = false;

esp_err_t initConfig() {
    const esp_err_t result = nvs_open("ESFloppy", NVS_READWRITE, &configHandle);
    configOpen = result == ESP_OK;
    return result;
}

// Reads the configuration settings from non-volatile storage and returns them in a ConfigSettings struct
// If the storage appears to be uninitialized, then it'll return a ConfigSettings struct with default values instead
ConfigSettings readConfig() {
    ConfigSettings settings;
    size_t retrievedBytes = sizeof(settings);
    if (!configOpen
        || nvs_get_blob(configHandle, "configStruct", &settings, &retrievedBytes) != ESP_OK
        || retrievedBytes != sizeof(settings)
        || (settings.emulMode != ModeSonyLisa && settings.emulMode != ModeSonyMac && settings.emulMode != ModeTwiggy)) {
        // If the number of bytes read from NVS doesn't match the size of the settings struct, then something is wrong
        // Also assume a problem if the emulMode isn't one of the valid values because this will cause the loop() to not execute any of the drive loops
        // Just return default values in this case as well
        settings.emulMode = ModeSonyLisa; // Default to a Lisa Sony drive
        settings.dimDisplay = true;
        settings.brightness = 255;
    }
    return settings;
}

// Writes and verifies the given configuration settings in non-volatile storage
esp_err_t writeConfig(const ConfigSettings& settings, const char*& stage) {
    stage = "Write";
    esp_err_t result = nvs_set_blob(configHandle, "configStruct", &settings, sizeof(settings));
    if (result != ESP_OK) {
        return result;
    }

    stage = "Commit";
    result = nvs_commit(configHandle);
    if (result != ESP_OK) {
        return result;
    }

    stage = "Readback";
    ConfigSettings saved;
    size_t savedBytes = sizeof(saved);
    result = nvs_get_blob(configHandle, "configStruct", &saved, &savedBytes);
    if (result != ESP_OK) {
        return result;
    }
    if (savedBytes != sizeof(saved)
        || saved.emulMode != settings.emulMode
        || saved.brightness != settings.brightness
        || saved.dimDisplay != settings.dimDisplay) {
        stage = "Verify";
        return ESP_ERR_INVALID_RESPONSE;
    }
    return ESP_OK;
}

void closeConfig() {
    if (configOpen) {
        nvs_close(configHandle);
        configOpen = false;
    }
}
