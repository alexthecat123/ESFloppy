#pragma once
#include <Arduino.h>
#include "SdFat.h"
#include "types.h"

// Header file for ESFloppy's HFS/MFS wrapper code that allows Stuffit archives to be mounted as HFS/MFS disks

// Initializes the HFS/MFS wrapper library
void initHFSMFSWrapper(DiskImageMetadata* metadata, const char* filename);

// This function takes a Sony track number and returns the appropriate sectors in that range in our synthesized HFS/MFS volume
// It returns true on success or false if the track is out of bounds
bool getHFSMFSSectorsForTrack(uint32_t track, DecodedSonyTwiggySector sectors[2][22], File32* imageFile, DiskImageMetadata* metadata);