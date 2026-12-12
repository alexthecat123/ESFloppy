#include <Arduino.h>
#include "GCRLib.h"
#include "types.h"

// All the routines related to GCR encoding and decoding for ESFloppy

// Lookup tables for GCR encoding and decoding
// This table converts 6-bit nibbles to 8-bit GCR bytes
extern const uint8_t gcr_6to8[64] = {
    0x96, 0x97, 0x9A, 0x9B, 0x9D, 0x9E, 0x9F, 0xA6,
    0xA7, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF, 0xB2, 0xB3,
    0xB4, 0xB5, 0xB6, 0xB7, 0xB9, 0xBA, 0xBB, 0xBC,
    0xBD, 0xBE, 0xBF, 0xCB, 0xCD, 0xCE, 0xCF, 0xD3,
    0xD6, 0xD7, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE,
    0xDF, 0xE5, 0xE6, 0xE7, 0xE9, 0xEA, 0xEB, 0xEC,
    0xED, 0xEE, 0xEF, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6,
    0xF7, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xFF
};

// And this one converts 8-bit GCR bytes back to 6-bit nibbles
extern const uint8_t gcr_8to6[256] = {
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x01,
    0xFF, 0xFF, 0x02, 0x03, 0xFF, 0x04, 0x05, 0x06,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x07, 0x08,
    0xFF, 0xFF, 0xFF, 0x09, 0x0A, 0x0B, 0x0C, 0x0D,
    0xFF, 0xFF, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13,
    0xFF, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0x1B, 0xFF, 0x1C, 0x1D, 0x1E,
    0xFF, 0xFF, 0xFF, 0x1F, 0xFF, 0xFF, 0x20, 0x21,
    0xFF, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x29, 0x2A, 0x2B,
    0xFF, 0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x32,
    0xFF, 0xFF, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38,
    0xFF, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F
};

// And now the same two tables, but for the 5-and-3 encoding from 13-sector Apple II disks
// This one converts 5-bit nibbles to 8-bit GCR bytes
extern const uint8_t gcr_5to8[32] = {
    0xAB, 0xAD, 0xAE, 0xAF, 0xB5, 0xB6, 0xB7, 0xBA,
    0xBB, 0xBD, 0xBE, 0xBF, 0xD6, 0xD7, 0xDA, 0xDB,
    0xDD, 0xDE, 0xDF, 0xEA, 0xEB, 0xED, 0xEE, 0xEF,
    0xF5, 0xF6, 0xF7, 0xFA, 0xFB, 0xFD, 0xFE, 0xFF
};

// And this one converts 8-bit GCR bytes back to 5-bit nibbles; any invalid GCR bytes convert to 0xFF
extern const uint8_t gcr_8to5[256] = {
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0xFF, 0x01, 0x02, 0x03,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x04, 0x05, 0x06, 0xFF, 0xFF, 0x07, 0x08, 0xFF, 0x09, 0x0A, 0x0B,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x0C, 0x0D, 0xFF, 0xFF, 0x0E, 0x0F, 0xFF, 0x10, 0x11, 0x12,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x13, 0x14, 0xFF, 0x15, 0x16, 0x17,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x18, 0x19, 0x1A, 0xFF, 0xFF, 0x1B, 0x1C, 0xFF, 0x1D, 0x1E, 0x1F
};

// We also need two interleave lookup tables for Sony/Twiggy, one for 2:1 interleave and one for 4:1 interleave
// The DC42 format technically supports other interleave factors too, but I've never seen them used
// So anything that's not 1:1, 2:1, or 4:1 will just be treated as 2:1
// These interleave tables have to be valid for all the track sizes, both Twiggy and Sony
// Each table is indexed like table[sectorsPerTrack][slot] where sectorsPerTrack is the number of sectors on the current track and slot is the physical slot number (0-21) that we're trying to find the logical sector for
// A little convenience here: Sony drives go from 8-12 sectors, and the Twiggy drives go from 15-22 sectors, so we can actually use the same table for both since there's no overlap
// That leaves rows 0-7, 13 and 14 with nothing to describe, so they're filled with all 0xFF's
#define INTERLEAVE_NONE {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}

extern uint8_t interleave2to1SonyTwiggy[23][22] = {
    INTERLEAVE_NONE, // 0 sectors/track (unused)
    INTERLEAVE_NONE, // 1 sector/track (unused)
    INTERLEAVE_NONE, // 2 sectors/track (unused)
    INTERLEAVE_NONE, // 3 sectors/track (unused)
    INTERLEAVE_NONE, // 4 sectors/track (unused)
    INTERLEAVE_NONE, // 5 sectors/track (unused)
    INTERLEAVE_NONE, // 6 sectors/track (unused)
    INTERLEAVE_NONE, // 7 sectors/track (unused)
    {   0,    4,    1,    5,    2,    6,    3,    7, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 8 sectors/track (Sony tracks 64-79)
    {   0,    5,    1,    6,    2,    7,    3,    8,    4, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 9 sectors/track (Sony tracks 48-63)
    {   0,    5,    1,    6,    2,    7,    3,    8,    4,    9, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 10 sectors/track (Sony tracks 32-47)
    {   0,    6,    1,    7,    2,    8,    3,    9,    4,   10,    5, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 11 sectors/track (Sony tracks 16-31)
    {   0,    6,    1,    7,    2,    8,    3,    9,    4,   10,    5,   11, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 12 sectors/track (Sony tracks 0-15)
    INTERLEAVE_NONE, // 13 sectors/track (unused)
    INTERLEAVE_NONE, // 14 sectors/track (unused)
    {   0,    8,    1,    9,    2,   10,    3,   11,    4,   12,    5,   13,    6,   14,    7, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 15 sectors/track (Twiggy tracks 42-45)
    {   0,    8,    1,    9,    2,   10,    3,   11,    4,   12,    5,   13,    6,   14,    7,   15, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 16 sectors/track (Twiggy tracks 35-41)
    {   0,    9,    1,   10,    2,   11,    3,   12,    4,   13,    5,   14,    6,   15,    7,   16,    8, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 17 sectors/track (Twiggy tracks 29-34)
    {   0,    9,    1,   10,    2,   11,    3,   12,    4,   13,    5,   14,    6,   15,    7,   16,    8,   17, 0xFF, 0xFF, 0xFF, 0xFF}, // 18 sectors/track (Twiggy tracks 23-28)
    {   0,   10,    1,   11,    2,   12,    3,   13,    4,   14,    5,   15,    6,   16,    7,   17,    8,   18,    9, 0xFF, 0xFF, 0xFF}, // 19 sectors/track (Twiggy tracks 17-22)
    {   0,   10,    1,   11,    2,   12,    3,   13,    4,   14,    5,   15,    6,   16,    7,   17,    8,   18,    9,   19, 0xFF, 0xFF}, // 20 sectors/track (Twiggy tracks 11-16)
    {   0,   11,    1,   12,    2,   13,    3,   14,    4,   15,    5,   16,    6,   17,    7,   18,    8,   19,    9,   20,   10, 0xFF}, // 21 sectors/track (Twiggy tracks 4-10)
    {   0,   11,    1,   12,    2,   13,    3,   14,    4,   15,    5,   16,    6,   17,    7,   18,    8,   19,    9,   20,   10,   21}, // 22 sectors/track (Twiggy tracks 0-3)
};

// Same idea for 4:1 interleave
extern uint8_t interleave4to1SonyTwiggy[23][22] = {
    INTERLEAVE_NONE, // 0 sectors/track (unused)
    INTERLEAVE_NONE, // 1 sector/track (unused)
    INTERLEAVE_NONE, // 2 sectors/track (unused)
    INTERLEAVE_NONE, // 3 sectors/track (unused)
    INTERLEAVE_NONE, // 4 sectors/track (unused)
    INTERLEAVE_NONE, // 5 sectors/track (unused)
    INTERLEAVE_NONE, // 6 sectors/track (unused)
    INTERLEAVE_NONE, // 7 sectors/track (unused)
    {   0,    2,    4,    6,    1,    3,    5,    7, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 8 sectors/track (Sony tracks 64-79)
    {   0,    7,    5,    3,    1,    8,    6,    4,    2, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 9 sectors/track (Sony tracks 48-63)
    {   0,    5,    3,    8,    1,    6,    4,    9,    2,    7, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 10 sectors/track (Sony tracks 32-47)
    {   0,    3,    6,    9,    1,    4,    7,   10,    2,    5,    8, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 11 sectors/track (Sony tracks 16-31)
    {   0,    3,    6,    9,    1,    4,    7,   10,    2,    5,    8,   11, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 12 sectors/track (Sony tracks 0-15)
    INTERLEAVE_NONE, // 13 sectors/track (unused)
    INTERLEAVE_NONE, // 14 sectors/track (unused)
    {   0,    4,    8,   12,    1,    5,    9,   13,    2,    6,   10,   14,    3,    7,   11, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 15 sectors/track (Twiggy tracks 42-45)
    {   0,    4,    8,   12,    1,    5,    9,   13,    2,    6,   10,   14,    3,    7,   11,   15, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 16 sectors/track (Twiggy tracks 35-41)
    {   0,   13,    9,    5,    1,   14,   10,    6,    2,   15,   11,    7,    3,   16,   12,    8,    4, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 17 sectors/track (Twiggy tracks 29-34)
    {   0,    9,    5,   14,    1,   10,    6,   15,    2,   11,    7,   16,    3,   12,    8,   17,    4,   13, 0xFF, 0xFF, 0xFF, 0xFF}, // 18 sectors/track (Twiggy tracks 23-28)
    {   0,    5,   10,   15,    1,    6,   11,   16,    2,    7,   12,   17,    3,    8,   13,   18,    4,    9,   14, 0xFF, 0xFF, 0xFF}, // 19 sectors/track (Twiggy tracks 17-22)
    {   0,    5,   10,   15,    1,    6,   11,   16,    2,    7,   12,   17,    3,    8,   13,   18,    4,    9,   14,   19, 0xFF, 0xFF}, // 20 sectors/track (Twiggy tracks 11-16)
    {   0,   16,   11,    6,    1,   17,   12,    7,    2,   18,   13,    8,    3,   19,   14,    9,    4,   20,   15,   10,    5, 0xFF}, // 21 sectors/track (Twiggy tracks 4-10)
    {   0,   11,    6,   17,    1,   12,    7,   18,    2,   13,    8,   19,    3,   14,    9,   20,    4,   15,   10,   21,    5,   16}, // 22 sectors/track (Twiggy tracks 0-3)
};

// We'll also make a straight-through mapping for 1:1 just so that getSonyTwiggyInterleaveTable() can return a valid pointer for it
extern uint8_t interleave1to1SonyTwiggy[23][22] = {
    INTERLEAVE_NONE, // 0 sectors/track (unused)
    INTERLEAVE_NONE, // 1 sector/track (unused)
    INTERLEAVE_NONE, // 2 sectors/track (unused)
    INTERLEAVE_NONE, // 3 sectors/track (unused)
    INTERLEAVE_NONE, // 4 sectors/track (unused)
    INTERLEAVE_NONE, // 5 sectors/track (unused)
    INTERLEAVE_NONE, // 6 sectors/track (unused)
    INTERLEAVE_NONE, // 7 sectors/track (unused)
    {   0,    1,    2,    3,    4,    5,    6,    7, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 8 sectors/track (Sony tracks 64-79)
    {   0,    1,    2,    3,    4,    5,    6,    7,    8, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 9 sectors/track (Sony tracks 48-63)
    {   0,    1,    2,    3,    4,    5,    6,    7,    8,    9, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 10 sectors/track (Sony tracks 32-47)
    {   0,    1,    2,    3,    4,    5,    6,    7,    8,    9,   10, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 11 sectors/track (Sony tracks 16-31)
    {   0,    1,    2,    3,    4,    5,    6,    7,    8,    9,   10,   11, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 12 sectors/track (Sony tracks 0-15)
    INTERLEAVE_NONE, // 13 sectors/track (unused)
    INTERLEAVE_NONE, // 14 sectors/track (unused)
    {   0,    1,    2,    3,    4,    5,    6,    7,    8,    9,   10,   11,   12,   13,   14, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 15 sectors/track (Twiggy tracks 42-45)
    {   0,    1,    2,    3,    4,    5,    6,    7,    8,    9,   10,   11,   12,   13,   14,   15, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 16 sectors/track (Twiggy tracks 35-41)
    {   0,    1,    2,    3,    4,    5,    6,    7,    8,    9,   10,   11,   12,   13,   14,   15,   16, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, // 17 sectors/track (Twiggy tracks 29-34)
    {   0,    1,    2,    3,    4,    5,    6,    7,    8,    9,   10,   11,   12,   13,   14,   15,   16,   17, 0xFF, 0xFF, 0xFF, 0xFF}, // 18 sectors/track (Twiggy tracks 23-28)
    {   0,    1,    2,    3,    4,    5,    6,    7,    8,    9,   10,   11,   12,   13,   14,   15,   16,   17,   18, 0xFF, 0xFF, 0xFF}, // 19 sectors/track (Twiggy tracks 17-22)
    {   0,    1,    2,    3,    4,    5,    6,    7,    8,    9,   10,   11,   12,   13,   14,   15,   16,   17,   18,   19, 0xFF, 0xFF}, // 20 sectors/track (Twiggy tracks 11-16)
    {   0,    1,    2,    3,    4,    5,    6,    7,    8,    9,   10,   11,   12,   13,   14,   15,   16,   17,   18,   19,   20, 0xFF}, // 21 sectors/track (Twiggy tracks 4-10)
    {   0,    1,    2,    3,    4,    5,    6,    7,    8,    9,   10,   11,   12,   13,   14,   15,   16,   17,   18,   19,   20,   21}, // 22 sectors/track (Twiggy tracks 0-3)
};

// The interleave table for Disk II 5-and-3 encoded 13-sector disks
uint32_t interleave5and3[13] = {0, 10, 7, 4, 1, 11, 8, 5, 2, 12, 9, 6, 3};

// Here are the header and data prologues and epilogues for Disk II and ///, for both 6-and-2 and 5-and-3
const uint8_t headerPrologue6and2[3] = {0xD5, 0xAA, 0x96};
const uint8_t headerPrologue5and3[3] = {0xD5, 0xAA, 0xB5};
const uint8_t headerEpilogue[3] = {0xDE, 0xAA, 0xEB};
const uint8_t dataPrologue[3] = {0xD5, 0xAA, 0xAD};
const uint8_t dataEpilogue[3] = {0xDE, 0xAA, 0xEB};

// This function takes a decoded Sony/Twiggy sector and encodes it into GCR format
void encodeSonyTwiggySector(DecodedSonyTwiggySector* decoded, GcrSonyTwiggySector* gcr, DiskImageMetadata* metadata) {
    // First let's fill in the header fields, making sure to GCR-encode each one along the way
    uint8_t loTrack = decoded->track & 0x3F; // Low 6 bits of track (which is the full track number for Twiggy drives)
    uint8_t sectorNum = decoded->sector & 0x3F; // Sector number gets pulled straight over, with a mask to keep it within 6 bits
    // hiTrackSide differs depending on whether this is a Sony or Twiggy drive
    // For Sony drives, the high track bit is in bit 0, side is in bit 5
    // For Twiggies, the side is in bit 0 and everything else is 0
    uint8_t hiTrackSide = metadata->driveType == DriveTwiggy ? ((decoded->side & 0x01) << 0) : (((decoded->track & 0x40) >> 6) | ((decoded->side & 0x01) << 5));
    uint8_t format = decoded->format & 0x3F; // Format byte gets pulled straight over; just isolate the low 6 bits to fit with GCR
    gcr->loTrack = gcr_6to8[loTrack]; // Low 6 bits of track
    gcr->sector = gcr_6to8[sectorNum]; // Sector number gets pulled straight over
    gcr->hiTrackSide = gcr_6to8[hiTrackSide]; // High track and/or side depending on drive type
    gcr->format = gcr_6to8[format]; // Format byte gets pulled straight over too
    // Simple XOR checksum of the header fields; compute the checksum of the raw (non-GCR) values and then encode it as GCR
    gcr->headerChecksum = gcr_6to8[loTrack ^ sectorNum ^ hiTrackSide ^ format];
    // Now onto the data stuff; starting with the sector number again
    gcr->sector_again = gcr_6to8[sectorNum];
    // Time for the hard part: encoding the 524 bytes of decoded data into 699 bytes of GCR data
    // It sounds easy enough, just with some annoying bit manipulations, but no, Apple makes it hard on us
    // We have to do this dumb algorithm that calculates a checksum along the way and modifies the data according to it
    // So the data written to the disk isn't just a straight GCR encoding of the decoded data; it's a weird modified version of it
    // We process the decoded data in chunks of 3 bytes at a time; each 3-byte chunk becomes 4 GCR bytes
    // Since 524 isn't divisible by 3, the last chunk is only 2 bytes and so we set the final byte to 0
    uint16_t csumA = 0, csumB = 0;
    uint8_t csumC = 0;
    uint8_t carry;
    uint8_t byteA, byteB, byteC;
    uint8_t nibl1, nibl2, nibl3, nibl4;
    uint16_t i = 0; // Index for the decoded data array
    uint16_t j = 0; // Index for the GCR data array
    while (i < 522) { // Process the first 522 bytes (174 chunks of 3 bytes)
        byteA = decoded->data[i++];
        byteB = decoded->data[i++];
        byteC = decoded->data[i++];
        csumC = (csumC << 1) | (csumC >> 7); // Rotate csumC left by 1
        carry = csumC & 0x01; // Get the low (carry) bit of csumC
        csumA = csumA + byteA + carry; // Add byteA and carry to csumA
        carry = csumA & 0x100 ? 1 : 0; // Get the carry bit of csumA
        csumA = csumA & 0xFF; // And mask csumA to 8 bits to remove the carry
        byteA = byteA ^ csumC; // And then XOR byteA with csumC
        csumB = csumB + byteB + carry; // Add byteB and carry to csumB
        carry = csumB & 0x100 ? 1 : 0; // Get the carry bit of csumB
        csumB = csumB & 0xFF; // Mask csumB to 8 bits
        byteB = byteB ^ csumA; // XOR byteB with csumA
        csumC = csumC + byteC + carry; // Add byteC and carry to csumC
        byteC = byteC ^ csumB; // XOR byteC with csumB
        // Now we can GCR-encode the modified bytes
        // The first nibble is the high 2 bits of byteA, the high 2 bits of byteB, and the high 2 bits of byteC
        // A7 A6 B7 B6 C7 C6
        nibl1 = ((byteA & 0xC0) >> 2) | ((byteB & 0xC0) >> 4) | ((byteC & 0xC0) >> 6);
        // The next three nibbles are just the low 6 bits of each byte
        // A5 A4 A3 A2 A1 A0
        nibl2 = byteA & 0x3F;
        // B5 B4 B3 B2 B1 B0
        nibl3 = byteB & 0x3F;
        // C5 C4 C3 C2 C1 C0
        nibl4 = byteC & 0x3F;
        // Now write the GCR bytes to the output data array
        gcr->data[j++] = gcr_6to8[nibl1];
        gcr->data[j++] = gcr_6to8[nibl2];
        gcr->data[j++] = gcr_6to8[nibl3];
        gcr->data[j++] = gcr_6to8[nibl4];
    }
    // Now we have 2 bytes left to process (byte 522 and byte 523)
    byteA = decoded->data[i++]; // Grab A and B as usual
    byteB = decoded->data[i++];
    byteC = 0; // But set C to 0 since we don't have a third byte
    csumC = (csumC << 1) | (csumC >> 7); // Rotate csumC left by 1
    carry = csumC & 0x01; // Get the low (carry) bit of csumC
    csumA = csumA + byteA + carry; // Add byteA and carry to csumA
    carry = csumA & 0x100 ? 1 : 0; // Get the carry bit of csumA
    csumA = csumA & 0xFF; // And mask csumA to 8 bits to remove the carry
    byteA = byteA ^ csumC; // And then XOR byteA with csumC
    csumB = csumB + byteB + carry; // Add byteB and carry to csumB
    carry = csumB & 0x100 ? 1 : 0; // Get the carry bit of csumB
    csumB = csumB & 0xFF; // Mask csumB to 8 bits
    byteB = byteB ^ csumA; // XOR byteB with csumA
    // No byteC or csumC since there isn't a third byte on this last chunk, so we can skip that part
    // Formulate the nibbles just as before, but skip anything C-related
    nibl1 = ((byteA & 0xC0) >> 2) | ((byteB & 0xC0) >> 4);
    // The next three nibbles are just the low 6 bits of each byte
    // A5 A4 A3 A2 A1 A0
    nibl2 = byteA & 0x3F;
    // B5 B4 B3 B2 B1 B0
    nibl3 = byteB & 0x3F;
    // Now write the GCR bytes to the output data array, but once again skip C (nibl4)
    gcr->data[j++] = gcr_6to8[nibl1];
    gcr->data[j++] = gcr_6to8[nibl2];
    gcr->data[j++] = gcr_6to8[nibl3];
    // Don't forget to fill in the data checksum at the end
    // It gets split into 4 GCR nybbles of course, and is encoded just like the data
    nibl1 = ((csumA & 0xC0) >> 2) | ((csumB & 0xC0) >> 4) | ((csumC & 0xC0) >> 6);
    nibl2 = csumA & 0x3F;
    nibl3 = csumB & 0x3F;
    nibl4 = csumC & 0x3F;
    gcr->dataChecksum[0] = gcr_6to8[nibl1];
    gcr->dataChecksum[1] = gcr_6to8[nibl2];
    gcr->dataChecksum[2] = gcr_6to8[nibl3];
    gcr->dataChecksum[3] = gcr_6to8[nibl4];
}

bool decodeSonyTwiggySector(GcrSonyTwiggySector* gcr, DecodedSonyTwiggySector* decoded, DiskImageMetadata* metadata) {
    // Make a backup copy of the current contents of decoded so we can restore it if the sector we're decoding now is invalid
    DecodedSonyTwiggySector backup;
    memcpy(&backup, decoded, sizeof(DecodedSonyTwiggySector));
    // Decoding is (obviously) just the reverse of encoding; first do the header
    bool sectorValid = true; // Assume the sector is valid until we find a problem
    // Reconstruct the track number from the low and high bits (Sony) or just the low bits (Twiggy), decoding the GCR along the way
    decoded->track = metadata->driveType == DriveTwiggy ? (gcr_8to6[gcr->loTrack]) : (gcr_8to6[gcr->loTrack] | ((gcr_8to6[gcr->hiTrackSide] & 0x01) << 6));
    // The sector comes straight over
    decoded->sector = gcr_8to6[gcr->sector];
    // The side is in bit 0 (Twiggy) or bit 5 (Sony) of hiTrackSide depending on the drive type
    decoded->side = metadata->driveType == DriveTwiggy ? (gcr_8to6[gcr->hiTrackSide] & 0x01) : ((gcr_8to6[gcr->hiTrackSide] & 0x20) >> 5);
    // And the format byte comes straight over too
    decoded->format = gcr_8to6[gcr->format];
    // Now check the header checksum; it should be the XOR of the other header fields
    if (gcr_8to6[gcr->headerChecksum] != (gcr_8to6[gcr->loTrack] ^ gcr_8to6[gcr->sector] ^ gcr_8to6[gcr->hiTrackSide] ^ gcr_8to6[gcr->format])) {
        sectorValid = false; // If not, then the header is invalid and we should mark the sector as bad
    }
    // Also check to make sure that all of the header fields are valid GCR bytes; if any of them are bigger than 6 bits, then they aren't
    if ((gcr_8to6[gcr->loTrack] | gcr_8to6[gcr->sector] | gcr_8to6[gcr->hiTrackSide] | gcr_8to6[gcr->format] | gcr_8to6[gcr->headerChecksum]) & 0xC0) {
        sectorValid = false;
    }
    // Also make sure that sector_again is the same as sector; sector_again isn't covered by the checksum
    if (decoded->sector != gcr_8to6[gcr->sector_again]) {
        sectorValid = false; // If not, then we're once again invalid
    }
    // Now we've got to do the stupid data decoding algorithm
    uint16_t csumA = 0, csumB = 0;
    uint8_t csumC = 0;
    uint8_t carry;
    uint8_t byteA, byteB, byteC;
    uint8_t nibl1, nibl2, nibl3, nibl4;
    uint8_t badNibls = 0; // Allows us to see if any of the data nibbles are invalid GCR bytes
    uint16_t i = 0; // Index for the GCR data array
    uint16_t j = 0; // Index for the decoded data array
    // Now we can start decoding the data itself
    while (j < 522) { // Process the first 522 bytes (174 chunks of 3 bytes)
        // First read 4 GCR bytes and convert them back to nibbles
        nibl1 = gcr_8to6[gcr->data[i++]];
        nibl2 = gcr_8to6[gcr->data[i++]];
        nibl3 = gcr_8to6[gcr->data[i++]];
        nibl4 = gcr_8to6[gcr->data[i++]];
        badNibls |= nibl1 | nibl2 | nibl3 | nibl4; // If any of the nibbles are invalid GCR bytes, then the high 2 bits of badNibls will be set
        // Now reconstruct the bytes from those nibbles; grab the high 2 bits from nibl1 and the low 6 bits from nibl2, nibl3, and nibl4
        byteA = ((nibl1 & 0x30) << 2) | (nibl2 & 0x3F);
        byteB = ((nibl1 & 0x0C) << 4) | (nibl3 & 0x3F);
        byteC = ((nibl1 & 0x03) << 6) | (nibl4 & 0x3F);
        // Now we have to undo the modifications made during encoding
        csumC = (csumC << 1) | (csumC >> 7); // Rotate csumC left by 1
        carry = csumC & 0x01; // Get the low (carry) bit of csumC
        byteA = byteA ^ csumC; // XOR byteA with csumC
        csumA = csumA + byteA + carry; // Add byteA and carry to csumA
        carry = csumA & 0x100 ? 1 : 0; // Get the carry bit of csumA
        csumA = csumA & 0xFF; // And mask csumA to 8 bits to remove the carry
        byteB = byteB ^ csumA; // XOR byteB with csumA
        csumB = csumB + byteB + carry; // Add byteB and carry to csumB
        carry = csumB & 0x100 ? 1 : 0; // Get the carry bit of csumB
        csumB = csumB & 0xFF; // And mask csumB to 8 bits to remove the carry
        byteC = byteC ^ csumB; // XOR byteC with csumB
        csumC = csumC + byteC + carry; // Add byteC and carry to csumC
        // Now write the decoded bytes to the output data array
        decoded->data[j++] = byteA;
        decoded->data[j++] = byteB;
        decoded->data[j++] = byteC;
    }
    // Now we have 2 bytes left to process (byte 522 and byte 523)
    // Do the same thing as before, but make anything C-related zero
    nibl1 = gcr_8to6[gcr->data[i++]];
    nibl2 = gcr_8to6[gcr->data[i++]];
    nibl3 = gcr_8to6[gcr->data[i++]];
    // Reconstruct bytes A and B
    byteA = ((nibl1 & 0x30) << 2) | (nibl2 & 0x3F);
    byteB = ((nibl1 & 0x0C) << 4) | (nibl3 & 0x3F);
    // Undo the modifications made during encoding
    // No byteC or csumC since there isn't a third byte on this last chunk, so we can skip that part
    csumC = (csumC << 1) | (csumC >> 7); // Rotate csumC left by 1
    carry = csumC & 0x01; // Get the low (carry) bit of csumC
    byteA = byteA ^ csumC; // XOR byteA with csumC
    csumA = csumA + byteA + carry; // Add byteA and carry to csumA
    carry = csumA & 0x100 ? 1 : 0; // Get the carry bit of csumA
    csumA = csumA & 0xFF; // And mask csumA to 8 bits to remove the carry
    byteB = byteB ^ csumA; // XOR byteB with csumA
    csumB = csumB + byteB + carry; // Add byteB and carry to csumB
    csumB = csumB & 0xFF; // And mask csumB to 8 bits to remove the carry
    // Now write the decoded bytes to the output data array
    decoded->data[j++] = byteA;
    decoded->data[j++] = byteB;

    // Finally, check the data checksum for validity
    nibl1 = gcr_8to6[gcr->dataChecksum[0]]; // Get the 4 GCR nibbles of the data checksum and convert them back to 6-bit values
    nibl2 = gcr_8to6[gcr->dataChecksum[1]];
    nibl3 = gcr_8to6[gcr->dataChecksum[2]];
    nibl4 = gcr_8to6[gcr->dataChecksum[3]];
    badNibls |= nibl1 | nibl2 | nibl3 | nibl4; // If any of the nibbles are invalid GCR bytes, then the high 2 bits of badNibls will be set
    uint8_t storedCsumA = ((nibl1 & 0x30) << 2) | (nibl2 & 0x3F); // Now build the stored checksums from the nibbles
    uint8_t storedCsumB = ((nibl1 & 0x0C) << 4) | (nibl3 & 0x3F);
    uint8_t storedCsumC = ((nibl1 & 0x03) << 6) | (nibl4 & 0x3F);
    if ((badNibls & 0xC0) || storedCsumA != csumA || storedCsumB != csumB || storedCsumC != csumC) {
        sectorValid = false; // If any of the data nibbles are invalid GCR bytes, or if the checksums don't match, then the data is invalid
    }
    // If the sector was invalid, restore the backup copy of the decoded sector and return false
    if (!sectorValid) {
        memcpy(decoded, &backup, sizeof(DecodedSonyTwiggySector));
        return false;
    }
    return true; // Otherwise return true
}

// This function encodes an entire decoded Sony/Twiggytrack (all sectors) into GCR format
// It takes the track number (or carriage position for Twiggy) and a pointer to an array of DecodedSonyTwiggySector structs as input
// And outputs an array of GcrSonyTwiggySector structs
void encodeSonyTwiggyTrackToGCR(uint8_t track, DecodedSonyTwiggySector decodedSectors[2][22], GcrSonyTwiggySector GcrSonyTwiggySectors[2][22], DiskImageMetadata* metadata) {
    // Start by making sure that the track provided to us is in bounds for our given drive type; just return if not
    if (metadata->driveType == Drive400 || metadata->driveType == Drive800) {
        // So that's 0-79 on Sony
        if (track > 79) {
            return;
        }
    } else {
        // And 0-45 on Twiggy
        if (track > 45) {
            return;
        }
    }
    
    // Next we need to figure out how many sectors are on this track
    uint32_t sectorCount[2] = {0, 0};
    if (metadata->driveType == Drive400 || metadata->driveType == Drive800) {
        // For Sony, this is really easy; both sides have the same number of sectors
        sectorCount[0] = sectorsPerTrackSony[track];
        sectorCount[1] = sectorCount[0];
    } else {
        // For Twiggy, we have to check each side separately since they have different numbers of sectors thanks to the offset heads
        sectorCount[0] = sectorsPerTrackTwiggy[45 - track]; // Side 0 is 45 - the carriage position
        sectorCount[1] = sectorsPerTrackTwiggy[track]; // And side 1 is just the carriage position
    }
    // Now encode each sector into GCR format and put it in the output array
    // If it's a double-sided disk (Twiggy or 800K), we have to do both sides
    if ((metadata->driveType == DriveTwiggy) || (metadata->driveType == Drive800)) {
        // Check which interleave table to use; this gets really annoying to do over and over again
        // So just call the getSonyTwiggyInterleaveTable function to get the proper one for this drive type and sector format byte
        // The false tells it to use the decodedSectors format byte instead of the metadata one
        InterleaveTable interleaveTable = getSonyTwiggyInterleaveTable(metadata, decodedSectors[0][0].format, false);
        for(int i = 0; i < 2; i++) {
            // And now loop over every sector and every side and encode them into GCR using that interleave table
            // Make sure to also pick the proper sectorCount for each side since this matters for Twiggy
            for (int j = 0; j < sectorCount[i]; j++) {
                encodeSonyTwiggySector(&decodedSectors[i][interleaveTable[sectorCount[i]][j]], &GcrSonyTwiggySectors[i][j], metadata);
            }
        }
    }
    // Otherwise it's a single-sided disk, so only put actual data on side 0
    // No need to do the Sony vs Twiggy check here since we already know it's single-sided and Twiggies are double-sided
    else {
        InterleaveTable interleaveTable = getSonyTwiggyInterleaveTable(metadata, decodedSectors[0][0].format, false);
        for (int i = 0; i < sectorCount[0]; i++) {
            encodeSonyTwiggySector(&decodedSectors[0][interleaveTable[sectorCount[0]][i]], &GcrSonyTwiggySectors[0][i], metadata);
        }
        // This doesn't mean that our work is over though; we need to fill side 1 with empty sectors
        // The reason we need to do this is really stupid; the Lisa 800K disk ROM will try and format both sides of a disk regardless of whether it's 400K/800K
        // So when it goes to do the verify pass, it expects to find fresh empty sectors on side 1, and will fail if not
        // So on a 400K disk, we need to spoof fake empty sectors on side 1 so that the verify pass will succeed
        // This is the only time where the floppy controller will actually use side 1 of a 400K disk (unless an OS totally killed itself or something), so no need to worry about any other cases
        for (int i = 0; i < sectorCount[1]; i++) {
            // Iterate through all of the sectors on side 1 and start by constructing their headers
            // The headers are the same as the corresponding sectors on side 0, except the side bit is set to 1
            // And of course this also means that we need to recompute the header checksum
            GcrSonyTwiggySectors[1][i].loTrack = GcrSonyTwiggySectors[0][i].loTrack;
            GcrSonyTwiggySectors[1][i].sector = GcrSonyTwiggySectors[0][i].sector;
            GcrSonyTwiggySectors[1][i].hiTrackSide = gcr_6to8[(gcr_8to6[GcrSonyTwiggySectors[0][i].hiTrackSide] | 0x20)]; // Set the side bit to 1
            GcrSonyTwiggySectors[1][i].format = GcrSonyTwiggySectors[0][i].format;
            GcrSonyTwiggySectors[1][i].headerChecksum = gcr_6to8[gcr_8to6[GcrSonyTwiggySectors[1][i].loTrack] ^ gcr_8to6[GcrSonyTwiggySectors[1][i].sector] ^ gcr_8to6[GcrSonyTwiggySectors[1][i].hiTrackSide] ^ gcr_8to6[GcrSonyTwiggySectors[1][i].format]]; // Recompute the header checksum with the side bit set to 1
            GcrSonyTwiggySectors[1][i].sector_again = GcrSonyTwiggySectors[0][i].sector_again;
            // Now fill the data and data checksum portion of the sector with whatever was on side 0
            // In the format case, this will be all 0's, and that's the only case we care about
            memcpy(GcrSonyTwiggySectors[1][i].data, GcrSonyTwiggySectors[0][i].data, sizeof(GcrSonyTwiggySectors[0][i].data));
            memcpy(GcrSonyTwiggySectors[1][i].dataChecksum, GcrSonyTwiggySectors[0][i].dataChecksum, sizeof(GcrSonyTwiggySectors[0][i].dataChecksum));
        }
    }

    // One additional nuance here in the Twiggy case
    // All Twiggy tracks have a sequence of "timing bytes" (0xA9) right before the header prologue
    // But ONLY on logical sector 0 of each track
    // The easiest way to handle this is to just check for Twiggy, and then just replace the last 10 sync bytes with A9's if so
    if (metadata->driveType == DriveTwiggy) {
        // First, get a pointer to 10 bytes before the header prologue of sector 0, ensuring that we use logical not physical sector 0
        InterleaveTable interleaveTable = getSonyTwiggyInterleaveTable(metadata, gcr_8to6[GcrSonyTwiggySectors[0][0].format], false);
        // Find the proper physical slot that holds logical sector 0 the same way that we do in fluxRW.cpp
        uint32_t slot = 0;
        for (uint32_t i = 0; i < sectorCount[0]; i++) {
            if (interleaveTable[sectorCount[0]][i] == 0) {
                slot = i;
                break;
            }
        }
        uint8_t* timingBytes = GcrSonyTwiggySectors[0][slot].headerPrologue - 10;
        for (int i = 0; i < 10; i++) {
            timingBytes[i] = 0xA9; // And replace all 10 of them with A9's
        }
        // Now repeat for side 1 as well
        for (uint32_t i = 0; i < sectorCount[1]; i++) {
            if (interleaveTable[sectorCount[1]][i] == 0) {
                slot = i;
                break;
            }
        }
        timingBytes = GcrSonyTwiggySectors[1][slot].headerPrologue - 10;
        for (int i = 0; i < 10; i++) {
            timingBytes[i] = 0xA9;
        }
    }
}

// This function decodes an entire Sony/Twiggy GCR track (all sectors) into decoded format
void decodeSonyTwiggyTrackFromGCR(uint8_t track, GcrSonyTwiggySector GcrSonyTwiggySectors[2][22], DecodedSonyTwiggySector decodedSectors[2][22], DiskImageMetadata* metadata) {
    // Same as with encodeSonyTwiggyTrackToGCR, start by making sure that track is in bounds
    if (metadata->driveType == Drive400 || metadata->driveType == Drive800) {
        // So that's 0-79 on Sony
        if (track > 79) {
            return;
        }
    } else {
        // And 0-45 on Twiggy
        if (track > 45) {
            return;
        }
    }

    // Now figure out how many sectors are on each side of this track
    uint32_t sectorCount[2] = {0, 0};
    if (metadata->driveType == Drive400 || metadata->driveType == Drive800) {
        // Both sides have the same number of sectors on Sony
        sectorCount[0] = sectorsPerTrackSony[track];
        sectorCount[1] = sectorCount[0];
    } else {
        // Each side has a different number of sectors on Twiggy
        sectorCount[0] = sectorsPerTrackTwiggy[45 - track];
        sectorCount[1] = sectorsPerTrackTwiggy[track];
    }
    // Now decode each sector from GCR format into decoded format
    // If it's a double-sided disk (Twiggy/800K Sony), we have to do both sides
    if (metadata->driveType == DriveTwiggy || metadata->driveType == Drive800) {
        // As in encodeSonyTwiggyTrackToGCR, use getSonyTwiggyInterleaveTable to figure out which interleave table to use for this sector
        // Use the format from GcrSonyTwiggySectors instead of decodedSectors since GcrSonyTwiggySectors might have been modified by a format op from the Lisa
        // And this change won't have been committed to decodedSectors yet
        InterleaveTable interleaveTable = getSonyTwiggyInterleaveTable(metadata, gcr_8to6[GcrSonyTwiggySectors[0][0].format], false);
        for(int i = 0; i < 2; i++) {
            for (int j = 0; j < sectorCount[i]; j++) {
                // And decode the sector accordingly, using the proper side of sectorCount
                decodeSonyTwiggySector(&GcrSonyTwiggySectors[i][j], &decodedSectors[i][interleaveTable[sectorCount[i]][j]], metadata);
            }
        }
    }
    // Otherwise it's a single-sided disk, so just do side 0
    // As with encoding, no need to do the Twiggy vs Sony check here since Twiggies can't be single-sided
    else {
        InterleaveTable interleaveTable = getSonyTwiggyInterleaveTable(metadata, gcr_8to6[GcrSonyTwiggySectors[0][0].format], false);
        for (int i = 0; i < sectorCount[0]; i++) {
            decodeSonyTwiggySector(&GcrSonyTwiggySectors[0][i], &decodedSectors[0][interleaveTable[sectorCount[0]][i]], metadata);
        }
    }
}

// Returns a pointer to the proper Sony/Twiggy interleave table for the given disk image metadata
// The format parameter can come from either diskFormat in the metadata header (useMetadataFormat = true)
// Or from the uint8_t format parameter passed in (useMetadataFormat = false)
__attribute__((optimize("Ofast"))) IRAM_ATTR InterleaveTable getSonyTwiggyInterleaveTable(DiskImageMetadata* metadata, uint8_t format, bool useMetadataFormat) {
    // For Sony drives, we can check the format byte to directly determine the interleave
    // But for Twiggies, it's never given anywhere and so we kind of just have to guess
    // I'm going to assume 2:1 interleave for Twiggy on Mac/Lisa and 4:1 on Apple II and Apple ///
    // I can confirm that 2:1 is correct for the Lisa at the very least, but I have no clue about the others
    uint8_t formatByte = useMetadataFormat ? metadata->header.diskFormat : format;
    // First, handle the Twiggy case
    if (metadata->driveType == DriveTwiggy) {
        if ((formatByte & 0x3F) == 0x00) {
            return interleave4to1SonyTwiggy; // For Apple II and Apple ///, assume 4:1 interleave
        }
        // For all other cases (Lisa, Mac, and unknown), use 2:1 interleave
        return interleave2to1SonyTwiggy;
    }
    if (metadata->driveType == Drive400 || metadata->driveType == Drive800) {
        // For Sony drives, we can use the format byte to determine the interleave directly
        if ((formatByte & 0x1F) == 0x04) {
            return interleave4to1SonyTwiggy; // Format byte of 0x04 indicates 4:1 interleave
        } else if ((formatByte & 0x1F) == 0x01) {
            return interleave1to1SonyTwiggy; // Format byte of 0x01 indicates 1:1 interleave
        } else {
            return interleave2to1SonyTwiggy; // All other format bytes indicate 2:1 interleave
        }
    }
    return interleave2to1SonyTwiggy; // Default to 2:1 interleave for any other drive types, although we should never end up here
}

// Sets a bit in a GCR track buffer at the given bit offset to the given value (0 or 1)
// This way I don't have to consider killing myself after doing this same stupid math a million times in a row in the following functions
__attribute__((optimize("Ofast"))) IRAM_ATTR void setGCRBit(uint8_t* gcrTrackBuffer, uint32_t bitOffset, bool value) {
    if (bitOffset >= DISK_II_MAX_TRACK_BITS) {
        return; // If we're out of bounds of the track buffer, just return
    }
    uint32_t byteIndex = bitOffset >> 3; // Otherwise, determine which byte of the track buffer the bit is in
    uint8_t bitIndex = 7 - (bitOffset % 8); // Then determine which which bit of the byte it is, counting from the MSB down to the LSB
    // And then set the bit to 1 or 0 depending on the value parameter
    if (value) {
        gcrTrackBuffer[byteIndex] |= (1 << bitIndex);
    } else {
        gcrTrackBuffer[byteIndex] &= ~(1 << bitIndex);
    }
}

// This function encodes a full Apple II or /// track into GCR format
// Unlike Sony/Twiggy, it encodes into a big flat buffer instead of individual sector structs
// Once again, this is because I'm trying a new strategy for Disk II and /// emulation that I think will be easier and better if I ever do flux images
// This function auto-detects 6-and-2 versus 5-and-3 and encodes accordingly
__attribute__((optimize("Ofast"))) IRAM_ATTR void encodeDiskIITrackToGCR(uint8_t track, uint8_t* decodedTrackBuffer, uint8_t* gcrTrackBuffer, DiskImageMetadata* metadata) {
    // Let's start by explaining the Disk II and /// 6-and-2 sector format
    // the 6-and-2 codeword table is identical to Sony/Twiggy, so no need to re-explain that
    // But the sector format is completely different; for one, there are 16 sectors per track instead of a variable number
    // And the data size is 256 bytes instead of 524 bytes
    // The sector is encoded as follows:
        // First up, we have the same self-sync pattern as Sony/Twiggy to fill space before the header (FF 3F CF F3 FC)
        // That's what it looks like when packed into bytes, but when decoded it's just repeats of 1111111100, which is how we'll represent it
        // Then there's the header prologue, which is D5 AA 96, just like Sony/Twiggy
        // Then we have the header itself, which is where things get weird
        // The header is NOT 6-and-2 encoded; it's 4-and-4 encoded
        // This encoding is really simple; each decoded byte is split into 2 encoded bytes
        // The first encoded byte is (decodedByte >> 1) | 0xAA, and the second encoded byte is decodedByte | 0xAA
        // So basically, the first byte is the odd bits and the second byte is the even bits, both OR'ed with AA to set all other bits
        // Decoding is decodedByte = (((encodedByte1 << 1) | 1) & encodedByte2)
        // The first two (encoded) bytes of the header are the volume number, which is normally 254 but we'll set it to whatever is in the metadata header for the disk image
        // The next two encoded bytes are the track number
        // Then we have the sector number, once again in 2 encoded bytes
        // Then 2-bytes of encoded checksum, which is the XOR of the volume, track, and sector numbers BEFORE encoding to 4-and-4
        // And finally the 3-byte header epilogue, which is DE AA EB
        // After this, we have some more self-sync bytes
        // Then it's time for the data, starting with the data prologue, which is D5 AA AD just like Sony/Twiggy
        // Now comes the 256 bytes of data itself, which encodes to 342 bytes of 6-and-2 GCR data
        // Unfortunately they didn't encode it the intuitive way that you'd expect like for Sony/Twiggy; they went with a horribly convoluted scheme instead
        // Each decoded byte is split into its high 6 bits and low 2 bits and the high 6 bits of each byte are encoded into 1 GCR byte each (256 GCR bytes total)
        // The low 2 bits of each decoded byte are packed into 86 encoded bytes (3 decoded bytes per 1 encoded byte)
        // The formula for figuring out which 3 decoded bytes go into each encoded byte is as follows:
            // encodedNibble[i] bits 5:4 = decodedByte[i+172] bits 0:1
            // encodedNibble[i] bits 3:2 = decodedByte[i+86] bits 0:1
            // encodedNibble[i] bits 1:0 = decodedByte[i] bits 0:1
            // Notice that I said bits 0:1, not bits 1:0; the low 2 bits of each decoded byte are stored in reverse order in the encoded byte for some reason
            // When i hits 84 and 85, we run out of bits to put in the 5:4 field, so DOS just sets them to byte 0 and 1's low bits for some reason
        // When actually sending the data out, we send the 86 low nibbles first, followed by the 256 high ones
        // And each nibble actually gets XORed with the previous nibble, after which we look it up in the 6-and-2 table and send out the result
        // This forms an XOR chain across the entire data field
        // After all the data, we have an XOR checksum field, which is just the 6-and-2 encoding of the final data nibble
        // When we receive data, we just run the XOR chain in reverse and then compare the running XOR value to the checksum nibble at the end; if they're equal, then we're good
        // And finally the DE AA EB data epilogue
    // 13-sector 5-and-3 disks are similar, but with a few differences
        // The obvious ones are that there are 13 sectors instead of 16, and that we encode data using a 5-and-3 scheme instead of 6-and-2
        // This means that each GCR byte can only hold 5 bits of "real" data instead of 6 like with 6-and-2
        // Self-sync is FF 7F BF DF EF F7 FB FD FE for 13-sector disks, which decodes to repeats of 111111110 as opposed to 6-and-2's repeats of 1111111100
        // The address prologue also changes to D5 AA B5, but the rest of the header stays exactly the same
        // The data field is now 5-and-3 encoded, and therefore becomes 410 bytes instead of 342
        // And guess what? They came up with an EVEN MORE convoluted encoding scheme than the 6-and-2 one, and I don't even know how that's possible
            // The 256 bytes of decoded data are cut into 51 groups of 5 bytes each, with byte 255 being left over at the end
            // Each 5-byte group turns into 8 GCR bytes, 5 of which hold the high 5 bits of each decoded byte just like 6-and-2 (except 5 instead of 6)
            // The other 3 GCR bytes hold the low 3 bits of each decoded byte, but in a really weird format; assuming our index i goes from 0 to 2 over the 3 bytes it's:
                // encodedNibble[i] bits 4:2 = decodedByte[i] & 7
                // encodedNibble[i] bit 1 = decodeByte[3] bit (2-i)
                // encodedNibble[i] bit 0 = decodeByte[4] bit (2-i)
            // So basically, decoded bytes 0-2 of the group get their low 3 bits stored in the 4:2 field of encoded nibbles 0-2
            // And then decoded byte 3 gets each of its 3 low bits stored in the 1 field of encoded nibbles 0-2
            // And decoded byte 4 gets each of its 3 low bits stored in the 0 field of encoded nibbles 0-2
            // Remember that leftover byte 255? It gets its low 3 bits in the low 3 bits of one nibble (all to itself), and the high 5 in another nibble
            // At least that one's easy...
            // But believe it or not, that's not where the confusion ends; the data is also stored in a really weird order within the sector
            // And just like 6-and-2, we XOR each nibble with the previous one while we're encoding
                // First up is byte 255's low 3 bits
                // Then we send all of the low nibbles in ascending order, doing all of the i=2 nibbles, followed by all i=1, and then all i=0
                // Then come the high nibbles; we start by sending all of the i=0 high nibbles in descending order, followed by i=1, i=2, i=3, and i=4
                // And finally byte 255's high 5 bits
            // I really hate Steve Wozniak right now...
        // The checksum follows the same way as 16-sector, but it's now 5-and-3 encoded instead
        // One big difference is that, unlike 16-sector where the sectors aren't interleaved, they ARE interleaved on 13-sector disks
        // Of course, this isn't necessary and is only for performance, but we'll do it because we absolutely care about performance here
        // The slot-to-sector interleave table can be found in the interleave5and3 array

    // Anyway, let's finally get to the implementation of all this nonsense
    uint32_t cellPointer = 0; // The current bit cell that we're writing to in the gcrTrackBuffer
    bool is5and3 = metadata->imageType == RAW_5and3; // Whether or not this is a 5-and-3 disk (as opposed to 6-and-2)

    // Start by sticking a bunch of start-of-track self-sync into the start of GCRTrackBuffer (1111111100 for 6-and-2, 111111110 for 5-and-3)
    // We need a specific number of these depending on the DISK_II_TRACK_CELLS constant to properly fill the track
    // So derive that now; start by figuring out how many cells are in the self-sync pattern (10 for 6-and-2, 9 for 5-and-3)
    uint32_t syncPatternCells = is5and3 ? 9 : 10;
    // Now figure out how long (in cells) the entire self-sync lead-in needs to be
    // This is just the total number of cells in a track minus the number of cells in all the sectors
    uint32_t leadInCells = DISK_II_TRACK_CELLS - (is5and3 ? (13 * DISK_II_SECTOR_CELLS_5AND3) : (16 * DISK_II_SECTOR_CELLS_6AND2));
    // There's a problem here though: it's likely that leadInCells isn't a multiple of syncPatternCells
    // So in that case, make the first few sync patterns a little longer (insert an extra 0 bit) to make up the difference
    uint32_t fillerCells = (leadInCells % syncPatternCells) * (syncPatternCells + 1);
    for (uint32_t i = 0; i < fillerCells; i++) {
        // Now iterate through each of those extra filler cells and write out the sync pattern
        // Remember that our array is a bit array, so we have to set each bit individually
        setGCRBit(gcrTrackBuffer, cellPointer++, (i % (syncPatternCells + 1) < 8));
    }
    // Once those are done, do the regular cells
    for (uint32_t i = 0; i < leadInCells - fillerCells; i++) {
        setGCRBit(gcrTrackBuffer, cellPointer++, (i % syncPatternCells) < 8);
    }

    // Next, iterate through all 13 (5-and-3) or 16 (6-and-2) sectors and encode them one by one
    for (uint32_t sector = 0; sector < (is5and3 ? 13 : 16); sector++) {
        // Each sector starts with the D5 AA B5 (5-and-3) or D5 AA 96 (6-and-2) header prologue
        // This is already encoded, so just write it out directly
        // Iterate through each of the 3 prologue bytes
        for (uint32_t headerByte = 0; headerByte < 3; headerByte++) {
            // And then through each bit in each byte, MSB to LSB, writing them out as we go
            for (int32_t bit  = 7; bit >= 0; bit--) {
                setGCRBit(gcrTrackBuffer, cellPointer, ((is5and3 ? headerPrologue5and3[headerByte] : headerPrologue6and2[headerByte]) >> bit) & 1);
                cellPointer++;
            }
        }

        // Now do the 4-and-4 encoded header itself, starting with the volume number
        // This, and the rest of the header, is (almost) identical between the 5-and-3 and 6-and-2 formats
        uint8_t volumeNumber = metadata->volumeNumber;
        // Split it into its 2 encoded bytes and write them out
        uint8_t encodedData0 = (volumeNumber >> 1) | 0xAA;
        uint8_t encodedData1 = volumeNumber | 0xAA;
        for (int32_t bit  = 7; bit >= 0; bit--) {
            setGCRBit(gcrTrackBuffer, cellPointer, (encodedData0 >> bit) & 1);
            cellPointer++;
        }
        for (int32_t bit  = 7; bit >= 0; bit--) {
            setGCRBit(gcrTrackBuffer, cellPointer, (encodedData1 >> bit) & 1);
            cellPointer++;
        }
        // Next is the track number, which is just the track parameter passed into this function
        encodedData0 = (track >> 1) | 0xAA;
        encodedData1 = track | 0xAA;
        for (int32_t bit  = 7; bit >= 0; bit--) {
            setGCRBit(gcrTrackBuffer, cellPointer, (encodedData0 >> bit) & 1);
            cellPointer++;
        }
        for (int32_t bit  = 7; bit >= 0; bit--) {
            setGCRBit(gcrTrackBuffer, cellPointer, (encodedData1 >> bit) & 1);
            cellPointer++;
        }
        // Then the sector number, which is our loop variable, but with a twist for 5-and-3 disks
        // For 5-and-3, the sectors are interleaved, so we need to use the interleave5and3 table to figure out which sector number to put here
        uint32_t realSector = is5and3 ? interleave5and3[sector] : sector;
        encodedData0 = (realSector >> 1) | 0xAA;
        encodedData1 = realSector | 0xAA;
        for (int32_t bit  = 7; bit >= 0; bit--) {
            setGCRBit(gcrTrackBuffer, cellPointer, (encodedData0 >> bit) & 1);
            cellPointer++;
        }
        for (int32_t bit  = 7; bit >= 0; bit--) {
            setGCRBit(gcrTrackBuffer, cellPointer, (encodedData1 >> bit) & 1);
            cellPointer++;
        }
        // And finally do the checksum, which is the XOR of the volume, track, and sector numbers before encoding
        uint8_t checksum = volumeNumber ^ track ^ realSector;
        encodedData0 = (checksum >> 1) | 0xAA;
        encodedData1 = checksum | 0xAA;
        for (int32_t bit  = 7; bit >= 0; bit--) {
            setGCRBit(gcrTrackBuffer, cellPointer, (encodedData0 >> bit) & 1);
            cellPointer++;
        }
        for (int32_t bit  = 7; bit >= 0; bit--) {
            setGCRBit(gcrTrackBuffer, cellPointer, (encodedData1 >> bit) & 1);
            cellPointer++;
        }

        // The header is done now, so write out the header epilogue, which is DE AA EB
        for (uint32_t headerByte = 0; headerByte < 3; headerByte++) {
            for (int32_t bit  = 7; bit >= 0; bit--) {
                setGCRBit(gcrTrackBuffer, cellPointer, (headerEpilogue[headerByte] >> bit) & 1);
                cellPointer++;
            }
        }

        // In between the header and data, write out 60 (6-and-2) or 99 (5-and-3) cells of self-sync
        for (uint32_t i = 0; i < (is5and3 ? 99 : 60); i++) {
            setGCRBit(gcrTrackBuffer, cellPointer++, (i % (is5and3 ? 9 : 10)) < 8);
        }

        // Now write out the data prologue, which is D5 AA AD
        for (uint32_t headerByte = 0; headerByte < 3; headerByte++) {
            for (int32_t bit  = 7; bit >= 0; bit--) {
                setGCRBit(gcrTrackBuffer, cellPointer, (dataPrologue[headerByte] >> bit) & 1);
                cellPointer++;
            }
        }
        
        uint8_t currentNibble = 0x00;
        uint8_t prevNibble = 0x00;
        uint8_t encodedNibble = 0x00;
        // And here comes the annoying part: encoding the 256 bytes of data into GCR using those stupid algorithms
        if (!is5and3) {
            // We'll do 6-and-2 first; the low nibbles get written out first, so we'll start with those
            for (uint32_t i = 0; i < 86; i++) {
                // Remember that currentNibble bits 5:4 is decodedTrackBuffer[realSector * 256 + i + 172] bits 0:1
                // currentNibble bits 3:2 is decodedTrackBuffer[realSector * 256 + i + 86] bits 0:1
                // And currentNibble bits 1:0 is decodedTrackBuffer[realSector * 256 + i] bits 0:1
                if (i < 84) {
                    currentNibble = ((decodedTrackBuffer[realSector * 256 + i + 172] & 0x01) << 5) | ((decodedTrackBuffer[realSector * 256 + i + 172] & 0x02) << 3);
                } else {
                    // Remember that we run out of 5:4 bits for i = 84 and 85, so set them to the low bits of decoded bytes 0 and 1 respectively
                    currentNibble = ((decodedTrackBuffer[realSector * 256 + (i == 84 ? 0 : 1)] & 0x01) << 5) | ((decodedTrackBuffer[realSector * 256 + (i == 84 ? 0 : 1)] & 0x02) << 3);
                }
                currentNibble |= ((decodedTrackBuffer[realSector * 256 + i + 86] & 0x01) << 3) | ((decodedTrackBuffer[realSector * 256 + i + 86] & 0x02) << 1);
                currentNibble |= ((decodedTrackBuffer[realSector * 256 + i] & 0x01) << 1) | ((decodedTrackBuffer[realSector * 256 + i] & 0x02) >> 1);
                // Next encode the current nibble XORed with the previous one to 6-and-2
                encodedNibble = gcr_6to8[currentNibble ^ prevNibble];
                prevNibble = currentNibble; // And store the current nibble as the previous one for the next iteration
                // And finally, write it out to the track buffer
                for (int32_t bit  = 7; bit >= 0; bit--) {
                    setGCRBit(gcrTrackBuffer, cellPointer, (encodedNibble >> bit) & 1);
                    cellPointer++;
                }
            }
            // Now do the 256 high nibbles, which are considerably easier
            for (uint32_t i = 0; i < 256; i++) {
                // Stick the high 6 bits of the decoded byte into the low 6 bits of currentNibble
                currentNibble = decodedTrackBuffer[realSector * 256 + i] >> 2;
                encodedNibble = gcr_6to8[currentNibble ^ prevNibble]; // Do our 6-and-2 encoding
                prevNibble = currentNibble; // Update the previous one to this one
                // And send it out
                for (int32_t bit  = 7; bit >= 0; bit--) {
                    setGCRBit(gcrTrackBuffer, cellPointer, (encodedNibble >> bit) & 1);
                    cellPointer++;
                }
            }
            // Now do the checksum, which is just the 6-and-2 encoding of the last nibble we sent (without the XOR chain)
            // We still have that nibble in prevNibble, so just encode that and send it out
            encodedNibble = gcr_6to8[prevNibble];
            for (int32_t bit  = 7; bit >= 0; bit--) {
                setGCRBit(gcrTrackBuffer, cellPointer, (encodedNibble >> bit) & 1);
                cellPointer++;
            }
        } else {
            // If you thought that was bad, we still have 5-and-3 to do...
            // We already handled the interleaving through realSector earlier, so at least we don't have to worry about that
            // But we do need to do the actual encoding, starting with the low 3 bits of byte 255
            currentNibble = decodedTrackBuffer[realSector * 256 + 255] & 0x07; // Isolate the low 3 bits
            encodedNibble = gcr_5to8[currentNibble]; // Do our 5-and-3 encoding; no need to XOR since this is the first nibble
            prevNibble = currentNibble; // And store this as the previous nibble for the next iteration
            // Send it out to our track buffer now
            for (int32_t bit = 7; bit >= 0; bit--) {
                setGCRBit(gcrTrackBuffer, cellPointer, (encodedNibble >> bit) & 1);
                cellPointer++;
            }

            // That was easy, but now it gets harder; we need to make the low nibbles for the 51 groups of 5 bytes
            // Remember that we send all of the i=2 nibbles first, then i=1, then i=0, so that's the outer loop here
            for (int32_t i = 2; i >= 0; i--) {
                // Now iterate through the 51 groups of 5 bytes for each i
                // We send these out in ascending order despite i being in descending order
                for (uint32_t group = 0; group < 51; group++) {
                    // Now we need to make the current nibble for this group and this i
                    // Remember that currentNibble bits 4:2 are decodedTrackBuffer[realSector * 256 + group * 5 + i] & 7
                    // currentNibble bit 1 is decodedTrackBuffer[realSector * 256 + group * 5 + 3] bit (2-i)
                    // currentNibble bit 0 is decodedTrackBuffer[realSector * 256 + group * 5 + 4] bit (2-i)
                    currentNibble = ((decodedTrackBuffer[realSector * 256 + group * 5 + i] & 0x07) << 2);
                    currentNibble |= ((decodedTrackBuffer[realSector * 256 + group * 5 + 3] >> (2 - i)) & 0x01) << 1;
                    currentNibble |= ((decodedTrackBuffer[realSector * 256 + group * 5 + 4] >> (2 - i)) & 0x01);
                    // Now encode the current nibble XORed with the previous one to 5-and-3
                    encodedNibble = gcr_5to8[currentNibble ^ prevNibble];
                    prevNibble = currentNibble; // Update prevNibble
                    // And send it out
                    for (int32_t bit = 7; bit >= 0; bit--) {
                        setGCRBit(gcrTrackBuffer, cellPointer, (encodedNibble >> bit) & 1);
                        cellPointer++;
                    }
                }
            }

            // Once all of the low nibbles are done, we do the high nibbles for all 51 groups
            // These are a bit easier; we send all the i=0 high nibbles in descending order, then i=1, i=2, i=3, and i=4
            for (uint32_t i = 0; i < 5; i++) {
                // Now iterate through the 51 groups of 5 bytes for each i, but descending this time
                for (int32_t group = 50; group >= 0; group--) {
                    // Each high nibble is just the high 5 bits of decoded byte i in that group, so it's easy to isolate
                    currentNibble = decodedTrackBuffer[realSector * 256 + group * 5 + i] >> 3;
                    encodedNibble = gcr_5to8[currentNibble ^ prevNibble]; // Now encode with the XOR
                    prevNibble = currentNibble; // Update prevNibble
                    // And send it out
                    for (int32_t bit = 7; bit >= 0; bit--) {
                        setGCRBit(gcrTrackBuffer, cellPointer, (encodedNibble >> bit) & 1);
                        cellPointer++;
                    }
                }
            }

            // And finally, the high 5 bits of byte 255, which is also really easy
            currentNibble = decodedTrackBuffer[realSector * 256 + 255] >> 3;
            encodedNibble = gcr_5to8[currentNibble ^ prevNibble];
            prevNibble = currentNibble;
            for (int32_t bit = 7; bit >= 0; bit--) {
                setGCRBit(gcrTrackBuffer, cellPointer, (encodedNibble >> bit) & 1);
                cellPointer++;
            }

            // That's all the data, but don't forget about the checksum, which is the 5-and-3 encoding of the last nibble we sent without the XOR
            encodedNibble = gcr_5to8[prevNibble];
            for (int32_t bit = 7; bit >= 0; bit--) {
                setGCRBit(gcrTrackBuffer, cellPointer, (encodedNibble >> bit) & 1);
                cellPointer++;
            }

            // And with that, we're done! Honestly, the implementation of this was easier than I expected it to be
        }

        // That's the end of the 5-and-3 vs 6-and-2 specific stuff; now we have the data epilogue, which is DE AA EB
        for (uint32_t headerByte = 0; headerByte < 3; headerByte++) {
            for (int32_t bit  = 7; bit >= 0; bit--) {
                setGCRBit(gcrTrackBuffer, cellPointer, (dataEpilogue[headerByte] >> bit) & 1);
                cellPointer++;
            }
        }

        // And last but not least, we have the inter-sector gap, which is 288 (5-and-3) or 120 (6-and-2) more cells of self-sync 
        for (uint32_t i = 0; i < (is5and3 ? 288 : 120); i++) {
            setGCRBit(gcrTrackBuffer, cellPointer++, (i % (is5and3 ? 9 : 10)) < 8);
        }
    }
}

// Returns the next valid GCR byte starting at the given bit offset in the GCR track buffer (including across byte boundaries)
// GCR bytes have to have their MSB set to 1, so this function will keep scanning until it finds a valid GCR byte
// It auto-updates bitOffset to the next bit after the GCR byte once it finds one
// If the offset is out of bounds, it returns 0x00, which is an invalid GCR byte
// If the offset is large enough that it would read past the end of the buffer (like 49997), it reads the in-bounds bits and then wraps around to the buffer start
// If we wrapped past firstSectorPointer, then wrapAround is set to true; it's sticky, so once it's set to true, it stays true until the caller resets it
__attribute__((optimize("Ofast"))) IRAM_ATTR uint8_t getNextGCRByte(uint8_t* gcrTrackBuffer, uint32_t *bitOffset, uint32_t firstSectorPointer, bool *wrapAround) {
    // If the offset is out of bounds, just return 0x00
    if (*bitOffset >= DISK_II_TRACK_CELLS) {
        return 0x00;
    }
    // Otherwise, return the next valid GCR byte starting at the given bit offset
    // Loop a max of DISK_II_TRACK_CELLS times to avoid infinite loops in case of a bad all-zeros track
    uint32_t accumulatedOffset = 0;
    while (accumulatedOffset < DISK_II_TRACK_CELLS) {
        // Read the next 8 bits starting at the given bit offset, wrapping around to the start of the buffer if necessary
        uint8_t gcrByte = 0x00;
        for (uint32_t i = 0; i < 8; i++) {
            gcrByte <<= 1;
            uint32_t byteIndex = ((*bitOffset + i) % DISK_II_TRACK_CELLS) >> 3; // Calculate the byte index in the buffer
            uint8_t bitIndex = 7 - (((*bitOffset + i) % DISK_II_TRACK_CELLS) % 8); // As well as the bit index within that byte (starting with the MSB)
            // And then extract the bit from the buffer and OR it into gcrByte
            gcrByte |= ((gcrTrackBuffer[byteIndex] >> bitIndex) & 0x01);
            if ((*bitOffset + i) % DISK_II_TRACK_CELLS == firstSectorPointer) {
                *wrapAround = true; // If we wrapped past the first sector, then set wrapAround to true
                // And immediately return 0x00 since we don't want to read past the first sector
                return 0x00;
            }
        }
        // If the MSB is set, then we have a valid GCR byte, so return it and update the bit offset to the next bit after it
        if (gcrByte & 0x80) {
            *bitOffset = (*bitOffset + 8) % DISK_II_TRACK_CELLS;
            return gcrByte;
        }
        // Otherwise, increment the bit offset and accumulated offset and try again
        *bitOffset = (*bitOffset + 1) % DISK_II_TRACK_CELLS;
        accumulatedOffset++;
        // If we've wrapped around past the first sector, then set wrapAround to true
        if (*bitOffset == firstSectorPointer) {
            *wrapAround = true;
            return 0x00; // And return
        }
    }
    // If we get here, we've scanned the entire track without finding a valid GCR byte, so set wrapAround and return 0
    *wrapAround = true;
    return 0x00;
}


// Compares then next byteCount valid GCR bytes starting at the given bit offset in the GCR track buffer to the given byte array
// If they're equal, it returns true and updates the bit offset to the next bit after the last GCR byte
// Otherwise it returns false and updates the bit offset to the next GCR byte after the one that we came in on
__attribute__((optimize("Ofast"))) bool compareNextGCRBytes(uint8_t* gcrTrackBuffer, uint32_t *bitOffset, uint32_t firstSectorPointer, bool *wrapAround, const uint8_t* byteArray, uint32_t byteCount) {
    // Iterate through the next byteCount GCR bytes
    uint32_t prevBitOffset = *bitOffset; // Store the previous bit offset so we can restore it if we don't find a match
    for (uint32_t i = 0; i < byteCount; i++) {
        uint8_t gcrByte = getNextGCRByte(gcrTrackBuffer, bitOffset, firstSectorPointer, wrapAround); // And retrieve each one from the buffer
        if (*wrapAround) {
            // If we wrapped around past the first sector, then leave the bitOffset where it was and return false
            *bitOffset = prevBitOffset;
            return false;
        }
        // Otherwise, compare the GCR byte to the expected byte in the byte array
        if (gcrByte != byteArray[i]) {
            // If any of them don't match, increment the bitOffset by one GCR byte from where we started and return false
            *bitOffset = prevBitOffset;
            getNextGCRByte(gcrTrackBuffer, bitOffset, firstSectorPointer, wrapAround);
            return false;
        }
    }
    return true; // If we got here, then all the bytes matched, so return true
}

// And this function does the opposite; it takes the flat Apple II or /// GCR buffer and decodes it into a flat decoded buffer
// Once again, it works for both 6-and-2 and 5-and-3
// It returns the number of sectors it successfully decoded
__attribute__((optimize("Ofast"))) IRAM_ATTR uint32_t decodeDiskIITrackFromGCR(uint8_t track, uint8_t* gcrTrackBuffer, uint8_t* decodedTrackBuffer, DiskImageMetadata* metadata) {
    bool is5and3 = metadata->imageType == RAW_5and3; // Whether or not this is a 5-and-3 disk (as opposed to 6-and-2)
    uint32_t cellPointer = 0; // The current bit position in the GCR buffer
    uint8_t currentGCRByte = 0; // The current GCR byte we're decoding; start it at the first byte of the track buffer
    bool wrapAround = false; // Whether or not we've wrapped around to where we started in the buffer yet
    uint32_t sectorsDecoded = 0; // The number of sectors we've successfully decoded so far
    // A pointer to the location of the first sector pointer; set it to an invalid value so we know it's not set yet
    uint32_t firstSectorPointer = 0xFFFFFFFF;
    uint32_t receivedSectorMask = 0; // A bitmask of the sectors we've received so far
    uint32_t attemptCounter = 0; // Keep track of our number of attempts to find sectors; if we try too many times, then give up

    // Go into a long loop here; we have tons of exits inside that will get us out when we're done
    // The two exit conditions are when we wrap around to the first sector pointer (without having found all the sectors)
    // Or we successfully decode all 13 (5-and-3) or 16 (6-and-2) sectors
    // The attemptCounter > 50 condition here is just for safety so that we exit after 50 attempts if something breaks inside and we never reach any of the exits
    while (attemptCounter < 50) {
        // Start by incrementing the attempt counter; this is a new attempt to find a sector
        attemptCounter++;
        // Now check our bitmask to see if we've already received all of the sectors
        // That's 13 sectors (0x1FFF) for 5-and-3 and 16 sectors (0xFFFF) for 6-and-2
        if (receivedSectorMask == (is5and3 ? 0x1FFF : 0xFFFF)) {
            return sectorsDecoded; // If so, then we're done and can return the number of sectors we've decoded
        }

        // If not, then keep looking for more sectors to decode
        // Start by scanning through the GCR buffer for a header prologue; that's the first thing we should see
        uint32_t totalBytesScanned = 0; // Keep track of how many bytes we've scanned so we can detect when we wrap around
        uint32_t prevCellPointer = cellPointer; // The previous cell pointer; used for accumulating bytes scanned
        while (1) {
            if (compareNextGCRBytes(gcrTrackBuffer, &cellPointer, firstSectorPointer, &wrapAround, (is5and3 ? headerPrologue5and3 : headerPrologue6and2), 3)) {
                // If we found a header that corresponds to the current image type, then check if we wrapped around
                if (wrapAround) {
                    return sectorsDecoded; // And return the current sector count if so
                }                
                // Otherwise, we found a good header
                // If this is our first header, set the firstSectorPointer to the current cellPointer so we can detect when we wrap around
                // Subtract 24 so that the header itself is included in the firstSectorPointer; cellPointer has already incremented past it
                if (firstSectorPointer == 0xFFFFFFFF) {
                    firstSectorPointer = (cellPointer + DISK_II_TRACK_CELLS - 24) % DISK_II_TRACK_CELLS;
                }
                // And then break out of the loop to start decoding the sector
                break;
            }

            // Keep track of the total number of bytes scanned
            totalBytesScanned += (cellPointer + DISK_II_TRACK_CELLS - prevCellPointer) % DISK_II_TRACK_CELLS;
            prevCellPointer = cellPointer;

            // If we haven't found a header yet, check if we've wrapped around the whole track without finding one
            if (wrapAround) {
                return sectorsDecoded; // If so, then give up
            }
            // That check works after we've set firstSectorPointer, but not before; we need another one for that case
            // This is where totalBytesScanned comes in; if we've scanned around the whole track without finding a header, then we've wrapped and should give up
            if (totalBytesScanned >= DISK_II_TRACK_CELLS) {
                return sectorsDecoded;
            }
        }

        // Now that we've found a header prologue, we need to decode the 4-and-4 encoded header itself
        // Remember that this consists of a volume byte, a track number, a sector number, and a checksum, each of which encodes into 2 bytes
        uint8_t volumeNumber = 0;
        uint8_t trackNumber = 0;
        uint8_t sectorNumber = 0;
        uint8_t checksum = 0;
        // These are the temp variables we'll use to hold the 2 encoded bytes for each of the 4 fields
        uint8_t encodedData0 = 0;
        uint8_t encodedData1 = 0;
        // Go ahead and read the first 2 bytes to get the volume number
        encodedData0 = getNextGCRByte(gcrTrackBuffer, &cellPointer, firstSectorPointer, &wrapAround);
        encodedData1 = getNextGCRByte(gcrTrackBuffer, &cellPointer, firstSectorPointer, &wrapAround);
        volumeNumber = (((encodedData0 << 1) | 1) & encodedData1);
        // And repeat for the other 3 fields
        encodedData0 = getNextGCRByte(gcrTrackBuffer, &cellPointer, firstSectorPointer, &wrapAround);
        encodedData1 = getNextGCRByte(gcrTrackBuffer, &cellPointer, firstSectorPointer, &wrapAround);
        trackNumber = (((encodedData0 << 1) | 1) & encodedData1);
        encodedData0 = getNextGCRByte(gcrTrackBuffer, &cellPointer, firstSectorPointer, &wrapAround);
        encodedData1 = getNextGCRByte(gcrTrackBuffer, &cellPointer, firstSectorPointer, &wrapAround);
        sectorNumber = (((encodedData0 << 1) | 1) & encodedData1);
        encodedData0 = getNextGCRByte(gcrTrackBuffer, &cellPointer, firstSectorPointer, &wrapAround);
        encodedData1 = getNextGCRByte(gcrTrackBuffer, &cellPointer, firstSectorPointer, &wrapAround);
        checksum = (((encodedData0 << 1) | 1) & encodedData1);

        if (wrapAround) {
            return sectorsDecoded; // Just return the current sector count if we wrapped around while decoding the header
        }
        // Now check the checksum; if it doesn't match, then skip to the next sector and try again
        if (checksum != (volumeNumber ^ trackNumber ^ sectorNumber)) {
            continue;
        }
        // Also make sure that the track number matches what we expect
        if (trackNumber != track) {
            continue;
        }
        // And validate that the sector is in the range we expect for this disk type
        if (sectorNumber >= (is5and3 ? 13 : 16)) {
            continue;
        }
        // Let's do one other check for the sectorNumber; look to see if its position in the receivedSectorMask is already set
        // This should never happen unless the host is stupid and sends us the same sector twice somehow, but might as well check
        if (receivedSectorMask & (1 << sectorNumber)) {
            continue; // If it is, then skip to the next sector; we don't want to double-count this one
        }

        // Now that we're through the header, find the header epilogue
        // Only validate its first two bytes (DE AA) since this is what DOS does too; it accepts it regardless of whether the last one is EB or not
        // Not sure why it does this, but we should probably do the same in case there's some formatter that doesn't set it to EB
        if (!compareNextGCRBytes(gcrTrackBuffer, &cellPointer, firstSectorPointer, &wrapAround, headerEpilogue, 2)) {
            continue; // If we didn't find the epilogue, then move to the next sector and try again
        }
        // Or if we wrapped around during the epilogue, then give up entirely
        if (wrapAround) {
            return sectorsDecoded;
        }

        // Next, scan for the data prologue; this comes after some self-sync that follows the header epilogue
        // Don't scan forever though; if this sector's data prologue is corrupt but the next one is good, then we'd end up scanning until we see the next sector and interpret its data as this one's data
        // So cap the scan at maybe 512 bits
        uint32_t startCellPointer = cellPointer;
        bool foundPrologue = false;
        while (1) {
            if (compareNextGCRBytes(gcrTrackBuffer, &cellPointer, firstSectorPointer, &wrapAround, dataPrologue, 3)) {
                // Once we find it, break out with foundPrologue true and start the incredibly annoying process of decoding the data field
                foundPrologue = true;
                break;
            }
            if (wrapAround) {
                return sectorsDecoded; // If we wrapped around before finding the data prologue, then return the current sector count
            }
            if ((cellPointer + DISK_II_TRACK_CELLS - startCellPointer) % DISK_II_TRACK_CELLS >= 512) {
                break; // If we've scanned 512 bits and still haven't found the data prologue, then break
            }
        }

        if (!foundPrologue) {
            continue; // If we didn't find the data prologue, then skip to the next sector and try again
        }

        // Now we need to decode the data field, which is the part that differs drastically between 6-and-2 and 5-and-3
        static uint8_t tempBuffer[256]; // A temp buffer for this sector's decoded data; this way we don't overwrite the real buffer if it's corrupt
        uint8_t currentNibble = 0x00; // The current nibble we're decoding
        uint8_t prevNibble = 0x00; // The previous nibble we decoded, that we need to XOR with the current one
        bool badSector = false; // Whether or not this sector is bad
        if (!is5and3) {
            // Just like with encoding, let's start with 6-and-2 since it's easier
            // Start by receiving the 86 low nibbles, which are the low 2 bits of each of the 256 decoded bytes
            for (uint32_t i = 0; i < 86; i++) {
                // Get the next GCR byte and decode it using gcr_8to6 to a 6-bit nibble
                currentGCRByte = getNextGCRByte(gcrTrackBuffer, &cellPointer, firstSectorPointer, &wrapAround);
                if (wrapAround) {
                    return sectorsDecoded; // If we wrapped around, then return the current sector count
                }
                // Otherwise, decode it and XOR it with the previous nibble to get the current nibble
                currentNibble = gcr_8to6[currentGCRByte];
                // Before the XOR, make sure currentNibble isn't 0xFF, which would indicate an invalid GCR byte
                if (currentNibble == 0xFF) {
                    badSector = true; // If it is, then mark this sector as bad
                }
                currentNibble ^= prevNibble;
                prevNibble = currentNibble; // Store the current nibble as the previous one for the next iteration
                // Now we need to split the current nibble into the low 2 bits of 3 decoded bytes
                // Remember that 5:4 are 0:1 of decoded byte i+172, 3:2 are 0:1 of i+86, and 1:0 are 0:1 of i
                // But that only works for i < 84, so for i = 84 and 85, we just set the 5:4 bits to 0
                if (i < 84) {
                    tempBuffer[i + 172] = ((currentNibble & 0x20) >> 5) | ((currentNibble & 0x10) >> 3);
                }
                tempBuffer[i + 86] = ((currentNibble & 0x08) >> 3) | ((currentNibble & 0x04) >> 1);
                tempBuffer[i] = ((currentNibble & 0x02) >> 1) | ((currentNibble & 0x01) << 1);
            }
            if (badSector) {
                continue; // If we marked this sector as bad, then skip to the next sector and try again
            }
            // Now it's time for the 256 high nibbles; a whole lot easier
            for (uint32_t i = 0; i < 256; i++) {
                // Get the next GCR byte
                currentGCRByte = getNextGCRByte(gcrTrackBuffer, &cellPointer, firstSectorPointer, &wrapAround);
                if (wrapAround) {
                    return sectorsDecoded; // Return the current sector count if we wrapped around
                }
                // Decode the byte with our running XOR
                currentNibble = gcr_8to6[currentGCRByte];
                if (currentNibble == 0xFF) {
                    badSector = true;
                }
                currentNibble ^= prevNibble;
                prevNibble = currentNibble; // Update the previous nibble
                // And stick the byte into the high 6 bits of its decoded byte slot, leaving the low 2 bits alone
                tempBuffer[i] |= (currentNibble << 2);
            }
            if (badSector) {
                continue; // If we marked this sector as bad, then skip to the next one
            }
            // Then get the checksum
            currentGCRByte = getNextGCRByte(gcrTrackBuffer, &cellPointer, firstSectorPointer, &wrapAround);
            if (wrapAround) {
                return sectorsDecoded; // Return the current sector count if we wrapped around
            }
            currentNibble = gcr_8to6[currentGCRByte]; // Decode it without the XOR
            if (currentNibble == 0xFF) {
                continue; // If it's invalid, then skip to the next sector and try again
            }
            // Otherwise, compare it to the last nibble of the data, which is still in prevNibble
            if (currentNibble != prevNibble) {
                continue; // If they don't match, then the checksum is invalid, so move to the next sector and try again
            }
            // If they match, then we successfully decoded the sector
        } else {
            // Now for the significnalty more unpleasant (but not as horrendous as I initially expected) 5-and-3 decoding
            // First we decode the low 3 bits of byte 255
            currentGCRByte = getNextGCRByte(gcrTrackBuffer, &cellPointer, firstSectorPointer, &wrapAround);
            if (wrapAround) {
                return sectorsDecoded; // Return the current sector count if we wrapped around
            }
            // No need to XOR this one since it's the first nibble, so just decode it directly
            currentNibble = gcr_8to5[currentGCRByte];
            if (currentNibble == 0xFF) {
                continue; // If it's invalid, then skip to the next sector and try again
            }
            prevNibble = currentNibble; // And store it as the previous nibble for next time
            // Before we do any writing, zero out this entire sector in the temp buffer
            // We're forced to do some ORing later on without zeroing first thanks to this stupid algorithm
            // So we need to make sure it's already zero going in
            for (uint32_t i = 0; i < 256; i++) {
                tempBuffer[i] = 0x00;
            }
            // Now write these low 3 bits into the low 3 bits of byte 255
            tempBuffer[255] = currentNibble & 0x07;
            // Now we receive the low nibbles, first for i=2, then i=1, and then i=0
            for (int32_t i = 2; i >= 0; i--) {
                // Iterate through each of the 51 groups of 5 bytes in ascending order
                for (uint32_t group = 0; group < 51; group++) {
                    // Get the next GCR byte
                    currentGCRByte = getNextGCRByte(gcrTrackBuffer, &cellPointer, firstSectorPointer, &wrapAround);
                    if (wrapAround) {
                        return sectorsDecoded; // Return the current sector count if we wrapped around
                    }
                    currentNibble = gcr_8to5[currentGCRByte]; // And decode it with the running XOR
                    if (currentNibble == 0xFF) {
                        badSector = true;
                    }
                    currentNibble ^= prevNibble;
                    prevNibble = currentNibble; // Update the previous nibble
                    // Now split the current nibble into the low 3 bits decoded byte i of the group
                    tempBuffer[group * 5 + i] = (currentNibble >> 2) & 0x07;
                    // And one bit each of decoded bytes 3 and 4
                    tempBuffer[group * 5 + 3] |= ((currentNibble >> 1) & 0x01) << (2 - i);
                    tempBuffer[group * 5 + 4] |= (currentNibble & 0x01) << (2 - i);
                }
            }
            if (badSector) {
                continue; // If we marked this sector as bad, then skip to the next one
            }
            // Next we receive all 51 groups of high nibbles in descending order for i=0, 1, 2, 3, 4
            for (uint32_t i = 0; i < 5; i++) {
                for (int32_t group = 50; group >= 0; group--) {
                    // Get the next GCR byte
                    currentGCRByte = getNextGCRByte(gcrTrackBuffer, &cellPointer, firstSectorPointer, &wrapAround);
                    if (wrapAround) {
                        return sectorsDecoded; // Return the current sector count if we wrapped around
                    }
                    currentNibble = gcr_8to5[currentGCRByte]; // If not, decode the byte with our XOR
                    if (currentNibble == 0xFF) {
                        badSector = true;
                    }
                    currentNibble ^= prevNibble;
                    prevNibble = currentNibble; // Update the previous nibble
                    // And write the byte into the high 5 bits of decoded byte i of the group
                    tempBuffer[group * 5 + i] |= (currentNibble << 3);
                }
            }
            if (badSector) {
                continue; // If we marked this sector as bad, then skip to the next one
            }
            // Finally, we receive the high 5 bits of byte 255
            currentGCRByte = getNextGCRByte(gcrTrackBuffer, &cellPointer, firstSectorPointer, &wrapAround);
            if (wrapAround) {
                return sectorsDecoded;
            }
            currentNibble = gcr_8to5[currentGCRByte];
            if (currentNibble == 0xFF) {
                continue;
            }
            currentNibble ^= prevNibble;
            prevNibble = currentNibble;
            tempBuffer[255] |= (currentNibble << 3);
            // The last thing left to do is to get and check the checksum, which works just like for 6-and-2
            currentGCRByte = getNextGCRByte(gcrTrackBuffer, &cellPointer, firstSectorPointer, &wrapAround);
            if (wrapAround) {
                return sectorsDecoded;
            }
            currentNibble = gcr_8to5[currentGCRByte]; // Decode it without the XOR
            if (currentNibble == 0xFF) {
                continue; // If it's invalid, then skip to the next sector and try again
            }
            // If it's valid, compare it to the last nibble of the data in prevNibble; if they don't match, then we have a problem
            if (currentNibble != prevNibble) {
                continue;
            }
            // Otherwise, we succeeded in decoding the data
        }

        // One last thing before we can call this sector done: check the data epilogue
        // As with the header epilogue, only validate the first two bytes (DE AA) and skip the EB
        if (!compareNextGCRBytes(gcrTrackBuffer, &cellPointer, firstSectorPointer, &wrapAround, dataEpilogue, 2)) {
            continue; // If we didn't find the epilogue, then skip to the next sector
        }
        if (wrapAround) {
            return sectorsDecoded; // Or if we wrapped around, then exit
        }

        // Now we can safely move on to the next sector in the next iteration of this loop
        // Don't forget to copy the tempBuffer into the real decodedTrackBuffer now that we know the sector is valid
        memcpy(decodedTrackBuffer + sectorNumber * 256, tempBuffer, 256);
        // And increment the number of sectors we've successfully decoded
        sectorsDecoded++;
        // Also set the bit for this sector in the receivedSectorMask so we know we've gotten it
        receivedSectorMask |= (1 << sectorNumber);
    }

    // We end up here if the attempt counter exceeds 50, which means we gave up trying to find sectors
    return sectorsDecoded; // So return whatever sectorsDecoded ended up being
}

// This function takes a track from a NIB image and expands it into a full track buffer for that track
// It returns the size (in bits) of the resulting track
// The reason we need this is because a NIB image doesn't store sync bytes, so we have to reconstruct them before we actually use the track data
__attribute__((optimize("Ofast"))) uint32_t expandNIBTrack(uint8_t* nibTrackBuffer, uint8_t* gcrTrackBuffer, DiskImageMetadata* metadata) {
    // A NIB image stores track data as a series of byte-aligned GCR octets
    // It's literally just taking the data straight from the P6A state machine and writing it into a file
    // This works great for most GCR bytes since they're almost all 8 bits, but it doesn't work for the self-sync bytes
    // Self-sync is either 9 bits (111111110, for 5-and-3) or 10 bits (1111111100, for 6-and-2), and it gets corrupted and stored as simply FF in the NIB
    // So our job here is to run through the NIB and replace the FF's with the self-sync pattern, and write the result into gcrTrackBuffer
    // But it's a bit harder than that because certain FF's are actually valid sector data, not self-sync
    // So what we really need to do is look for 0xD5, the first byte of a header/data prologue, and only replace FF's that immediately precede it
    // This means that copy-protection schemes that use nonstandard prologues won't have self-sync bytes replaced, but it's still better than nothing
    uint32_t bitPointer = 0; // Our current bit position in the gcrTrackBuffer
    uint32_t lastFFIndex = 0; // The index of the first FF we found in a consecutive run of FF's in the nibTrackBuffer
    bool inFFRun = false; // Whether or not we're currently in a run of FF's
    // Iterate through the NIB track buffer one octet at a time
    for (uint32_t nibPointer = 0; nibPointer < NIB_TRACK_SIZE_BYTES; nibPointer++) {
        // Start with a bounds check; if we somehow manage to overflow our gcrTrackBuffer, then return the current bitPointer
        if (bitPointer >= DISK_II_MAX_TRACK_BITS) {
            return bitPointer;
        }
        // Check if the current octet is an 0xFF
        if (nibTrackBuffer[nibPointer] == 0xFF) {
            // If so, then see if we're already in a run of FF's or if we're starting a new one
            if (!inFFRun) {
                lastFFIndex = nibPointer; // If it's a new run, then store the index of this FF
                inFFRun = true; // And mark that we're now in a run
            }
        } else if (nibTrackBuffer[nibPointer] == 0xD5) {
            // If it's not an FF, but instead a D5, then we need to check if we're currently in a run of FF's
            if (inFFRun) {
                // If we are, then we need to replace all the FF's in that run with self-sync bytes
                // Remember, the self-sync pattern is 111111110 for 5-and-3 and 1111111100 for 6-and-2
                uint32_t selfSyncBits = metadata->imageType == RAW_5and3 ? 9 : 10;
                // Iterate through the run of FF's and write the self-sync pattern into the gcrTrackBuffer
                for (uint32_t ffIndex = lastFFIndex; ffIndex < nibPointer; ffIndex++) {
                    for (int32_t bit = selfSyncBits - 1; bit >= 0; bit--) {
                        // Be sure that what we're about to do isn't going to overflow the gcrTrackBuffer
                        if (bitPointer >= DISK_II_MAX_TRACK_BITS) {
                            return bitPointer;
                        }
                        setGCRBit(gcrTrackBuffer, bitPointer, bit >= ((selfSyncBits == 10) ? 2 : 1));
                        bitPointer++;
                    }
                }
            }
            // Since we just stumbled upon a non-FF, we need to set inFFRun to false no matter what happened above
            inFFRun = false;
            // And also, regardless of what happened, we need to write out the D5 itself
            for (int32_t bit = 7; bit >= 0; bit--) {
                // Make sure to check for overflow here too
                if (bitPointer >= DISK_II_MAX_TRACK_BITS) {
                    return bitPointer;
                }
                setGCRBit(gcrTrackBuffer, bitPointer, (nibTrackBuffer[nibPointer] >> bit) & 1);
                bitPointer++;
            }
        } else {    
            // If the current octet is neither of those, then one of two things may be the case
            // First, we just ended a run of FF's, in which case we need to write them out as actual FF's (NOT self-sync) followed by the current byte
            // Or second, we're not in a run of FF's, in which case we just write out the current byte
            // Make sure it has the high bit set though; if it doesn't, then it's an invalid GCR byte and should be omitted
            // Start by checking the FF condition
            if (inFFRun) {
                // If we are in fact in a run of FF's, then write them out
                for (uint32_t ffIndex = lastFFIndex; ffIndex < nibPointer; ffIndex++) {
                    for (int32_t bit = 7; bit >= 0; bit--) {
                        // Check for overflow once again
                        if (bitPointer >= DISK_II_MAX_TRACK_BITS) {
                            return bitPointer;
                        }
                        setGCRBit(gcrTrackBuffer, bitPointer, 1); // FF's are all 1's, so just write a 1 for each bit
                        bitPointer++;
                    }
                }
                // Don't forget to clear inFFRun now that we're finished
                inFFRun = false;
            }
            // Either way, we write out the current byte, so do that now
            // Only write it if the high bit is set; if it's not, then it's an invalid GCR byte and should be omitted
            if (nibTrackBuffer[nibPointer] & 0x80) {
                for (int32_t bit = 7; bit >= 0; bit--) {
                    // Don't forget the overflow check
                    if (bitPointer >= DISK_II_MAX_TRACK_BITS) {
                        return bitPointer;
                    }
                    setGCRBit(gcrTrackBuffer, bitPointer, (nibTrackBuffer[nibPointer] >> bit) & 1);
                    bitPointer++;
                }
            }
        }
    }

    // There's one additional nuance here though that has to do with what happens if you run a .dsk image through a dsk-to-nib converter program
    // When you do this, it pads the track with FF's at the end to fill the extra space not represented by the .dsk data
    // And it will put so much padding (which turns into self-sync) that an Apple /// will give up hunting for the next sector since it thinks the gap is too big
    // So we need to check for long runs of FF's at the end of the track and truncate the track to DISK_II_TRACK_CELLS bits to keep the /// happy
    // We only want to do this if the FF's wrap around into a D5 header prologue though, since otherwise it would be a valid run of FF's that we should keep
    // So begin by figuring out what the first non-FF byte is in the nibTrackBuffer
    uint32_t firstNonFFIndex = 0;
    while (firstNonFFIndex < NIB_TRACK_SIZE_BYTES && nibTrackBuffer[firstNonFFIndex] == 0xFF) {
        firstNonFFIndex++;
    }
    // Now check to see if that byte is a D5 and (and that we found a non-FF byte at all)
    bool wraparoundIsSync = (firstNonFFIndex < NIB_TRACK_SIZE_BYTES && nibTrackBuffer[firstNonFFIndex] == 0xD5);
    if (inFFRun && wraparoundIsSync) {
        // If we're in an FF run and the first byte is inded a D5, check to see how many bits we actually need to use to represent the run of FF's at the end of the file
        uint32_t bitsPerFF = metadata->imageType == RAW_5and3 ? 9 : 10;
        // Now figure out how much space for FF's we have left before we fill up DISK_II_TRACK_CELLS bits in the gcrTrackBuffer
        uint32_t ffsLeft = (bitPointer < DISK_II_TRACK_CELLS) ? (DISK_II_TRACK_CELLS - bitPointer) / bitsPerFF : 0;
        // If there are fewer than 16 FF's left, then artificially set it to 16; we need at least some amount of sync at the end of the track
        if (ffsLeft < 16) {
            ffsLeft = 16;
        }
        // And finally, if the current run of FF's (the run at the end of the track) is longer than the number of FF's we have space for, then truncate it to fit
        if ((NIB_TRACK_SIZE_BYTES - lastFFIndex) > ffsLeft) {
            lastFFIndex = NIB_TRACK_SIZE_BYTES - ffsLeft;
        }
    }

    // Once we finish with all of that, we need to check the edge case where we end with a run of FF's and never hit a D5 to terminate it
    // We'll have already located the position of the first terminating D5 with wraparoundIsSync, so we can just check that and see if they should be written out as sync or data
    if (inFFRun && wraparoundIsSync) {
        // If we're in a run and the first non-FF byte of the track is indeed a D5, then replace all the FF's in this run with self-sync too
        uint32_t selfSyncBits = metadata->imageType == RAW_5and3 ? 9 : 10;
        for (uint32_t ffIndex = lastFFIndex; ffIndex < NIB_TRACK_SIZE_BYTES; ffIndex++) {
            for (int32_t bit = selfSyncBits - 1; bit >= 0; bit--) {
                // Another overflow check here too
                if (bitPointer >= DISK_II_MAX_TRACK_BITS) {
                    return bitPointer;
                }
                setGCRBit(gcrTrackBuffer, bitPointer, bit >= ((selfSyncBits == 10) ? 2 : 1));
                bitPointer++;
            }
        }
    } else if (inFFRun) {
        // Otherwise, if we're in a run but the first byte isn't a D5, then just write out the FF's as actual FF's (NOT self-sync)
        for (uint32_t ffIndex = lastFFIndex; ffIndex < NIB_TRACK_SIZE_BYTES; ffIndex++) {
            for (int32_t bit = 7; bit >= 0; bit--) {
                // And one final overflow check here too
                if (bitPointer >= DISK_II_MAX_TRACK_BITS) {
                    return bitPointer;
                }
                setGCRBit(gcrTrackBuffer, bitPointer, 1); // FF's are all 1's, so just write a 1 for each bit
                bitPointer++;
            }
        }
    }

    // One more edge case too: what if the entire track is just a run of invalid GCR bytes or FF's?
    // In either case, the bitPointer will be left at 0 when we finish, so it's easy to detect
    if (bitPointer == 0) {
        // And in either case, we want to do the same thing: fill the entire track with self-sync
        uint32_t selfSyncBits = metadata->imageType == RAW_5and3 ? 9 : 10;
        for (uint32_t i = 0; i + selfSyncBits < DISK_II_MAX_TRACK_BITS; i += selfSyncBits) {
            for (int32_t bit = selfSyncBits - 1; bit >= 0; bit--) {
                if (bitPointer >= DISK_II_MAX_TRACK_BITS) {
                    return bitPointer;
                }
                setGCRBit(gcrTrackBuffer, bitPointer, bit >= ((selfSyncBits == 10) ? 2 : 1));
                bitPointer++;
            }
        }
    }

    // Finally, return the total number of bits written to the gcrTrackBuffer
    return bitPointer;
}

// And this does the reverse; it takes a full track buffer and compresses it into a NIB track for storage in a NIB image
// It returns the number of bytes written to the NIB track buffer
__attribute__((optimize("Ofast"))) uint32_t compressNIBTrack(uint8_t* nibTrackBuffer, uint8_t* gcrTrackBuffer, uint32_t bitCount) {
    // This process is simple in theory but a bit tougher in practice
    // All we really need to do here is emulate the P6A state machine and write the resulting GCR octets into the NIB track buffer
    // Emulating the P6A is really easy:
        // Have an 8-bit shift register that's initialized to 0x00
        // For each bit in the GCR track buffer, shift it into the LSB of the shift register
        // Keep shifting until the MSB of the shift register is set
        // Once the MSB is set, write the current shiftreg value into the NIB track buffer and reset it to 0x00
        // And repeat until we've processed the entire GCR track buffer
    // But in practice, there's an additional nuance: bit 0 of the buffer isn't necessarily the first bit of the track
    // And if we don't start our processing framed on that bit, then we'll end up out of alignment and the resulting track will have some bad data in it
    // So we need to find the first bit of the track, and the easiest way to do that is to look for the longest run of self-sync on the track
    // And then we obviously wrap around to the start of the buffer if we reach the end
    uint32_t startBit = 0; // The bit position of bit 0 of the track; assume it's 0 at first
    uint32_t longestSyncRun = 0; // The length of the longest run of self-sync we've found so far
    uint32_t syncRunStart = 0; // The bit position of the start of the current run of self-sync
    uint32_t syncRunLength = 0; // The length of the current run of self-sync
    uint32_t bitPointer = 0; // Our current bit position in the GCR track buffer
    while (bitPointer < bitCount) {
        // Go through the whole track and look for any runs of self-sync
        bool isSyncRun = true; // Assume we're in a run of self-sync until proven otherwise
        for (uint32_t i = 0; i < 10; i++) {
            // Check if the next 10 bits are all 1's; if not, then this isn't a run of self-sync
            uint32_t bitIndex = (bitPointer + i) % bitCount; // Wrap around to the start of the buffer if we reach the end
            if (((gcrTrackBuffer[bitIndex >> 3] >> (7 - (bitIndex & 7))) & 1) != (i < 8)) {
                isSyncRun = false;
                break;
            }
        }
        if (isSyncRun) {
            // If we found a run of self-sync, then we need to either start a new run or continue the current one
            if (syncRunLength == 0) {
                syncRunStart = bitPointer; // If it's a new run, then store the start position
            }
            syncRunLength++; // And increment the length of the current run
            // If the current run is longer than the longest one we've found so far, update longestSyncRun and startBit accordingly
            if (syncRunLength > longestSyncRun) {
                longestSyncRun = syncRunLength;
                startBit = syncRunStart;
            }
            // And finally, skip ahead by 10 bits since we know they're all self-sync and we don't need to check them again
            bitPointer += 10;
        } else {
            // If it wasn't self-sync, reset the current run length and move on to check the next bit
            syncRunLength = 0;
            bitPointer++;
        }
    }

    uint32_t nibPointer = 0; // The current byte position in the NIB track buffer
    uint8_t shiftReg = 0; // The shift register
    bitPointer = startBit; // Start processing the GCR track buffer at the first bit of the track that we identified above
    // Iterate through all the bits in the track buffer, limiting ourselves to bitCount bits so that we don't look at any unused parts of the buffer
    for (uint32_t i = 0; i < bitCount; i++) {
        // First, check to be sure that the nibPointer hasn't overflowed the NIB track buffer
        if (nibPointer >= NIB_TRACK_SIZE_BYTES) {
            return nibPointer;
        }
        // Otherwise, get the next GCR bit and shift it into the shift register
        shiftReg <<= 1;
        shiftReg |= ((gcrTrackBuffer[bitPointer >> 3] >> (7 - (bitPointer & 7))) & 1);
        // If the MSB of the shift register is set, then write it out to the nibTrackBuffer and reset it to 0x00
        if (shiftReg & 0x80) {
            nibTrackBuffer[nibPointer++] = shiftReg;
            shiftReg = 0;
        }
        // And then move onto the next bit, making sure to account for wraparound if necessary
        bitPointer += 1;
        if (bitPointer >= bitCount) {
            bitPointer = 0;
        }
    }
    return nibPointer; // If we made it here, then we successfully compressed the track, so return the number of bytes written
}