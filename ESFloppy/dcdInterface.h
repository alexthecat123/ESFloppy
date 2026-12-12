#pragma once
#include "types.h"

// Header file for the ESFloppy DCD (directly-connected disk) interface code

// This is the main command loop for the DCD interface; it gets called from the loop() and never returns
__attribute__((optimize("Ofast"))) IRAM_ATTR void dcdLoop(volatile SdTaskInterface* sdTaskInterface, uint8_t *blockBuffer, DiskImageMetadata* metadata[4]);