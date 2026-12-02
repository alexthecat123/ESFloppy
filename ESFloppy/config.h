#include <esp_err.h>
#include "types.h"

// Header file for the ESFloppy configuration setting routines

// Opens the NVS namespace for reading and writing settings
esp_err_t initConfig();

// Reads the configuration settings from non-volatile storage and returns them in a ConfigSettings struct
// If the storage appears to be uninitialized, then it'll return a ConfigSettings struct with default values instead
ConfigSettings readConfig();

// Writes and verifies the given configuration settings in non-volatile storage
esp_err_t writeConfig(const ConfigSettings& settings, const char*& stage);

// Closes the NVS namespace
void closeConfig();