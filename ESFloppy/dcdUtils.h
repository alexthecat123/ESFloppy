#pragma once
#include "types.h"

// Header file for the low-level DCD disk routines

// Encodes a "real" 7-byte data group into its corresponding 8-byte DCD data group
__attribute__((optimize("Ofast"))) IRAM_ATTR void encodeDCDData(uint8_t *inData, uint8_t *outData);

// Decodes an 8-byte DCD data group back into its corresponding 7-byte "real" data group
__attribute__((optimize("Ofast"))) IRAM_ATTR void decodeDCDData(uint8_t *inData, uint8_t *outData);

// Transmits a single byte of encoded DCD data to the host over RDA
__attribute__((optimize("Ofast"))) IRAM_ATTR void transmitDCDData(uint8_t transmitData);

// Receives a single byte of encoded DCD data from the host over WRD
// If groupStart is true, then we treat a DCD_Holdoff within the start-of-group edge wait as a true holdoff and return 0x00
// But if it's false, then we ignore everything during the edge wait since we're already in the middle of a group
__attribute__((optimize("Ofast"))) IRAM_ATTR uint8_t receiveDCDData(bool groupStart = true);

// Transmits a set of 7-byte DCD data groups (8 bytes when encoded) over RDA
// The number of groups is specified by groupCount, and the data to transmit is stored in dataBuffer, and which group we're on is tracked by nextGroup
// Returns true if the transmission completed successfully, or false if it was aborted due to a bus state change
__attribute__((optimize("Ofast"))) IRAM_ATTR bool transmitDataGroups(uint8_t *dataBuffer, uint32_t groupCount, uint32_t *nextGroup);

// Receives a set of 7-byte DCD data groups (8 bytes when encoded) over WRD
// The number of groups is specified by groupCount, the received data is stored in dataBuffer, and which group we're on is tracked by nextGroup
// Returns true if the reception completed successfully, or false if it was aborted due to a bus state change
__attribute__((optimize("Ofast"))) IRAM_ATTR bool receiveDataGroups(uint8_t *dataBuffer, uint32_t groupCount, uint32_t *nextGroup);

// Computes and returns the checksum across byteCount bytes of data in the given buffer
__attribute__((optimize("Ofast"))) IRAM_ATTR uint8_t computeChecksum(uint8_t *dataBuffer, uint32_t byteCount);

// Validates that the checksum across byteCount bytes of data in the given buffer matches the checksum byte at the end of the buffer
// byteCount should exclude the checksum itself
__attribute__((optimize("Ofast"))) IRAM_ATTR bool validateChecksum(uint8_t *dataBuffer, uint32_t byteCount);