#include <Arduino.h>
#include "disk2Utils.h"
#include "types.h"

// This source file contains all of the low-level and helper functions used by ESFloppy's Disk II and Disk /// emulation code

uint32_t cellPointer = 0; // Keep track of where we are in the buffer; this is shared between the transmit and receive functions
uint32_t currentBitCount = DISK_II_TRACK_CELLS; // The number of bits in the current track that we're on; this is used to rescale the cellPointer when we change tracks in WOZ mode
uint32_t currentBitCellTime = 960; // The current bit cell timing in CPU cycles; this is used to rescale the cellPointer when we change tracks in WOZ mode

static uint32_t prevBitTime = 0; // The time at which we transmitted the last bit in transmitDisk2Flux
static uint8_t bitWindow = 0; // A sliding window of the last 4 bits we transmitted in transmitDisk2Flux; used for WOZ weak bit insertion

static uint32_t xorState = 0x12345678; // The current state of the xorShift32 random number generator used for our WOZ weak bit insertion

// Transmits a single Disk II or /// flux transition to the host over RDA
// RDA will be inhibited and held high if inhibitRDA is true, which is used to emulate the disk changed latch on Disk ///
// We'll still keep advancing the cellPointer though, so certain copy-protection schemes will stay happy
// Returns after every single bit so that our main loop can do other housekeeping tasks (like reading PH pulses) between bits
__attribute__((optimize("Ofast"))) IRAM_ATTR void transmitDisk2Flux(uint8_t trackBuffer[DISK_II_TRACK_BUFFER_SIZE], DiskImageMetadata* metadata, BufferStatus* bufferStatus, bool inhibitRDA) {
    // This is significantly easier than the Sony/Twiggy transmission code since we now just have one big circular buffer of flux transitions instead of individual sectors

    // If we've been away for more than 2 bit times, reset prevBitTime to the current time
    // The reason why we do 2 bit times intead of 1 is because the point of this resync is to prevent a ton of bits from being sent in rapid succession if we were away for a while
    // But we want small amounts of loop jitter that might cause us to be slightly late on a single bit to NOT take this path because we want to stick with the absolute deadline for the sake of accuracy
    // So this way, we only resync when we've been away for so long that we can safely conclude that the drive has truly been deselected or otherwise inactive
    if (esp_cpu_get_cycle_count() - prevBitTime > currentBitCellTime << 1) {
        prevBitTime = esp_cpu_get_cycle_count();
        // Also make sure that RDA is high so that we can send a falling edge for a 1 bit if we need to
        REG_WRITE(GPIO_OUT_W1TS_REG, 1 << RDA);
    }
    
    // Now figure out what the next bit is that we need to transmit
    bool currentBit = trackBuffer[cellPointer >> 3] & (1 << (7 - (cellPointer & 0x07)));
    // This is where things get a bit weird though; WOZ images can have weak bits, which are either directly encoded in the track buffer
    // Or they're represented as runs of 0's in the buffer and we have to fill them in ourselves
    // The algorithm isn't as simple as just filling in a pattern of 1's and 0's though; instead we:
        // Keep a sliding window of the last 4 bits we transmitted
        // If the value of the sliding window is nonzero, then the next bit is whatever the value of the previous one was
        // If the value of the whole window is zero, then the next bit is a random value with a 30% chance of being 1 and a 70% chance of being 0
        // This algorithm allows runs of valid GCR data to pass through unmodified, but for bad runs of 0's to be caught and replaced with random garbage
        // The neat thing here is that we can run this for both WOZ and non-WOZ images since it allows valid data to pass as-is
    // Start by shifting the current bit into the sliding window
    bitWindow = (bitWindow << 1) | currentBit;
    // Then, if the sliding window is nonzero, the next bit is whatever the previous one was
    if ((bitWindow & 0x0F) != 0) {
        currentBit = (bitWindow & 0x02) >> 1;
    } else {
        // Otherwise, we need to set currentBit to a random value with a 30/70 chance of being 1 or 0 respectively
        // We can do this by using the xorShift32 random number generator algorithm
        // We already seeded it with an initial value up above, and now we just need to XOR it with shifted versions of itself a few times
        xorState ^= xorState << 13;
        xorState ^= xorState >> 17;
        xorState ^= xorState << 5;
        // Once that's done, we can just check the low 10 bits of the state to see if it's less than 307, which is 30% of 1024
        currentBit = (xorState & 0x3FF) < 307; // Output a 1 if it's less than 307, otherwise output a 0
    }
    // Now wait until it's time to actually send our bit
    // We send edges halfway through the bit cell, so only wait half of currentBitCellTime
    while (esp_cpu_get_cycle_count() - prevBitTime < currentBitCellTime >> 1);
    // If it's a 1 and we're not inhibiting RDA, then send a falling edge
    if (currentBit && !inhibitRDA) {
        REG_WRITE(GPIO_OUT_W1TC_REG, 1 << RDA);
    }
    // And now wait the rest of the currentBitCellTime to get through the second half of the bit time
    while (esp_cpu_get_cycle_count() - prevBitTime < currentBitCellTime);
    // Send a rising edge once we get here to make sure RDA is back high for the next bit
    REG_WRITE(GPIO_OUT_W1TS_REG, 1 << RDA);
    // And increment the cellPointer to move on to the next bit, accounting for wrap-around
    // We wrap around at the bitCount for the current track, which can vary from quarter-track to quarter-track in WOZ images
    cellPointer += 1;
    if (cellPointer >= currentBitCount) {
        cellPointer = 0;
    }
    // Finally, update prevBitTime to the current time
    prevBitTime += currentBitCellTime;
}

// Receives Disk II or /// flux transitions from the host over WRD and stores them in the track buffer
// Doesn't return until the host raises WRQ again
__attribute__((optimize("Ofast"))) IRAM_ATTR void receiveDisk2Flux(uint8_t trackBuffer[DISK_II_TRACK_BUFFER_SIZE], DiskImageMetadata* metadata, BufferStatus* bufferStatus, bool ignoreEN35, ConfigSettings configSettings, uint32_t drive) {
    // As with the transmit function, this is a lot easier than on the Sony/Twiggy side of things
    // Start by reading our GPIO state
    uint32_t currentGPIO = REG_READ(GPIO_IN_REG);
    bool currWRD = currentGPIO & (1 << WRD); // Get the current state of WRD
    bool prevWRD = currWRD; // And for now set its previous state to that too

    uint32_t lastEdgeTime = esp_cpu_get_cycle_count(); // The time of the last WRD edge
    uint32_t startCell = cellPointer; // Record the initial cellPointer so we can see how many cells we received when we finish

    // Set RDA high just to give it a known state while we do our write
    REG_WRITE(GPIO_OUT_W1TS_REG, 1 << RDA);

    // And now enter a loop that doesn't return until the host raises WRQ again
    while (!(currentGPIO & (1 << WRQ))) {
        // Go ahead and read the GPIO again here since that first read was before the loop, and update currWRD
        currentGPIO = REG_READ(GPIO_IN_REG);
        currWRD = currentGPIO & (1 << WRD);
        // Also check to be sure that a drive is still selected; if not, then go ahead and break out of here and return
        // As part of this selection condition, also ensure that /EN3.5 is still high if we're paying attention to it
        // This is completely irrelevant in Disk /// mode since there isn't even an /EN3.5 pin, so add an exception for that too
        bool en35State = ignoreEN35 || (currentGPIO & (1 << EN35)) || (configSettings.emulMode == ModeIntDisk3 || configSettings.emulMode == ModeExtDisk3);
        if (drive == 0 && ((currentGPIO & (1 << ENABLE1)) || !en35State)) {
            break;
        } else if (drive == 1 && ((REG_READ(GPIO_IN1_REG) & (1 << (ENABLE2 - 32))) || !en35State)) {
            break;
        } else if (drive == 2 && ((currentGPIO & (1 << ENABLE3)) || !en35State)) {
            break;
        }
        // Now check for an edge on WRD
        if (currWRD != prevWRD) {
            // If we saw one, then we need to figure out how many bit cells have passed since the last edge
            uint32_t currentTime = esp_cpu_get_cycle_count();
            // So compute that number
            uint32_t bitCellCount = (currentTime - lastEdgeTime + 480) / 960;
            // And then shift in (bitCellCount - 1) zeros followed by the 1 that we just received
            for (uint32_t i = 1; i < bitCellCount; i++) {
                trackBuffer[cellPointer >> 3] &= ~(1 << (7 - (cellPointer & 0x07))); // Set the current cell to 0
                // And then increment the cellPointer, accounting for wrap-around at the bitCount for the current track
                cellPointer += 1;
                if (cellPointer >= currentBitCount) {
                    cellPointer = 0;
                }
            }
            trackBuffer[cellPointer >> 3] |= (1 << (7 - (cellPointer & 0x07))); // Set the current cell to 1
            // And increment the cellPointer again, once again with the current track's bitCount wraparound
            cellPointer += 1;
            if (cellPointer >= currentBitCount) {
                cellPointer = 0;
            }
            // We just changed data in the track buffer, so set bufferDirty to true
            bufferStatus->bufferDirty = true;
            // Update lastEdgeTime to the current time since we just saw an edge
            lastEdgeTime = currentTime;
            // And update prevWRD to the current state of WRD
            prevWRD = currWRD;
        }
    }

    // Before we leave, we need to do something that only applies to WOZ/NIB images
    // A format op will generally only overwrite about 51000-ish bits of a track, but tracks in the WOZ/NIB format may be longer once sync is inserted
    // So we need to fill the rest of the track buffer after wherever the format ends with self-sync bytes so that it doesn't have stale data in it
    // We can detect this condition by seeing if the cellPointer has advanced by at least, say, 45000 bits since we entered this function, which will only happen for a format
    if (currentBitCount != 0 && (cellPointer + currentBitCount - startCell) % currentBitCount >= 45000) {
        // If that ends up being the case, then fill the rest of the track buffer with self-sync bytes
        // We need to fill starting wherever cellPointer is, and wrap around to the beginning of the track buffer until we reach startCell if necessary
        uint32_t syncBit = 0; // Which bit of the self-sync pattern we're currently on
        uint32_t currentBitIndex = cellPointer; // The bit that we're currently filling in the track buffer
        while (currentBitIndex != startCell) {
            // Set the current bit in the track buffer to the current bit of the self-sync pattern
            if (syncBit < 8) {
                // So that's a 1 for the first 8 bits of the pattern
                trackBuffer[currentBitIndex >> 3] |= (1 << (7 - (currentBitIndex & 0x07)));
            } else {
                // And a 0 for the last 2 bits of the pattern
                trackBuffer[currentBitIndex >> 3] &= ~(1 << (7 - (currentBitIndex & 0x07)));
            }
            // Now move to the next syncBit, wrapping around to 0 if we reach the end of the self-sync pattern
            syncBit = (syncBit == 9) ? 0 : syncBit + 1;
            currentBitIndex += 1; // Move to the next bit in the track buffer too
            // If we've reached the end of the track buffer, wrap around to the beginning
            if (currentBitIndex >= currentBitCount) {
                currentBitIndex = 0;
            }
        }
    }
}