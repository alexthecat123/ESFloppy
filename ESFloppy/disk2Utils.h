#include <Arduino.h>
#include "types.h"

#pragma once

// Header file for the helper functions used by ESFloppy's Disk II and Disk /// emulation code

// Transmits a single Disk II or /// flux transition to the host over RDA
// RDA will be inhibited and held high if inhibitRDA is true, which is used to emulate the disk changed latch on Disk ///
// We'll still keep advancing the cellPointer though, so certain copy-protection schemes will stay happy
// Returns after every single bit so that our main loop can do other housekeeping tasks (like reading PH pulses) between bits
__attribute__((optimize("Ofast"))) IRAM_ATTR void transmitDisk2Flux(uint8_t trackBuffer[DISK_II_TRACK_BUFFER_SIZE], DiskImageMetadata* metadata, BufferStatus* bufferStatus, bool inhibitRDA);

// Receives Disk II or /// flux transitions from the host over WRD and stores them in the track buffer
// Doesn't return until the host raises WRQ again
__attribute__((optimize("Ofast"))) IRAM_ATTR void receiveDisk2Flux(uint8_t trackBuffer[DISK_II_TRACK_BUFFER_SIZE], DiskImageMetadata* metadata, BufferStatus* bufferStatus, bool ignoreEN35, ConfigSettings configSettings, uint32_t drive);