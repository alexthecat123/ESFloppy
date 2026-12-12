#include <Arduino.h>
#include "smartPortUtils.h"
#include "types.h"

// This source file contains a bunch of low-level and helper routines for ESFloppy's SmartPort interface

// These are the timings (in CPU cycles) for the different bit reception cells that we can encounter during a write
// This works just like DCD, except with the extended 4us bit time used by the Apple II instead of 2us used everywhere else
#define SP_BIT_TIME_1 1440 // 4us with some tolerance (1.5 bit cells)
#define SP_BIT_TIME_01 2400 // 8us with some tolerance (2.5 bit cells)
#define SP_BIT_TIME_001 3360 // 12us with some tolerance (3.5 bit cells)
#define SP_BIT_TIME_0001 4320 // 16us with some tolerance (4.5 bit cells)
#define SP_BIT_TIME_00001 5280 // 20us with some tolerance (5.5 bit cells)
#define SP_BIT_TIME_000001 6240 // 24us with some tolerance (6.5 bit cells)
#define SP_BIT_TIME_0000001 7200 // 28us with some tolerance (7.5 bit cells)
#define SP_BIT_TIME_00000001 8160 // 32us with some tolerance (8.5 bit cells)

// Encodes a "real" 7-byte data group into its corresponding 8-byte SP data group
// This function works for encoding both the 7-byte groups and odd groups; just specify how many bytes are in the group with groupSize
__attribute__((optimize("Ofast"))) IRAM_ATTR void encodeSPData(uint8_t *inData, uint8_t *outData, uint32_t groupSize) {
    // Start by ensuring the groupSize is valid; if it's not between 1 and 7 (inclusive), then we have a problem
    if (groupSize < 1 || groupSize > 7) {
        // So just fill the outData buffer with 0xFF (there isn't really a good reason for this, but why not) and return
        for (uint32_t i = 0; i < 8; i++) {
            outData[i] = 0xFF;
        }
        return;
    }
    // Otherwise, we can go ahead and encode the data
    outData[0] = 0x80; // Don't forget to set the high bit of the MSB byte so that the IWM is happy
    for (uint32_t i = 0; i < groupSize; i++) {
        // Now, for each byte in the input data, extract the MSB and put it in the appropriate bit of outData[0]
        // The MSB of inData[i] goes into bit (6 - i) of outData[0]
        outData[0] |= (inData[i] & 0x80) ? (1 << (6 - i)) : 0;
        // And then the low 7 bits of inData[i] go into outData[i + 1]
        outData[i + 1] = inData[i] & 0x7F;
        outData[i + 1] |= 0x80; // Don't forget to set the high bit of each outData byte for the IWM
    }
}

// Decodes an 8-byte SP data group back into its corresponding 7-byte "real" data group
// As with encodeSPData, this also works with odd groups
__attribute__((optimize("Ofast"))) IRAM_ATTR void decodeSPData(uint8_t *inData, uint8_t *outData, uint32_t groupSize) {
    // As you'd expect, decoding is the same as what we just did but in reverse; start with the groupSize check again
    if (groupSize < 1 || groupSize > 7) {
        for (uint32_t i = 0; i < 7; i++) {
            outData[i] = 0xFF;
        }
        return;
    }
    // Iterate through all of the bytes in the group again
    for (uint32_t i = 0; i < groupSize; i++) {
        // The MSB of outData[i] comes from bit (6 - i) of inData[0]
        outData[i] = (inData[0] & (1 << (6 - i))) ? 0x80 : 0x00;
        // And the low 7 bits of outData[i] come from inData[i + 1]
        outData[i] |= inData[i + 1] & 0x7F;
    }
}

// Transmits a single byte of encoded SP data to the host over RDA
__attribute__((optimize("Ofast"))) IRAM_ATTR void transmitSPData(uint8_t transmitData) {
    // This is essentially a copy-past of the transmitDCDData function, just with the bit times stretched from 2us to 4us
    // There are a couple differences though; the line idles low instead of high, a 1 is a rising edge not a falling edge, and the edge can happen anytime in the bit time
    // Let's transmit the edge 240 cycles (1us) into the bit time and have it last for 1us from there
    uint32_t bitCounter = 0; // The current bit we're transmitting
    static uint32_t lastEdgeTime = 0; // The time of the last edge we transmitted
    if (esp_cpu_get_cycle_count() - lastEdgeTime > 960) {
        // If we've been away from this loop for more than one bit time, reset lastEdgeTime to now so that we don't rapidly send out a ton of bits without delay
        lastEdgeTime = esp_cpu_get_cycle_count();
        REG_WRITE(GPIO_OUT_W1TC_REG, 1 << RDA); // And make sure that RDA is low before we start transmitting
    }

    while (bitCounter < 8) {
        // If we haven't transmitted all 8 bits yet, then we need to check if it's time to transmit the next bit
        if (esp_cpu_get_cycle_count() - lastEdgeTime >= 240) {
            // If 1us has passed since the start of the bit time, then we need to check and see if we need to transmit a 1 or a 0
            if (transmitData & (1 << (7 - bitCounter))) {
                // If the current bit is a 1, then we need to transmit a rising edge
                REG_WRITE(GPIO_OUT_W1TS_REG, 1 << RDA);
                // Now wait another 1us and then set RDA back low again
                while (esp_cpu_get_cycle_count() - lastEdgeTime < 480);
                REG_WRITE(GPIO_OUT_W1TC_REG, 1 << RDA);
            }
            // Otherwise, just leave it alone; it's already low to represent a 0

            // Now wait another 2us to get through the second part of the bit time
            while (esp_cpu_get_cycle_count() - lastEdgeTime < 960);
            lastEdgeTime += 960; // Update the last edge time to now
            bitCounter++; // Also increment the bit counter to move on to the next bit
        }
    }
}

// Receives a single byte of encoded SP data from the host over WRD
// If forceReset is true, then the function's internal timers will be reset to prevent spurious data from being received
__attribute__((optimize("Ofast"))) IRAM_ATTR uint8_t receiveSPData(bool forceReset) {
    // This is pretty much a 1:1 copy-paste of receiveDCDData from the DCD code, just with the bus exit conditions changed and the bit times increased
    uint8_t receivedData = 0x01; // The byte of data that we received from the host; start it at 1 since the high bit is always set
    uint32_t bitCounter = 1; // The current bit we're receiving; start it at 1 since we assume that we've already received the high bit
    // Whether or not an edge is pending from a previous call of the function
    // This is used since the only way to know when one byte ends is to start reading into the next one, and we need to remember that we saw an edge in that next byte
    static bool edgePending = false;
    static uint32_t pendingEdgeTime; // The time at which the pending edge was seen
    uint32_t lastEdgeTime = esp_cpu_get_cycle_count(); // The time at which the last edge was seen
    uint32_t currentTime; // The current time in CPU cycles
    uint32_t currGPIO = REG_READ(GPIO_IN_REG); // The current state of the GPIO pins
    uint32_t prevGPIO = currGPIO; // And their previous states

    // First up, check to see if the caller is trying to reset us; if so, then set edgePending false so we don't try to trigger on a nonexistent pending edge from a previous call
    if (forceReset) {
        edgePending = false;
        return 0x00; // Return now so that we don't try to receive any data; we're just trying to get reset here
    }

    // Then check to see if an edge is pending from a previous function call
    if (edgePending) {
        // If so, then we need to update lastEdgeTime to pendingEdgeTime to pretend like we just saw that edge in the current function call
        lastEdgeTime = pendingEdgeTime;
        edgePending = false; // And clear the pending edge flag since we've now handled it
    } else {
        // Otherwise, we need to wait for the first edge to come in; we don't want to start sampling until we have a first edge to use as a reference
        while (1) {
            currGPIO = REG_READ(GPIO_IN_REG); // Read the current state of the GPIO pins
            if ((currGPIO & (1 << WRD)) != (prevGPIO & (1 << WRD))) {
                // If we see an edge on WRD, then we can break out of this loop and start receiving data
                lastEdgeTime = esp_cpu_get_cycle_count(); // And record the time of that edge
                prevGPIO = currGPIO;
                break;
            }
            // If it's been more than 32us and we still haven't seen an edge, then just return 0x00 and let the caller call us again
            if (esp_cpu_get_cycle_count() - lastEdgeTime > SP_BIT_TIME_00000001) {
                return 0x00;
            }
            // Another instance in which we need to break (and actually return) is if the host tries to reset us, the handshake is aborted, or the bus gets disabled
            // I'll check each of these separately to avoid confusion; start with the PH[3:0] = 0101 reset sequence and return 0x00 if we see it
            if (!(currGPIO & (1 << PH3)) && (currGPIO & (1 << PH2)) && !(currGPIO & (1 << PH1)) && (currGPIO & (1 << PH0))) {
                return 0x00;
            }
            // Now check for the handshake abort condition, which is if REQ is no longer high
            if (!(currGPIO & (1 << PH0))) {
                return 0x00;
            }
            // And finally, check if the bus got disabled, which is indicated by either PH1 or PH3 being low
            if (!(currGPIO & (1 << PH1)) || !(currGPIO & (1 << PH3))) {
                return 0x00;
            }
            prevGPIO = currGPIO; // Otherwise, update prevGPIO to the current state for the next iteration
        }
    }

    // When we get here, we should have a valid lastEdgeTime to use as a reference for receiving the rest of the bits
    while (bitCounter < 8) {
        // Keep receiving bits until we've received all 8 bits of the byte
        // First up, wait for the next WRD edge to come in; this is pretty much the exact same while (1) loop as above
        while (1) {
            currGPIO = REG_READ(GPIO_IN_REG);
            if ((currGPIO & (1 << WRD)) != (prevGPIO & (1 << WRD))) {
                currentTime = esp_cpu_get_cycle_count();
                break;
            }
            // If it's been more than 32us since the last edge, then just fill the rest of the byte with zeros and return it
            if (esp_cpu_get_cycle_count() - lastEdgeTime > SP_BIT_TIME_00000001) {
                receivedData <<= (8 - bitCounter);
                return receivedData;
            }
            // Also check the same bus exit conditions that we checked earlier and return if they're met
            if (!(currGPIO & (1 << PH3)) && (currGPIO & (1 << PH2)) && !(currGPIO & (1 << PH1)) && (currGPIO & (1 << PH0))) {
                return 0x00;
            }
            if (!(currGPIO & (1 << PH0))) {
                return 0x00;
            }
            if (!(currGPIO & (1 << PH1)) || !(currGPIO & (1 << PH3))) {
                return 0x00;
            }
            prevGPIO = currGPIO;
        }

        // Once we've seen an edge, we need to figure out how many bit times have passed since the last edge
        uint32_t bitTimes;
        // Just compute the current edge vs previous edge delta and compare it to each of the possible bit times
        if (currentTime - lastEdgeTime < SP_BIT_TIME_1) {
            // And set bitTimes accordingly
            bitTimes = 1;
        } else if (currentTime - lastEdgeTime < SP_BIT_TIME_01) {
            bitTimes = 2;
        } else if (currentTime - lastEdgeTime < SP_BIT_TIME_001) {
            bitTimes = 3;
        } else if (currentTime - lastEdgeTime < SP_BIT_TIME_0001) {
            bitTimes = 4;
        } else if (currentTime - lastEdgeTime < SP_BIT_TIME_00001) {
            bitTimes = 5;
        } else if (currentTime - lastEdgeTime < SP_BIT_TIME_000001) {
            bitTimes = 6;
        } else if (currentTime - lastEdgeTime < SP_BIT_TIME_0000001) {
            bitTimes = 7;
        } else {
            bitTimes = 8;
        }

        // Now that we know how many bit times have elapsed, we can shift the appropriate number of bits into receivedData
        if (bitCounter + bitTimes > 8) {
            // If the number of bits that we would need to shift in is greater than 8, then we ran off the end of the byte
            // Which means that we're done with this byte and we just need to fill the rest of it with zeros
            receivedData <<= (8 - bitCounter); // Shift in the remaining bits as zeros
            bitCounter = 8; // And set the bit counter to 8 to break out of the loop
            // Overrunning the current byte means that we saw an edge in the next byte, so set up edgePending to let the next function call know
            edgePending = true;
            pendingEdgeTime = currentTime;
        } else {
            // Otherwise, we're still safely within the current byte, so just shift in the appropriate number of zero bits with a 1 at the end
            receivedData <<= bitTimes;
            receivedData |= 0x01;
            bitCounter += bitTimes; // Increment the bitCounter by however many bits we just shifted in
            lastEdgeTime = currentTime; // And update the lastEdgeTime to the current time
        }
        prevGPIO = currGPIO; // Update prevGPIO to the current state at the end of each iteration
    }

    // And last but not least, once we've fully accumulated all of our data, return the received byte
    return receivedData;
}

// Takes a buffer of data that we want to send over SP and encodes it into outData, returning the size of the encoded data in bytes
// This function automatically handles the odd groups if the input data isn't a multiple of 7 bytes long
__attribute__((optimize("Ofast"))) IRAM_ATTR uint32_t encodeSPDataBuffer(uint8_t *inData, uint8_t *outData, uint32_t byteCount) {
    uint32_t encodedCount = 0; // The number of encoded bytes we've produced so far
    uint32_t decodedCount = 0; // The number of decoded bytes we've gone through so far
    uint32_t oddCount = byteCount % 7; // The number of (decoded) bytes in the odd group is just byteCount % 7
    // If the oddCount is greater than 0, then we need to encode the odd group first
    if (oddCount > 0) {
        encodeSPData(inData, outData, oddCount);
        encodedCount += oddCount + 1; // The encoded size of the odd group is the decoded size plus 1 for the MSB byte
        decodedCount += oddCount; // The decodedCount just increments by the oddCount
    }
    // And then we can encode the rest of the data in 7-byte groups
    while (decodedCount < byteCount) {
        // Make sure to offset into inData and outData by the number of bytes we've already decoded/encoded
        encodeSPData(inData + decodedCount, outData + encodedCount);
        encodedCount += 8; // Each group encodes into 8 bytes
        decodedCount += 7; // And each of these groups is 7 real decoded bytes long
    }
    return encodedCount; // Return the size of the encoded data once we're done
}

// Does the opposite of encodeDataBuffer; you give it a buffer of encoded SP data and it decodes it into outData
// You have to provide ODDCNT and GRP7CNT so that it knows how many odd bytes and 7-byte groups there are, since this isn't directly recoverable from the encoded data
__attribute__((optimize("Ofast"))) IRAM_ATTR uint32_t decodeSPDataBuffer(uint8_t *inData, uint8_t *outData, uint8_t ODDCNT, uint8_t GRP7CNT) {
    // As with several functions in this file, this is quite similar to its encode counterpart, just in reverse
    uint32_t decodedCount = 0; // The number of decoded bytes we've produced so far
    uint32_t encodedCount = 0; // The number of encoded bytes we've gone through so far
    // Mask off the high bits of ODDCNT and GRP7CNT since it'll always be set thanks to the IWM
    // And also cap them to their max values of 6 and 73
    uint8_t oddCnt = ODDCNT & 0x7F;
    uint8_t grp7Cnt = GRP7CNT & 0x7F;
    if (oddCnt > 6) {
        oddCnt = 6;
    }
    if (grp7Cnt > 73) {
        grp7Cnt = 73;
    }
    // Start by decoding the odd group if there is one
    if (oddCnt > 0) {
        decodeSPData(inData, outData, oddCnt); // The decoded size of the odd group is whatever's specified by oddCnt
        decodedCount += oddCnt; // Increment the decodedCount by the decoded size of the odd group
        encodedCount += oddCnt + 1; // And the encodedCount by the raw size of the odd group (the decoded size plus 1 for the MSB byte)
    }
    // Now decode the rest of the data 8 bytes (7 decoded bytes) at a time
    for (uint32_t i = 0; i < grp7Cnt; i++) {
        decodeSPData(inData + encodedCount, outData + decodedCount);
        decodedCount += 7;
        encodedCount += 8;
    }
    return decodedCount; // Return the size of the decoded data once we're done
}

// Computes and returns the checksum of the given SP packet
// Returns the checksum as 2 bytes with the even bits of the checksum in one byte and the odd bits in the other, as explained in the spec in SmartPortInterface.cpp
__attribute__((optimize("Ofast"))) IRAM_ATTR void computeSPChecksum(SmartPortPacket *packet, uint8_t *checksum) {
    // Start by decoding the packet data into a temp buffer; for whatever reason, the checksum is computed on the decoded data not the encoded data
    uint8_t tempBuffer[517]; // The max size of the decoded data is 517 bytes (73 7-byte groups and 6 odd bytes)
    // If ODDCNT is greater than 6 or GRP7CNT is greater than 73, then we might not have room for all the data in our tempBuffer
    // So cap both of those values if they end up being too big
    uint32_t oddCnt = packet->ODDCNT & 0x7F;
    uint32_t grp7Cnt = packet->GRP7CNT & 0x7F;
    if (oddCnt > 6) {
        oddCnt = 6;
    }
    if (grp7Cnt > 73) {
        grp7Cnt = 73;
    }
    uint32_t decodedDataSize = decodeSPDataBuffer(packet->data, tempBuffer, oddCnt, grp7Cnt);
    // Now we can compute the checksum pretty easily; it's just an XOR of all the bytes in between PBEGIN and the checksum itself
    uint8_t rawChecksum = 0x00;
    for (uint32_t i = 0; i < 7; i++) {
        // Start by XORing the 7 bytes of the packet header
        rawChecksum ^= ((uint8_t*)packet)[i + 7]; // The first 7 bytes of the packet are the self-sync sequence and PBEGIN, so we skip those
    }
    // Then do the decoded data
    for (uint32_t i = 0; i < decodedDataSize; i++) {
        rawChecksum ^= tempBuffer[i];
    }
    // And finally, split the raw checksum into even and odd bits and return them in the form:
        // checksum[0] = 1 bit6 1 bit4 1 bit2 1 bit0
        // checksum[1] = 1 bit7 1 bit5 1 bit3 1 bit1
    // The 0xAA ensures that the high bit and all of the odd bits are set to 1
    checksum[0] = 0xAA | (rawChecksum & 0x55);
    checksum[1] = 0xAA | ((rawChecksum & 0xAA) >> 1);
}

// Validates that the checksum of the given packet matches the checksum bytes at the end of the packet
// This function automatically handles the "checksum is invalid when payload is between 0x100 and 0x1FF" case and returns true all the time in this situation
__attribute__((optimize("Ofast"))) IRAM_ATTR bool validateSPChecksum(SmartPortPacket *packet) {
    // First, cap ODDCNT and GRP7CNT to our max values of 6 and 73 respectively
    uint32_t oddCnt = packet->ODDCNT & 0x7F;
    uint32_t grp7Cnt = packet->GRP7CNT & 0x7F;
    if (oddCnt > 6) {
        oddCnt = 6;
    }
    if (grp7Cnt > 73) {
        grp7Cnt = 73;
    }

    // Next, check to see if the payload size is in the invalid range and always return true if so
    // The payload size that we go off of is the DECODED size, not the encoded size
    uint32_t payloadSize = oddCnt + (grp7Cnt * 7);
    if (payloadSize >= 0x100 && payloadSize <= 0x1FF) {
        return true;
    }
    // Otherwise, this function is incredibly simple; just call computeSPChecksum and then compare its result to the checksum bytes in the packet
    uint8_t computedChecksum[2];
    computeSPChecksum(packet, computedChecksum);
    // The checksum bytes are the last 2 bytes of the packet data right before PEND, so just find the end of the encoded data and that's where they'll be
    // The end of the data is all the odd bytes (1 byte for the MSB and ODDCNT more bytes) plus 8 bytes for each of the GRP7CNT groups
    uint32_t dataEnd = (grp7Cnt * 8 + oddCnt + (oddCnt ? 1 : 0));
    return (computedChecksum[0] == packet->data[dataEnd]) && (computedChecksum[1] == packet->data[dataEnd + 1]);
}

// Transmits an entire SP packet to the host over RDA
// Returns true if the packet is fully sent and false if we abort before it's done
__attribute__((optimize("Ofast"))) IRAM_ATTR bool sendSPPacket(SmartPortPacket *packet) {
    uint32_t packetPointer = 0; // The current byte of the packet that we're sending
    // Compute the length of the packet so we know when to stop sending
    // The length is 6 self-sync bytes, 8 header bytes, the encoded data bytes, 2 checksum bytes, and 1 PEND byte
    uint32_t packetLength = 6 + 8 + ((packet->GRP7CNT & 0x7F) * 8 + (packet->ODDCNT & 0x7F) + ((packet->ODDCNT & 0x7F) ? 1 : 0)) + 2 + 1;
    while(1) {
        // Keep sending the bytes of the packet until we get to the end, or an abort condition is met
        // Start with the abort conditions, which should all make us return false
        // We should abort if the host tries to reset us, the handshake is aborted, or the bus gets disabled
        // First up, check for the PH[3:0] = 0101 reset sequence and return false if we see it
        uint32_t currGPIO = REG_READ(GPIO_IN_REG);
        if (!(currGPIO & (1 << PH3)) && (currGPIO & (1 << PH2)) && !(currGPIO & (1 << PH1)) && (currGPIO & (1 << PH0))) {
            return false;
        }
        // Now check for the handshake abort condition, which is if REQ is no longer high
        if (!(currGPIO & (1 << PH0))) {
            return false;
        }
        // And finally, check if the bus got disabled, which is indicated by either PH1 or PH3 being low
        if (!(currGPIO & (1 << PH1)) || !(currGPIO & (1 << PH3))) {
            return false;
        }

        // If we didn't abort, then we can send the actual data
        if (packetPointer < packetLength) {
            // If we haven't sent all the bytes yet, then just send the next byte and increment packetPointer
            transmitSPData(((uint8_t*)packet)[packetPointer]);
            packetPointer++;
        } else {
            // Otherwise, we've sent all the bytes and can return true to indicate that we're done
            return true;
        }
    }
    // We shouldn't ever end up here, but if we do, then return false
    return false;
}

// Reads in an entire SP packet from the host
// Returns true if the packet was fully received, and false if the host aborted before we got the whole thing
// Also returns the number of encoded data bytes that were received in the packet in dataSize
__attribute__((optimize("Ofast"))) IRAM_ATTR bool receiveSPPacket(SmartPortPacket *packet, uint32_t *dataSize) {
    bool packetStarted = false; // Whether we've started receiving the packet yet or are still sifting through the self-sync bytes
    bool receivingHeader = true; // Whether we're still receiving the header or are now receiving the data/checksum/PEND bytes
    uint32_t totalDataBytes = 0; // The total number of data bytes that we need to receive in this packet
    uint32_t packetPointer = 7; // The current byte of the packet that we're receiving; it starts at 7 because the first 7 bytes of the packet are self-sync and PBEGIN, which we handle separately
    receiveSPData(true); // Also reset receiveSPData's internal state
    // Now start reading in the bytes of the packet until we have a complete packet
    while (1) {
        // We want to return immediately with an unfinished packet if the host tries to reset us, the handshake is aborted, or the bus gets disabled
        // First up, check for the PH[3:0] = 0101 reset sequence and return false if we see it
        uint32_t currGPIO = REG_READ(GPIO_IN_REG);
        if (!(currGPIO & (1 << PH3)) && (currGPIO & (1 << PH2)) && !(currGPIO & (1 << PH1)) && (currGPIO & (1 << PH0))) {
            return false;
        }
        // Now check for the handshake abort condition, which is if REQ is no longer high
        if (!(currGPIO & (1 << PH0))) {
            return false;
        }
        // And finally, check if the bus got disabled, which is indicated by either PH1 or PH3 being low
        if (!(currGPIO & (1 << PH1)) || !(currGPIO & (1 << PH3))) {
            return false;
        }

        // If all that passed, then we can go ahead and continue reading data
        if (!packetStarted) {
            // If we haven't yet started receiving the packet yet, then it means we're still in the self-sync bytes that come beore PBEGIN
            // So read the next byte and check to see if it's PBEGIN (0xC3)
            uint8_t nextByte = receiveSPData();
            // If it is, then we can stick it into the packet and set packetStarted to true
            if (nextByte == 0xC3) {
                packetStarted = true;
                packet->PBEGIN = nextByte;
            }
        } else {
            // If we have in fact started receiving the packet, then we can be in one of two states
            // Either we're still receiving the header, or we're receiving the data/checksum/PEND bytes
            if (receivingHeader) {
                // If we're receiving the header, then we just need to keep reading in bytes and incrementing packetPointer until it hits 14
                if (packetPointer < 14) {
                    uint8_t nextByte = receiveSPData();
                    ((uint8_t*)packet)[packetPointer] = nextByte;
                    packetPointer++;
                } else {
                    // Otherwise, we've finished receiving the header and can now move on to receiving the data/checksum/PEND bytes
                    // But first, we need to compute the total number of data bytes that we need to receive
                    // This is ODDCNT + 1 (for the MSB byte) + GRP7CNT * 8 (for the 7-byte groups)
                    // And don't forget to add 3 more bytes for the checksum and PEND
                    // Also mask off the high bits of ODDCNT and GRP7CNT since they'll always be set thanks to the IWM
                    // And cap them to 6 and 73 respectively so that we don't overflow our packet buffer
                    uint8_t oddCount = packet->ODDCNT & 0x7F;
                    uint8_t grp7Count = packet->GRP7CNT & 0x7F;
                    if (oddCount > 6) {
                        oddCount = 6;
                    }
                    if (grp7Count > 73) {
                        grp7Count = 73;
                    }
                    totalDataBytes = oddCount + (oddCount ? 1 : 0) + (grp7Count * 8) + 3;
                    *dataSize = totalDataBytes - 3; // Go ahead and return the total data size at this point too; subtract the 3 checksum/PEND bytes
                    receivingHeader = false;
                }
            } else {
                // If we're done with the header and are receiving the data, then just keep receiving until packetPointer - 14 == totalDataBytes
                if (packetPointer - 14 < totalDataBytes) {
                    uint8_t nextByte = receiveSPData();
                    ((uint8_t*)packet)[packetPointer] = nextByte;
                    packetPointer++;
                } else {
                    // If we've received all the data, then we can return true to indicate that we have a full packet
                    return true;
                }
            }
        }
    }
    // It should be impossible to end up here, but return false if we somehow do
    return false;
}

// Validates the integrity of the given SP packet and returns the appropriate SPStatus code depending on its validity
__attribute__((optimize("Ofast"))) IRAM_ATTR SPStatus validateSPPacket(SmartPortPacket *packet, uint8_t expectedType) {
    // There are several things that we need to check to validate the packet, so let's go through them one by one
    // First up, validate the packet's checksum; if it's invalid, then return Status_BUSERR
    if (!validateSPChecksum(packet)) {
        return Status_BUSERR;
    }

    // Otherwise, keep going; check the packet's SRC field to make sure it's coming from the host (0x80)
    // I don't know how it could possibly come from anywhere else, but this field exists, so might as well check
    if (packet->SRC != 0x80) {
        return Status_BADCMD;
    }

    // Next, check the packet's TYPE field to make sure that it's the same as the expectedType that was passed in
    // Given that the high nibble of the TYPE field could be either 0x8 or 0xC, only compare the low nibble to expectedType
    if ((packet->TYPE & 0x0F) != (expectedType & 0x0F)) {
        return Status_BADCMD;
    }

    // Next, ensure that the AUX type is either normal (0x80) or extended (0xC0); anything else is invalid
    if (packet->AUX != 0x80 && packet->AUX != 0xC0) {
        return Status_BADCMD;
    }

    // And finally, ensure that the packet's STAT field is Status_OK (0x80); the host should never send us nonzero status
    if (packet->STAT != Status_OK) {
        return Status_BADCMD;
    }

    // If none of the above checks failed, then the packet is valid and we can return Status_OK
    return Status_OK;
}

// Creates a new SP packet in packet with the given parameters, auto-encoding the data payload and computing the checksum for you
__attribute__((optimize("Ofast"))) IRAM_ATTR void createSPPacket(SmartPortPacket *packet, uint8_t DEST, uint8_t SRC, uint8_t TYPE, uint8_t AUX, uint8_t STAT, uint8_t *data, uint32_t dataSize) {
    // Let's do the annoying bit first; encode the data payload into the packet's data field and set ODDCNT and GRP7CNT accordingly
    // First up, cap dataSize at 517 bytes
    if (dataSize > 517) {
        dataSize = 517;
    }
    // Now compute ODDCNT and GRP7CNT based on dataSize and fill them in
    packet->ODDCNT = (dataSize % 7) | 0x80; // Don't forget to set the high bit
    packet->GRP7CNT = (dataSize / 7) | 0x80;
    // And then encode the data payload itself using our encodeSPDataBuffer function
    uint32_t encodedSize = encodeSPDataBuffer(data, packet->data, dataSize);
    // Now we can fill in the rest of the packet fields, starting with the self-sync sequence and PBEGIN
    packet->selfSync[0] = 0xFF;
    packet->selfSync[1] = 0x3F;
    packet->selfSync[2] = 0xCF;
    packet->selfSync[3] = 0xF3;
    packet->selfSync[4] = 0xFC;
    packet->selfSync[5] = 0xFF;
    packet->PBEGIN = 0xC3;
    // And then everything else from DEST to STAT
    // Just to be safe, OR each of these with 0x80 so that the caller can pass in either the raw or IWM-encoded values and it'll work either way
    packet->DEST = DEST | 0x80;
    packet->SRC = SRC | 0x80;
    packet->TYPE = TYPE | 0x80;
    packet->AUX = AUX | 0x80;
    packet->STAT = STAT | 0x80;
    // Fill in the checksum bytes next
    computeSPChecksum(packet, packet->data + encodedSize);
    // And finally, do PEND; it's in the data array past the checksum bytes
    packet->data[encodedSize + 2] = 0xC8;
}