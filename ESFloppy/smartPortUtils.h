#pragma once
#include "types.h"

// Header file that contains all of the low-level and helper routines for the SmartPort interface

// Encodes a "real" 7-byte data group into its corresponding 8-byte SP data group
// This function works for encoding both the 7-byte groups and odd groups; just specify how many bytes are in the group with groupSize
__attribute__((optimize("Ofast"))) IRAM_ATTR void encodeSPData(uint8_t *inData, uint8_t *outData, uint32_t groupSize = 7);

// Decodes an 8-byte SP data group back into its corresponding 7-byte "real" data group
// As with encodeSPData, this also works with odd groups
__attribute__((optimize("Ofast"))) IRAM_ATTR void decodeSPData(uint8_t *inData, uint8_t *outData, uint32_t groupSize = 7);

// Transmits a single byte of encoded SP data to the host over RDA
__attribute__((optimize("Ofast"))) IRAM_ATTR void transmitSPData(uint8_t transmitData);

// Receives a single byte of encoded SP data from the host over WRD
// If forceReset is true, then the function's internal timers will be reset to prevent spurious data from being received
__attribute__((optimize("Ofast"))) IRAM_ATTR uint8_t receiveSPData(bool forceReset = false);

// Takes a buffer of data that we want to send over SP and encodes it into outData, returning the size of the encoded data in bytes
// This function automatically handles the odd groups if the input data isn't a multiple of 7 bytes long
__attribute__((optimize("Ofast"))) IRAM_ATTR uint32_t encodeSPDataBuffer(uint8_t *inData, uint8_t *outData, uint32_t byteCount);

// Does the opposite of encodeDataBuffer; you give it a buffer of encoded SP data and it decodes it into outData
// You have to provide ODDCNT and GRP7CNT so that it knows how many odd bytes and 7-byte groups there are, since this isn't directly recoverable from the encoded data
__attribute__((optimize("Ofast"))) IRAM_ATTR uint32_t decodeSPDataBuffer(uint8_t *inData, uint8_t *outData, uint8_t ODDCNT, uint8_t GRP7CNT);

// Computes and returns the checksum of the given SP packet
// Returns the checksum as 2 bytes with the even bits of the checksum in one byte and the odd bits in the other, as explained in the spec in SmartPortInterface.cpp
__attribute__((optimize("Ofast"))) IRAM_ATTR void computeSPChecksum(SmartPortPacket *packet, uint8_t *checksum);

// Validates that the checksum of the given packet matches the checksum bytes at the end of the packet
// This function automatically handles the "checksum is invalid when payload is between 0x100 and 0x1FF" case and returns true all the time in this situation
__attribute__((optimize("Ofast"))) IRAM_ATTR bool validateSPChecksum(SmartPortPacket *packet);

// Transmits an entire SP packet to the host over RDA
// Returns true if the packet is fully sent and false if we abort before it's done
__attribute__((optimize("Ofast"))) IRAM_ATTR bool sendSPPacket(SmartPortPacket *packet);

// Reads in an entire SP packet from the host
// Returns true if the packet was fully received, and false if the host aborted before we got the whole thing
// Also returns the number of encoded data bytes that were received in the packet in dataSize
__attribute__((optimize("Ofast"))) IRAM_ATTR bool receiveSPPacket(SmartPortPacket *packet, uint32_t *dataSize);

// Validates the integrity of the given SP packet and returns the appropriate SPStatus code depending on its validity
__attribute__((optimize("Ofast"))) IRAM_ATTR SPStatus validateSPPacket(SmartPortPacket *packet, uint8_t expectedType);

// Creates a new SP packet in packet with the given parameters, auto-encoding the data payload and computing the checksum for you
__attribute__((optimize("Ofast"))) IRAM_ATTR void createSPPacket(SmartPortPacket *packet, uint8_t DEST, uint8_t SRC, uint8_t TYPE, uint8_t AUX, uint8_t STAT, uint8_t *data, uint32_t dataSize);