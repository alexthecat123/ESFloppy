#include <Arduino.h>
#include "types.h"

#pragma once

// Header file for ESFloppy's Disk II and Disk /// emulation loop

// The main disk interface loop for the Disk II and ///
// It gets three additional arguments that the other interface loops don't get
// One is the staging buffer, which is used to stage a track read/write to/from the SD card before it's copied into the live buffer
// We do it this way because of how I chose to do reads/writes at the flux level here instead of at the sector level, which got rid of the stash that accomplished this same thing
__attribute__((optimize("Ofast"))) IRAM_ATTR void disk2Loop(volatile SdTaskInterface* sdTaskInterface, uint8_t disk2StagingBuffer[DISK_II_TRACK_BUFFER_SIZE], uint8_t disk2GCRBuffer[DISK_II_TRACK_BUFFER_SIZE], DiskImageMetadata* metadata[4]);