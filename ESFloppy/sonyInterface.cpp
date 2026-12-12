#include <Arduino.h>
#include "fluxRW.h"
#include "GPIO.h"
#include "LEDC.h"
#include "SDTask.h"
#include "types.h"

// The routines for emulating the Sony drive's register-level interface with the Lisa's floppy controller

static char debugString[MAX_DEBUG_STRING_LENGTH]; // A string buffer for sending debug messages to the SD card task for printing over serial

bool prevLSTRB = 0;
bool currLSTRB = 0;

bool ledcAttached = false;
StepDirection stepDirection = OUT;
bool stepComplete = true;

uint32_t tachFreq = 0;
uint32_t prevTachFreq = 0;
uint32_t prevTachUpdateTime = 0;
uint32_t tachTrack = 0xFFFFFFFF;
uint32_t tachBaseDivider = 0;
uint32_t tachFlutterDivider = 0;
static bool prevDiskInserted = false; // The previous state of the diskInserted flag
static bool rdaControl = true; // Whether or not we have control of the RDA line (as opposed to it being in a high-Z state)

// Create a new trackParams struct to hold the current state of the track we're on and any pending operations on it
static TrackParams trackParams = {1, false, false, 0, 0, true, EjectNone};

static BufferStatus bufferStatus = {0, 1, false, 0, false}; // The current state of the track buffer and which drive owns it (although there's only one drive here)

// Pointers to trackParams and bufferStatus used by the UI (which runs on the SD task) to read the status of the drive
TrackParams* sonyUiTrackParams = &trackParams;
BufferStatus* sonyUiBufferStatus = &bufferStatus;

// Ejects the disk in the Sony drive
__attribute__((optimize("Ofast"))) IRAM_ATTR void ejectDisk(volatile SdTaskInterface* sdTaskInterface) {
    // First make sure that any pending writes are flushed to the image; dispatch the SD task the same way as usual
    if (bufferStatus.bufferDirty == true) {
        // Wait until the SD card task is finished with its current command before we dispatch it again
        // It's okay to block like this in the eject handler because we're ejecting the disk anyway
        while (sdTaskInterface->finished == false);
        sdTaskInterface->writeTrack = bufferStatus.bufferOwnerTrack;
        sdTaskInterface->writeDrive = bufferStatus.bufferOwnerDrive;
        sdTaskInterface->readDrive = trackParams.drive;
        sdTaskInterface->command = WRITE_READ_TRACK;
        sdTaskInterface->readTrack = trackParams.currentTrack;
        bufferStatus.bufferDirty = false;
        sdTaskInterface->finished = false;
        __sync_synchronize();
        sdTaskInterface->start = true;
    }
    // Wait until the SD card task is done with its current command
    while (sdTaskInterface->finished == false);
    trackParams.pendingDispatch = false; // Clear the pendingDispatch flag since we're about to eject the disk
    sdTaskInterface->command = CLOSE_IMAGE; // Now tell it to close the image
    sdTaskInterface->finished = false;
    sdTaskInterface->writeDrive = bufferStatus.bufferOwnerDrive;
    sdTaskInterface->readDrive = trackParams.drive;
    __sync_synchronize();
    sdTaskInterface->start = true; // And start the task
    trackParams.motorOn = false; // Turn off the motor too
    bufferStatus.bufferOwnerTrack = 100; // Also set the buffer owner track to something invalid so that we don't accidentally write a track from an ejected disk to the wrong disk image
    // And finally, set trackParams.ejectRequested to EjectNone (if it's not already) to indicate that the eject has been completed
    trackParams.ejectRequested = EjectNone;
}

// The main register-access loop for the Sony drive interface
__attribute__((optimize("Ofast"))) IRAM_ATTR void sonyLoop(volatile SdTaskInterface* sdTaskInterface, GcrSonyTwiggySector trackBufferGCR[2][22], DiskImageMetadata* metadata[4]) {
    // Don't do anything unless the drive is enabled (DR1 low)
        // When it's enabled, we check for commands to the drive
        // The read/write register comes in on CA2-CA0 (PH2-PH0) and the low bit (SEL) is on HDS
        // As long as the drive is enabled and LSTRB (PH3) is low, we put the contents of that register on the bus
        // But when LSTRB goes high, we write whatever's on the bus into a register
        // Now the data to write is on CA2 (PH2) and the register is determined by CA1-CA0 (PH1-PH0) and HDS
        // Let's edge-trigger on LSTRB going high instead of level-trigger
        // Reading EJECT always returns 0, to eject a disk you have to write a 1 to EJECT but LSTRB has to be high for at least 500ms
        // MOTORON shouldn't do anything unless a disk is inserted
        // The host sets STEP to 0 to step the heads, but the drive must set it back to 1 again within 12ms. I'm guessing the host polls for this, and since we're planning on writing to the SD card during steps, we need to make sure to only set it back to 1 after the SD card write is finished
    
    // Run everything in here in a while(1) so that we don't waste time returning to the main loop after each iteration
    while (1) {
        // First up, read in the states of all the I/O pins that we care about
        uint32_t gpioIn = REG_READ(GPIO_IN_REG); // Read the GPIO input register

        // Set the side in trackParams to the current state of HDS
        trackParams.side = (gpioIn & 1 << HDS) ? 1 : 0;

        // Every loop iteration, try to dispatch any pending SD card ops from previous seeks, if there are any
        if (tryToStartSDFloppy(sdTaskInterface, &trackParams, &bufferStatus)) {
            stepComplete = true; // If we successfully started a new operation, set stepComplete to true if we were in the middle of a step
            trackParams.pendingDispatch = false; // Clear the pendingDispatch flag since we just dispatched it
        }

        // If a disk was just inserted, dispatch an SD card read to make sure that the track buffer is filled with the correct data for the new disk
        if (metadata[1]->diskInserted && !prevDiskInserted) {
            trackParams.pendingDispatch = true;
            trackParams.trackChanged = true;
        }
        prevDiskInserted = metadata[1]->diskInserted; // Update prevDiskInserted for the next iteration

        // If the user has requested a force eject of the disk through the UI, then go ahead and do it
        // Make sure to do this regardless of whether the drive is enabled or not
        if (trackParams.ejectRequested == EjectForce) {
            if (!metadata[1]->diskInserted) {
                // If the disk isn't inserted, then just clear the ejectRequested flag and do nothing
                trackParams.ejectRequested = EjectNone;
            } else {
                ejectDisk(sdTaskInterface);
            }
        }

        // If the drive motor is on, then we want to blink the LED to indicate activity
        if (trackParams.motorOn && ((esp_cpu_get_cycle_count() >> 25) & 1)) {
            REG_WRITE(GPIO_OUT_W1TS_REG, 1 << LED);
        } else {
            REG_WRITE(GPIO_OUT_W1TC_REG, 1 << LED);
        }

        if ((gpioIn & (1 << DR1)) == 0) { // If the drive is enabled, then we need to check for commands
            // Start by being sure that we have control of RDA
            if (!rdaControl) {
                // If not, then go ahead and take control
                REG_WRITE(GPIO_ENABLE_W1TS_REG, 1 << RDA);
                rdaControl = true;
            }

            // Now handle the TACH output; use our LUT to figure out what the LEDC divider value should be for the current track's TACH frequency
            // Remember that we have to output a slightly different TACH frequency for the Mac vs the Lisa, so pick the appropriate LUT
            // And given that we're going to have to do some flutter stuff in a second, let's also only update the TACH frequency once per millisecond for the sake of speed
            uint32_t currentTime = esp_cpu_get_cycle_count();
            // We want to update immediately though if we've changed tracks since that's a "real" change that's not just flutter
            if (trackParams.currentTrack != tachTrack) {
                // In that case, read the proper divider and flutter values from the LUTs and store them for later use
                // This way, we only do a flash read here once when we have plenty of time, and not every single time we update the frequency down below
                tachBaseDivider = metadata[1]->systemType == SystemLisa ? tachDividerPerTrackLisa[trackParams.currentTrack] : tachDividerPerTrackMac[trackParams.currentTrack];
                tachFlutterDivider = tachDividerPerTrackMacFlutter[trackParams.currentTrack];
                // Also update tachTrack to the current track
                tachTrack = trackParams.currentTrack;
                // But set prevTachUpdateTime to 1ms ago so that we immediately update the frequency down below
                prevTachUpdateTime = currentTime - 240000;
            }
            // If it's time to update the frequency, then we have a bit more work to do
            if (currentTime - prevTachUpdateTime >= 240000) {
                prevTachUpdateTime = currentTime;
                tachFreq = tachBaseDivider; // Start by assuming the TACH frequency is constant (which it is on the Lisa)
                if (metadata[1]->systemType == SystemMac) {
                    // If we're in Mac mode then we need to flutter the TACH frequency between two different values instead of keeping it constant
                    // Apparently the 128K/512K ROM samples TACH, changes PWM, and then samples again, expecting a different value the second time
                    // If the value is the same, then it divides by zero and crashes the Mac
                    // This is why 800K drives don't work on the 128K/512K; they don't respond to changes on PWM, and neither do we
                    // But if we flutter TACH by about 0.25% with a period of 640ms, the Mac is happy and doesn't crash
                    // Thanks to Steve from BMOW for figuring this out: https://www.bigmessowires.com/2013/10/17/fixing-30-year-old-apple-rom-bugs/
                    // Instead of just switching between the two values every 320ms, let's use them to linearly interpolate the TACH frequency between the two bounds over a 640ms period
                    // So it'll basically be a sawtooth wave ramp between the two values, which should make it a lot less likely for the Mac to sample the same value twice
                    uint32_t phaseTime = (currentTime / 240000) % 640; // Get the current time within the 640ms flutter period
                    // And interpolate between the two frequencies based on the time
                    tachFreq = tachFreq - (tachFreq - tachFlutterDivider) * phaseTime / 640;
                }
            }
            // Only update the TACH pulse width in the LEDC if the motor is on (DUH) and if it's changes since the last time we touched it
            if (trackParams.motorOn && tachFreq != prevTachFreq) {
                setFreqRaw(tachFreq, 8); // Set the LEDC divider value to our TACH frequency with 8-bit duty resolution
                prevTachFreq = tachFreq;
            }

            // If WRQ is low (Lisa is trying to write) or we have stashed sectors to write out, then call receiveSector to handle it
            if (((gpioIn & (1 << WRQ)) == 0) || bufferStatus.stashCount > 0) {
                receiveSector(trackBufferGCR, sdTaskInterface, &trackParams, &bufferStatus, metadata[1]);
                return; // This makes sure that we refresh gpioIn with an updated read after we get back from receiveSector
            }
                
            currLSTRB = (gpioIn & (1 << PH3)) ? 1 : 0; // Read the current state of LSTRB (PH3)
            if (currLSTRB == 0) { // If LSTRB is low, then we need to put the selected register on the bus
                // Figure out which register the host wants to read from
                uint8_t regNum = ((gpioIn & (1 << PH2)) ? 8 : 0) | ((gpioIn & (1 << PH1)) ? 4 : 0) | ((gpioIn & (1 << PH0)) ? 2 : 0) | ((gpioIn & (1 << HDS)) ? 1 : 0);
                // Now we need to figure out what data to send for that register
                if (regNum != 7 && ledcAttached) { // If we're not reading the TACH register, make sure to stop any ongoing tach pulse generation
                    // Only do this if it's not already detached since repeatedly detaching it wastes tons of time
                    ledcAttached = false;
                    GPIOControl(RDA); // Give the GPIO registers control of the RDA pin back so we can bit-bang data to it
                }
                switch (regNum) {
                    case 0: // /DIRTN register (head step direction)
                        writeRDA(stepDirection);
                        break;
                    case 1: // /CSTIN register (false if disk inserted, else true)
                        writeRDA(metadata[1]->diskInserted ? 0 : 1);
                        break;
                    case 2: // /STEP register (host sets low to step heads, drive sets high when step is complete)
                        writeRDA(stepComplete);
                        break;
                    case 3: // /WRPROT register (low if disk is write-protected, else high)
                        writeRDA(!metadata[1]->readOnly); // Set this to whatever the readOnly flag is reporting
                        break;
                    case 4: // /MOTORON register (low if motor is on, else high)
                        writeRDA(trackParams.motorOn ? 0 : 1);
                        break;
                    case 5: // /TK0 register (low if heads are on track 0, else high)
                        writeRDA((trackParams.currentTrack == 0) ? 0 : 1);
                        break;
                    case 6: // /EJECT register (write-only, always returns 0)
                        writeRDA(0);
                        break;
                    case 7: // /TACH register (produces 60 pulses per revolution when motor is on)
                        // We already computed the TACH frequency and wrote it to the LEDC up above, so all we need to do here is attach the LEDC if it isn't already
                        // Make sure to only attach it if the motor is on though
                        if (trackParams.motorOn) {
                            if (!ledcAttached) {
                                // If the LEDC isn't attached to the RDA pin, then give it control over RDA
                                LEDCControl(RDA);
                                ledcAttached = true; // And mark that it's attached
                            }
                        } else {
                            // If the motor is off, then make sure the LEDC is detached from RDA
                            if (ledcAttached) {
                                // Give GPIO control over RDA again
                                GPIOControl(RDA);
                                ledcAttached = false;
                            }
                            writeRDA(0); // And set RDA low since we're now idle
                        }
                        
                        break;
                    case 8: // RDDATA register for head 0
                        // If the drive's motor is running, then transmit data for side 0; otherwise, do nothing
                        if (trackParams.motorOn) {
                            transmitTrack(trackBufferGCR, sdTaskInterface, &trackParams, &bufferStatus, metadata[1]);
                        }
                        break;
                    case 9: // RDDATA register for head 1; only valid for 800k drives
                        // If the drive's motor is running, then transmit data for side 1; otherwise, do nothing
                        if (trackParams.motorOn) {
                            transmitTrack(trackBufferGCR, sdTaskInterface, &trackParams, &bufferStatus, metadata[1]);
                        }
                        break;
                    case 12: // SIDES register; returns 0 for 400K drives, 1 for 800K drives
                        // Hard-code this to always return 1 even if it's a 400K disk
                        // The Lisa seems to only re-check this value when the FDC first starts up, so making it dynamic can cause issues if we switch from a 400K to 800K disk without rebooting
                        // Hard-coding to 1 simulates the behavior of having a real 800K drive plugged in all the time anyway
                        //writeRDA(metadata[1]->driveType == Drive800 ? 1 : 0);
                        writeRDA(1);
                        break;
                    case 13: // /READY register; returns 0 if the drive is ready for a read/write, or 1 if not
                        // The drive is NOT ready when we're in the middle of a step, the motor is off, or there's no disk in the drive
                        // So set this to 1 if the SD task is busy, an SD dispatch is pending, the motor is off, or diskInserted is false, and 0 otherwise
                        writeRDA(sdTaskInterface->finished == false || trackParams.pendingDispatch == true || trackParams.motorOn == false || metadata[1]->diskInserted == false);
                        break;
                    case 14: // /DRVIN register; hard-coded to 0 as a way for the host to detect a drive connected
                        writeRDA(0);
                        break;
                    case 15: // REVISED register; used to indicate whether this is a 400K "original" or 800K "revised" drive
                        // If we set this to a 0, then this will be seen as a 699-0285 400K drive, whereas if we set it to a 1, it'll be seen as a 699-0326 800K drive
                        // We're emulating an 800K drive, so set this to 1 all the time
                        writeRDA(1);
                        break;
                    default: // If an invalid register is selected, just return 0
                        writeRDA(0);
                        break;
                }
            }
            // Otherwise, if LSTRB (PH3) is on a rising edge, then we need to write to a register
            else if (prevLSTRB == 0 && currLSTRB == 1) {
                // So figure out which register the host wants to write to
                uint8_t regNum = ((gpioIn & (1 << PH1)) ? 4 : 0) | ((gpioIn & (1 << PH0)) ? 2 : 0) | ((gpioIn & (1 << HDS)) ? 1 : 0);
                bool regData = (gpioIn & (1 << PH2)) ? 1 : 0; // The data to write is on CA2 (PH2)
                // Now write the data to the selected register
                switch (regNum) {
                    case 0: // /DIRTN register (head step direction, low for IN, high for OUT)
                        stepDirection = regData ? OUT : IN;
                        break;
                    case 2: // /STEP register (host sets low to step heads, drive sets high when step is complete)
                        if (regData == 0) { // If the host is trying to step the heads
                            // We don't necessraily always want to step the heads here; if the SD card task is still busy, then we can't step until it's done
                            if (!trackParams.pendingDispatch) {
                                // If a dispatch to the SD task isn't already pending, then we can set up a pending one with the current seek
                                trackParams.pendingDispatch = true; // Mark that a dispatch is pending so we don't overwrite the pending command with a new one if the host seeks again
                            }

                            // Now we can actually perform the step; this way, currentTrack keeps up with the actual track but we don't disturb the SD task until it's done
                            if (stepDirection == IN) { // If stepping IN, increment the track
                                if (trackParams.currentTrack < 79) {
                                    trackParams.currentTrack++;
                                }
                            }
                            else { // If stepping OUT, decrement the track
                                if (trackParams.currentTrack > 0) {
                                    trackParams.currentTrack--;
                                }
                            }

                            trackParams.trackChanged = true; // Mark that the track has changed so we can reset the sector back to 0 in transmitTrack
                            // If we're in Mac mode, then we want to mark the step as complete immediately so that when the Mac polls STEP, it reads a 1
                            // The Lisa conforms with the drive spec and will actually wait longer before stepping again if STEP is still low when it goes to poll
                            // But the Mac gives up after about 5ms of step being low and assumes something went wrong if it hasn't gone high yet
                            // Another example of the Lisa being thoughtfully-designed and the Mac being pretty horrible by comparison
                            // So if we're in Mac mode, say stepComplete = true to please it, but in Lisa mode, set it false now and only flip it back true once the next track is truly ready
                            if (metadata[1]->systemType == SystemMac) {
                                stepComplete = true;
                            } else {
                                stepComplete = false;
                            }
                            // Try to start the read and/or write for this seek on the SD card task if it isn't busy
                            if (tryToStartSDFloppy(sdTaskInterface, &trackParams, &bufferStatus)) {
                                stepComplete = true; // And mark that we're done with the current step if we were able to start the operation
                                trackParams.pendingDispatch = false; // Clear the pendingDispatch flag since we just dispatched it
                            }
                        }
                        break;
                    case 4: // /MOTORON register (low to turn motor on, high to turn motor off)
                        trackParams.motorOn = (regData == 0);
                        if (!trackParams.motorOn) {
                            // If the motor just turned off, this is a prime opportunity to write the current track to the image if necessary
                            // This works basically the same as in the step case above, except that we don't need to change the track number since we're not stepping
                            if (bufferStatus.bufferDirty == true && !trackParams.pendingDispatch) {
                                trackParams.pendingDispatch = true;
                                if (tryToStartSDFloppy(sdTaskInterface, &trackParams, &bufferStatus)) {
                                    stepComplete = true;
                                    trackParams.pendingDispatch = false;
                                }
                            }
                        }
                        break;
                    case 6: // EJECT register (write-only, write a 1 to eject the disk)
                        // On a 400K drive, this register must be held high for at least 500ms to eject the disk, but this isn't the case on an 800K drive
                        // Since we're emulating an 800K drive, just eject the moment we see a 1; this should work fine even on the Lisa
                        if (regData == 1 && metadata[1]->diskInserted) {
                            ejectDisk(sdTaskInterface);
                        }
                        break;
                    default:
                        // Do nothing for writes to other (invalid) registers
                        break;
                }
            }
            prevLSTRB = currLSTRB; // Update prevLSTRB for the next iteration
        } else {
            // If the drive is disabled, make sure the step direction is OUT (this is the idle state)
            stepDirection = OUT;
            // Also, if we're still in control of RDA, then we need to release it into a high-impedance state so another drive can use it if needed
            if (rdaControl) {
                GPIOControl(RDA); // There's a chance the LEDC is attached to RDA, so first disconnect that
                ledcAttached = false;
                REG_WRITE(GPIO_ENABLE_W1TC_REG, 1 << RDA); // Then disable the RDA pin's output
                rdaControl = false; // And mark that we no longer have control of it
            }
            // And sit here until the drive gets enabled again
        }
    }
}