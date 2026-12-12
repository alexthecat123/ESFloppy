// Header file for GCR encoding/decoding functions
#include "types.h"

// Lookup table for converting 6-bit nibbles to 8-bit GCR bytes; we need it here in the header so that the main program can use it
extern const uint8_t gcr_6to8[64];
// And the same thing for converting 8-bit GCR bytes back to 6-bit nibbles
extern const uint8_t gcr_8to6[256];
// And then two more for the 5-and-3 encoding scheme used on early 13-sector Apple II disks
extern const uint8_t gcr_5to8[32];
extern const uint8_t gcr_8to5[256];

typedef uint8_t (*InterleaveTable)[22];

// We also need to make the interleave tables visible to the main program
// These cover both Sony and Twiggy drive families: rows 8-12 are Sony and rows 15-22 are Twiggy, which fits in one table because the two ranges don't overlap
extern uint8_t interleave2to1SonyTwiggy[23][22];
extern uint8_t interleave4to1SonyTwiggy[23][22];
extern uint8_t interleave1to1SonyTwiggy[23][22];

// This function takes a decoded Sony/Twiggy sector and encodes it into GCR format
void encodeSonyTwiggySector(DecodedSonyTwiggySector* decoded, GcrSonyTwiggySector* gcr, DiskImageMetadata* metadata);

// And this one takes an encoded Sony/Twiggy GCR sector and decodes it back into decoded format
// It returns true if the decoding was successful, or false if there was a checksum error or if any of the GCR bytes were invalid
bool decodeSonyTwiggySector(GcrSonyTwiggySector* gcr, DecodedSonyTwiggySector* decoded, DiskImageMetadata* metadata);

// This function encodes an entire decoded Sony/Twiggy track (all sectors) into GCR format
void encodeSonyTwiggyTrackToGCR(uint8_t track, DecodedSonyTwiggySector decodedSectors[2][22], GcrSonyTwiggySector GcrSonyTwiggySectors[2][22], DiskImageMetadata* metadata);

// This function decodes an entire Sony/Twiggy GCR track (all sectors) into decoded format
void decodeSonyTwiggyTrackFromGCR(uint8_t track, GcrSonyTwiggySector GcrSonyTwiggySectors[2][22], DecodedSonyTwiggySector decodedSectors[2][22], DiskImageMetadata* metadata);

// Returns a pointer to the proper Sony/Twiggy interleave table for the given disk image metadata
// The format parameter can come from either diskFormat in the metadata header (useMetadataFormat = true)
// Or from the uint8_t format parameter passed in (useMetadataFormat = false)
__attribute__((optimize("Ofast"))) IRAM_ATTR InterleaveTable getSonyTwiggyInterleaveTable(DiskImageMetadata* metadata, uint8_t format, bool useMetadataFormat);

// Sets a bit in a GCR track buffer at the given bit offset to the given value (0 or 1)
// This way I don't have to consider killing myself after doing this same stupid math a million times in a row in the following functions
__attribute__((optimize("Ofast"))) IRAM_ATTR void setGCRBit(uint8_t* gcrTrackBuffer, uint32_t bitOffset, bool value);

// This function encodes a full Apple II or /// track into GCR format
// Unlike Sony/Twiggy, it encodes into a big flat buffer instead of individual sector structs
// Once again, this is because I'm trying a new strategy for Disk II and /// emulation that I think will be easier and better if I ever do flux images
// This function auto-detects 6-and-2 versus 5-and-3 and encodes accordingly
__attribute__((optimize("Ofast"))) IRAM_ATTR void encodeDiskIITrackToGCR(uint8_t track, uint8_t* decodedTrackBuffer, uint8_t* gcrTrackBuffer, DiskImageMetadata* metadata);

// Returns the next valid GCR byte starting at the given bit offset in the GCR track buffer (including across byte boundaries)
// GCR bytes have to have their MSB set to 1, so this function will keep scanning until it finds a valid GCR byte
// It auto-updates bitOffset to the next bit after the GCR byte once it finds one
// If the offset is out of bounds, it returns 0x00, which is an invalid GCR byte
// If the offset is large enough that it would read past the end of the buffer (like 49997), it reads the in-bounds bits and then wraps around to the buffer start
// If we wrapped past firstSectorPointer, then wrapAround is set to true; it's sticky, so once it's set to true, it stays true until the caller resets it
__attribute__((optimize("Ofast"))) IRAM_ATTR uint8_t getNextGCRByte(uint8_t* gcrTrackBuffer, uint32_t *bitOffset, uint32_t firstSectorPointer, bool *wrapAround);

// Compares then next byteCount valid GCR bytes starting at the given bit offset in the GCR track buffer to the given byte array
// If they're equal, it returns true and updates the bit offset to the next bit after the last GCR byte
// Otherwise it returns false and updates the bit offset to the next GCR byte after the one that we came in on
__attribute__((optimize("Ofast"))) bool compareNextGCRBytes(uint8_t* gcrTrackBuffer, uint32_t *bitOffset, uint32_t firstSectorPointer, bool *wrapAround, const uint8_t* byteArray, uint32_t byteCount);

// And this function does the opposite; it takes the flat Apple II or /// GCR buffer and decodes it into a flat decoded buffer
// Once again, it works for both 6-and-2 and 5-and-3
// It returns the number of sectors it successfully decoded
__attribute__((optimize("Ofast"))) IRAM_ATTR uint32_t decodeDiskIITrackFromGCR(uint8_t track, uint8_t* gcrTrackBuffer, uint8_t* decodedTrackBuffer, DiskImageMetadata* metadata);

// This function takes a track from a NIB image and expands it into a full track buffer for that track
// It returns the size (in bits) of the resulting track
// The reason we need this is because a NIB image doesn't store sync bytes, so we have to reconstruct them before we actually use the track data
__attribute__((optimize("Ofast"))) uint32_t expandNIBTrack(uint8_t* nibTrackBuffer, uint8_t* gcrTrackBuffer, DiskImageMetadata* metadata);

// And this does the reverse; it takes a full track buffer and compresses it into a NIB track for storage in a NIB image
// It returns the number of bytes written to the NIB track buffer
__attribute__((optimize("Ofast"))) uint32_t compressNIBTrack(uint8_t* nibTrackBuffer, uint8_t* gcrTrackBuffer, uint32_t bitCount);