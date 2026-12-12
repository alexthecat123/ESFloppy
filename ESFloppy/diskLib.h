// Header file for disk image file handling functions
#include "SdFat.h"
#include "types.h"

// Calculates and returns the data checksum for a DC42 image
__attribute__((optimize("Ofast"))) uint32_t calcDataChecksum(File32* disk, DiskImageMetadata* metadata);

// Calculates and returns the tag checksum for a DC42 image
__attribute__((optimize("Ofast"))) uint32_t calcTagChecksum(File32* disk, DiskImageMetadata* metadata);

// This function checks the extension of the given filename and returns true if it matches the expectedExtension, and false otherwise
// It's a case-insensitive comparison
bool checkExtension(const char* filename, const char* expectedExtension);

// This function opens a disk image file and determines its type
// It returns the result of the open operation, which can be success or one of several error codes
OpenResult openImage(char* filename, File32* disk, DiskImageMetadata* metadata);

// Reads an entire Sony/Twiggy track (both sides if 800K or Twiggy disk) from the disk image into a DecodedSonyTwiggySector array
__attribute__((optimize("Ofast"))) void readSonyTwiggyTrack(uint8_t track, File32* disk, DecodedSonyTwiggySector sectors[2][22], DiskImageMetadata* metadata);

// Writes an entire Sony/Twiggy track (both sides if 800K or Twiggy disk) from a DecodedSonyTwiggySector array back into the disk image
__attribute__((optimize("Ofast"))) void writeSonyTwiggyTrack(uint8_t track, File32* disk, DecodedSonyTwiggySector sectors[2][22], DiskImageMetadata* metadata);

// Reads an entire Disk II track from the disk image into a flat uint8_t array; works for 6-and-2 and 5-and-3 raw encoding as well as WOZ
// Returns true if the read succeeds, or false if the track is out of bounds
// This function unwravels all the ProDOS/DOS order nonsense and returns the data in physical sector order
// Note that we don't split things up by sector here like with Sony/Twiggy since I'm trying a different approach for Disk II emulation to see what's easier
__attribute__((optimize("Ofast"))) bool readDiskIITrack(uint8_t track, File32* disk, uint8_t* trackBuffer, DiskImageMetadata* metadata);

// Writes an entire disk II track from a flat uint8_t array back into the disk image; works for 6-and-2 and 5-and-3 raw encoding as well as WOZ
// Pass the function the data in physical sector order; it'll do the ProDOS/DOS order conversion automatically
__attribute__((optimize("Ofast"))) void writeDiskIITrack(uint8_t track, File32* disk, uint8_t* trackBuffer, DiskImageMetadata* metadata);

// Reads a 512-byte LBA sector from the disk image into a buffer, used for DCD (HD20) and SmartPort emulation
// Returns true if the read was successful, false if it's out of bounds
__attribute__((optimize("Ofast"))) bool readLBA(uint32_t lba, File32* disk, uint8_t* buffer, DiskImageMetadata* metadata);

// Writes a 512-byte LBA sector from a buffer back into the disk image; also for DCD/SmartPort
// Returns true if the write was successful, false if it's out of bounds
__attribute__((optimize("Ofast"))) bool writeLBA(uint32_t lba, File32* disk, uint8_t* buffer, DiskImageMetadata* metadata);

// Closes the disk image file, making sure to update the DC42 header if needed/applicable
void closeImage(File32* disk, DiskImageMetadata* metadata);