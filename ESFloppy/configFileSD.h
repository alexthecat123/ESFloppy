#include <Arduino.h>
#include "types.h"

// Header file for all of our routines relating to accessing/manipulating the config file on the SD card

// Creates a new empty config file on the SD card with the default header and comment lines
void createEmptyConfig();

// Opens the config file on the SD card and returns a struct containing the parsed config settings
// If the file doesn't exist or is invalid, then a new file is created and default empty settings are returned
void readConfigFile(DiskConfig* config);

// Writes the given DiskConfig struct to the config file on the SD card
void writeConfigFile(DiskConfig* config);