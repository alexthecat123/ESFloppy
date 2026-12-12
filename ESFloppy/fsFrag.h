#pragma once

#include "SdFat.h"
#include "types.h"

// Header file for ESFloppy's filesystem fragmentation manager

// This function reads the FAT for a given file and stores the starting sector of each fragment in the fragTable of the given metadata struct
// It returns true if it succeeded, or false if the file is so fragmented that it didn't fit in the table (more than MAX_IMAGE_FRAGMENTS fragments)
bool readFileFragments(File32* file, DiskImageMetadata* metadata);

// This function is a wrapper around readSectors that takes into accountt the file's fragmentation
// Otherwise, it works just like readSectors, except that the sector number is relative to the file start, not the SD card start
bool readFragmentedSectors(File32* file, DiskImageMetadata* metadata, uint32_t fileSector, uint8_t* buffer, uint32_t numSectors);

// And here's the same thing for writeSectors
bool writeFragmentedSectors(File32* file, DiskImageMetadata* metadata, uint32_t fileSector, uint8_t* buffer, uint32_t numSectors);

// Here's a function that wraps around readFragmentedSectors and allows you to read an arbitrary run of bytes from the file, even if it runs across sector boundaries
bool readFragmentedBytes(File32* file, DiskImageMetadata* metadata, uint32_t fileOffset, uint8_t* buffer, uint32_t numBytes);

// And here's the same thing but writing
bool writeFragmentedBytes(File32* file, DiskImageMetadata* metadata, uint32_t fileOffset, uint8_t* buffer, uint32_t numBytes);