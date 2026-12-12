#include <Arduino.h>
#include "dcdUtils.h"
#include "types.h"

// Source file that contains all of the low-level routines for transmitting/receiving data for DCD disks

// These are the timings (in CPU cycles) for the different bit reception cells that we can encounter during a write
// There are far more possibilities here than the 1, 01, and 001 that are present in GCR because DCD allows up to 8 consecutive 0 bits
// Even though I say "2us", "4us", and so on here, the actual timing values are slightly off from that to account for the Mac's not-quite-2us bit timing
// It probably doesn't really matter, but might as well
#define DCD_BIT_TIME_1 735 // 2us with some tolerance (1.5 bit cells)
#define DCD_BIT_TIME_01 1226 // 4us with some tolerance (2.5 bit cells)
#define DCD_BIT_TIME_001 1716 // 6us with some tolerance (3.5 bit cells)
#define DCD_BIT_TIME_0001 2206 // 8us with some tolerance (4.5 bit cells)
#define DCD_BIT_TIME_00001 2696 // 10us with some tolerance (5.5 bit cells)
#define DCD_BIT_TIME_000001 3186 // 12us with some tolerance (6.5 bit cells)
#define DCD_BIT_TIME_0000001 3677 // 14us with some tolerance (7.5 bit cells)
#define DCD_BIT_TIME_00000001 4167 // 16us with some tolerance (8.5 bit cells)

// Encodes a "real" 7-byte data group into its corresponding 8-byte DCD data group
__attribute__((optimize("Ofast"))) IRAM_ATTR void encodeDCDData(uint8_t *inData, uint8_t *outData) {
    // Remember, when we're encoding data to send to the host, we fill the first 7 bytes with 0x80 | inData[i] >> 1
    // And then the 7th bytes with all of the LSBs, with the LSB of the first byte in bit 0
    outData[7] = 0x80; // Set the high bit of the 8th byte to start
    for (uint32_t i = 0; i < 7; i++) {
        outData[i] = 0x80 | (inData[i] >> 1); // Set each of the first 7 bytes to the MSBs of the input data
        outData[7] |= (inData[i] & 0x01) ? (1 << i) : 0; // And fill the 8th one with the LSBs
    }
}

// Decodes an 8-byte DCD data group back into its corresponding 7-byte "real" data group
__attribute__((optimize("Ofast"))) IRAM_ATTR void decodeDCDData(uint8_t *inData, uint8_t *outData) {
    // Decoding is just encoding but in reverse
    // When we decode, the byte that contains all the LSBs is FIRST, not last, and then all of the data bytes follow
    for (uint32_t i = 0; i < 7; i++) {
        // The high 7 bits of each outData byte are the low 7 bits of the corresponding inData byte
        // And the low bit of each outData byte is the corresponding bit in the first inData byte
        outData[i] = (inData[i + 1] << 1) | ((inData[0] >> i) & 0x01);
    }
}

// Transmits a single byte of encoded DCD data to the host over RDA
__attribute__((optimize("Ofast"))) IRAM_ATTR void transmitDCDData(uint8_t transmitData) {
    // This works just like it does for GCR floppies, except a lot simpler
    // Just transmit the data MSB first, and each bit is 2us long
    // A 1 is represented by a falling edge midway through the 2us (and then a rising edge to reset things), and a 0 is represented by no edge at all
    uint32_t bitCounter = 0; // The current bit we're transmitting
    static uint32_t lastEdgeTime = 0; // The time of the last edge we transmitted
    if (esp_cpu_get_cycle_count() - lastEdgeTime > 480) {
        // If we've been away from this loop for more than one bit time, reset lastEdgeTime to now so that we don't rapidly send out a ton of bits without delay
        lastEdgeTime = esp_cpu_get_cycle_count();
        REG_WRITE(GPIO_OUT_W1TS_REG, 1 << RDA); // And make sure that RDA is high before we start transmitting
    }

    while (bitCounter < 8) {
        // If we haven't transmitted all 8 bits yet, then we need to check if it's time to transmit the next bit
        if (esp_cpu_get_cycle_count() - lastEdgeTime >= 240) {
            // If 1us has passed since the last edge, then we need to check and see if we need to transmit a 1 or a 0
            if (transmitData & (1 << (7 - bitCounter))) {
                // If the current bit is a 1, then we need to transmit a falling edge
                REG_WRITE(GPIO_OUT_W1TC_REG, 1 << RDA);
            } else {
                // And if the current bit is a 0, then send a rising edge
                REG_WRITE(GPIO_OUT_W1TS_REG, 1 << RDA);
            }
            // Now wait another 1us to get through the second half of the bit time, and then send a rising edge to make sure that RDA is back high again
            while (esp_cpu_get_cycle_count() - lastEdgeTime < 480);
            lastEdgeTime += 480; // Update the last edge time to now
            REG_WRITE(GPIO_OUT_W1TS_REG, 1 << RDA);
            // Also increment the bit counter to move on to the next bit
            bitCounter++;
        }
    }
}

// Receives a single byte of encoded DCD data from the host over WRD
// If groupStart is true, then we treat a DCD_Holdoff within the start-of-group edge wait as a true holdoff and return 0x00
// But if it's false, then we ignore everything during the edge wait since we're already in the middle of a group
__attribute__((optimize("Ofast"))) IRAM_ATTR uint8_t receiveDCDData(bool groupStart) {
    uint8_t receivedData = 0x01; // The byte of data that we received from the host; start it at 1 since the high bit is always set
    uint32_t bitCounter = 1; // The current bit we're receiving; start it at 1 since we assume that we've already received the high bit
    // Whether or not an edge is pending from a previous call of the function
    // This is used since the only way to know when one byte ends is to start reading into the next one, and we need to remember that we saw an edge in that next byte
    static bool edgePending = false;
    static uint32_t pendingEdgeTime; // The time at which the pending edge was seen
    uint32_t lastEdgeTime; // The time at which the last edge was seen
    uint32_t currentTime; // The current time in CPU cycles
    uint32_t currGPIO = REG_READ(GPIO_IN_REG); // The current state of the GPIO pins
    uint32_t prevGPIO = currGPIO; // And their previous states

    // First up, check to see if an edge is pending from a previous function call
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
            // Another instance in which we need to break (and actually return) is if the host changes our DCD state
            // The only states in which we should be receiving data are DCD_Data and DCD_Holdoff, so abort if we're in anything else
            uint32_t busState = ((((currGPIO >> PH0) & 0x01)) | (((currGPIO >> PH1) & 0x01) << 1) | (((currGPIO >> PH2) & 0x01) << 2));
            if ((busState != 0x00) && (busState != 0x01)) {
                return 0x00; // Just return 0 if we abort; it doesn't really matter
            }
            // But holdoff is also a special case; if we're at the start of a group, then we need to treat it as a true holdoff and return 0x00, but if we're in the middle of a group, then we just ignore it
            if (groupStart && (busState == 0x00)) {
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
            // There is one big difference here though; we want to time out and return if it's been a while without any edges
            if (esp_cpu_get_cycle_count() - lastEdgeTime > DCD_BIT_TIME_00000001) {
                // If it's been more than 16us since the last edge, then just fill the rest of the byte with zeros and return it
                receivedData <<= (8 - bitCounter);
                return receivedData;
            }
            uint32_t busState = ((((currGPIO >> PH0) & 0x01)) | (((currGPIO >> PH1) & 0x01) << 1) | (((currGPIO >> PH2) & 0x01) << 2));
            if ((busState != 0x00) && (busState != 0x01)) {
                // Also, when we return early if the bus state changes, make sure to fill the rest of the byte with zeros before returning
                // The Mac stops reading very quickly after the last edge, so an "early return" here is actually valid in a lot of cases, and we need to give it a full byte
                receivedData <<= (8 - bitCounter);
                return receivedData; // Return that instead of returning 0 since this is a valid exit condition
            }
            prevGPIO = currGPIO;
        }

        // Once we've seen an edge, we need to figure out how many bit times have passed since the last edge
        uint32_t bitTimes;
        // Just compute the current edge vs previous edge delta and compare it to each of the possible bit times
        if (currentTime - lastEdgeTime < DCD_BIT_TIME_1) {
            // And set bitTimes accordingly
            bitTimes = 1;
        } else if (currentTime - lastEdgeTime < DCD_BIT_TIME_01) {
            bitTimes = 2;
        } else if (currentTime - lastEdgeTime < DCD_BIT_TIME_001) {
            bitTimes = 3;
        } else if (currentTime - lastEdgeTime < DCD_BIT_TIME_0001) {
            bitTimes = 4;
        } else if (currentTime - lastEdgeTime < DCD_BIT_TIME_00001) {
            bitTimes = 5;
        } else if (currentTime - lastEdgeTime < DCD_BIT_TIME_000001) {
            bitTimes = 6;
        } else if (currentTime - lastEdgeTime < DCD_BIT_TIME_0000001) {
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

static uint32_t prevGPIO = 0; // The previous state of the GPIO pins; used to detect when the host moves to the next drive in the chain

// Transmits a set of 7-byte DCD data groups (8 bytes when encoded) over RDA
// The number of groups is specified by groupCount, and the data to transmit is stored in dataBuffer, and which group we're on is tracked by nextGroup
// Returns true if the transmission completed successfully, or false if it was aborted due to a bus state change
__attribute__((optimize("Ofast"))) IRAM_ATTR bool transmitDataGroups(uint8_t *dataBuffer, uint32_t groupCount, uint32_t *nextGroup) {
    bool seenHoldoff = false; // Whether or not we've seen a holdoff on the bus while in the middle of transmitting data
    prevGPIO = REG_READ(GPIO_IN_REG); // Make sure that prevGPIO is up to date
    // Iterate over all of the groups starting with nextGroup so we can resume from where we left off if we had to return early
    while (*nextGroup < groupCount) {
        // Start by checking one of several abort conditions that would make us stop transmitting data and return early
        uint32_t currGPIO = REG_READ(GPIO_IN_REG);
        // The first is if we get deselected (DR1 goes high)
        if (currGPIO & (1 << DR1)) {
            return false;
        }
        // The second is if the host tries to move to the next drive in the chain (rising edge on PH3)
        if ((currGPIO & (1 << PH3)) && !(prevGPIO & (1 << PH3))) {
            return false;
        }
        // And the third is if we've moved out of the DCD_Data state, which is the only one in which we should be transmitting data
        if (((((currGPIO >> PH0) & 0x01)) | (((currGPIO >> PH1) & 0x01) << 1) | (((currGPIO >> PH2) & 0x01) << 2)) != 1) {
            return false;
        }

        // Next, we need to encode the 7-byte data for this group into an 8-byte DCD data group
        uint8_t encodedData[8];
        encodeDCDData(&dataBuffer[*nextGroup * 7], encodedData);
        // And then we can transmit it all using transmitDCDData() for each byte
        // Reset seenHoldoff to false since we're starting a new group
        seenHoldoff = false;
        for (uint32_t i = 0; i < 8; i++) {
            transmitDCDData(encodedData[i]);
            // After each byte, check to see if we've seen a holdoff on the bus and set seenHoldoff to true if so
            // The check at the very start of this function isn't sufficient; we may be in holdoff for such a brief period of time that we only see it if we check after every byte
            currGPIO = REG_READ(GPIO_IN_REG);
            if (((((currGPIO >> PH0) & 0x01)) | (((currGPIO >> PH1) & 0x01) << 1) | (((currGPIO >> PH2) & 0x01) << 2)) == 0) {
                seenHoldoff = true;
            }
        }
        (*nextGroup)++; // Increment to the next group now that we've transmitted this one
        // Check to see if we saw a holdoff during transmission of this group
        if (seenHoldoff) {
            // Start by checking to see if we've finished sending all the groups; if so, then we're done and can return true regardless of holdoff
            if (*nextGroup >= groupCount) {
                return true;
            }
            // Otherwise, check to see if we're still in holdoff or if we've returned back to DCD_Data
            if (((((currGPIO >> PH0) & 0x01)) | (((currGPIO >> PH1) & 0x01) << 1) | (((currGPIO >> PH2) & 0x01) << 2)) == 1) {
                // If we're back into DCD_Data again, then holdoff is already over, so just continue onto the next group and keep transmitting
                // Don't forget to send the 0xAA sync byte first though to indicate to the host that we're resuming transmission
                transmitDCDData(0xAA);
            } else {
                // If we're still in holdoff (or any other state for that matter), then we need to return false so that the caller can call us again once we get back into DCD_Data
                return false;
            }
        }
    }
    // We made it to the end without any of the abort conditions being met, so return true to indicate that we succceeded
    return true;
}

// Receives a set of 7-byte DCD data groups (8 bytes when encoded) over WRD
// The number of groups is specified by groupCount, the received data is stored in dataBuffer, and which group we're on is tracked by nextGroup
// Returns true if the reception completed successfully, or false if it was aborted due to a bus state change
__attribute__((optimize("Ofast"))) IRAM_ATTR bool receiveDataGroups(uint8_t *dataBuffer, uint32_t groupCount, uint32_t *nextGroup) {
    bool seenHoldoff = false; // Whether or not we've seen a holdoff while receiving data
    prevGPIO = REG_READ(GPIO_IN_REG); // Make sure that prevGPIO is up to date
    // Iterate over all of the groups, starting with nextGroup so we can resume from where we left off if we had to return early
    while (*nextGroup < groupCount) {
        // Check the three abort conditions just like for transmitDataGroups and return if any are met
        uint32_t currGPIO = REG_READ(GPIO_IN_REG);
        // First the deselect condition
        if (currGPIO & (1 << DR1)) {
            return false;
        }
        // Second the next-drive condition
        if ((currGPIO & (1 << PH3)) && !(prevGPIO & (1 << PH3))) {
            return false;
        }
        // And third, the "we moved out of DCD_Data" condition
        if (((((currGPIO >> PH0) & 0x01)) | (((currGPIO >> PH1) & 0x01) << 1) | (((currGPIO >> PH2) & 0x01) << 2)) != 1) {
            return false;
        }
        // Now receive the 8 bytes of encoded data for this group
        // Also reset seenHoldoff to false since we're starting a new group
        seenHoldoff = false;
        uint8_t encodedData[8];
        for (uint32_t i = 0; i < 8; i++) {
            encodedData[i] = receiveDCDData((i == 0 ? true : false)); // Pass true for groupStart on the first byte, and false for the rest
            // If receiveDCDData() returned 0x00 and it was byte 0 of the group, then we saw a holdoff and need to return false
            if ((encodedData[i] == 0x00) && (i == 0)) {
                return false;
            }
            // After each byte, check to see if we've seen a holdoff on the bus and set seenHoldoff to true if so
            // As with transmitDataGroups, we have to do this after every byte in case the holdoff pulse is really brief
            currGPIO = REG_READ(GPIO_IN_REG);
            if (((((currGPIO >> PH0) & 0x01)) | (((currGPIO >> PH1) & 0x01) << 1) | (((currGPIO >> PH2) & 0x01) << 2)) == 0) {
                seenHoldoff = true;
            }
        }
        // And then decode them into our 7-byte data group, sticking them into the appropriate place in dataBuffer
        decodeDCDData(encodedData, &dataBuffer[*nextGroup * 7]);
        (*nextGroup)++; // Increment to the next group now that we've received this one
        // Now check to see if we saw a holdoff during reception of this group
        if (seenHoldoff) {
            // If so, first just see if we're done receiving all of the groups and return true if so
            // If we're done, then holdoff doesn't matter
            if (*nextGroup >= groupCount) {
                return true;
            }
            // Otherwise, check to see if we're still in holdoff or if we've returned back to DCD_Data
            if (((((currGPIO >> PH0) & 0x01)) | (((currGPIO >> PH1) & 0x01) << 1) | (((currGPIO >> PH2) & 0x01) << 2)) == 1) {
                // If we're back into DCD_Data again, then holdoff is already over, so continue with receiving the next group
                // Receive the dummy 0xAA sync byte first, and abort if we don't get it since that means the host screwed up the transfer
                if (receiveDCDData() != 0xAA) {
                    return false;
                }
            } else {
                // If we're still in holdoff or any other state, return false so the caller can handle it
                return false;
            }
        }
    }
    // Finally, return true if we made it to the end
    return true;
}

// Computes and returns the checksum across byteCount bytes of data in the given buffer
__attribute__((optimize("Ofast"))) IRAM_ATTR uint8_t computeChecksum(uint8_t *dataBuffer, uint32_t byteCount) {
    // Remember that the checksum should make it such that the sum of all bytes in the buffer (including the checksum) is 0x00
    uint8_t checksum = 0x00;
    for (uint32_t i = 0; i < byteCount; i++) {
        // So just iterate through all the bytes in the buffer and add them up
        checksum += dataBuffer[i];
    }
    // And then subtract that value from 0 to figure out what checksum needs to be added to that to make the sum 0
    return (0x00 - checksum);
}

// Validates that the checksum across byteCount bytes of data in the given buffer matches the checksum byte at the end of the buffer
// byteCount should exclude the checksum itself
__attribute__((optimize("Ofast"))) IRAM_ATTR bool validateChecksum(uint8_t *dataBuffer, uint32_t byteCount) {
    // This is super simple; just call computeChecksum() and then check to see if it matches dataBuffer[byteCount]
    return (computeChecksum(dataBuffer, byteCount) == dataBuffer[byteCount]);
}