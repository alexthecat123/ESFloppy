#include <Arduino.h>
#include "disk2Interface.h"
#include "disk2Utils.h"
#include "SDTask.h"
#include "types.h"

// This source file contains ESFloppy's Disk II and Disk /// emulation code that runs in an infinite loop whenever we're emulating these drives

// The max number of microsteps that we allow before capping the currentMicrostep count
#define MAX_MICROSTEP_COUNT 159 // The WOZ format supports up to 160 quarter-tracks, so we need to cap it there

static uint32_t gpioInReg = 0; // The current state of GPIO_IN_REG
static uint32_t gpioIn1Reg = 0; // And GPIO_IN1_REG

static bool ignoreEN35 = true; // Whether or not we should ignore the /EN3.5 signal in Disk II mode

static bool currLED = 0; // The current and previous states of the activity LED
static bool prevLED = 0;

static bool updateOutputs = false; // A flag that gets set whenever a disk is inserted or ejected in the current drive, so that we can update our GPIO accordingly

extern ConfigSettings configSettings; // The struct that holds all of the system settings stored in NVS

// Create a new trackParams struct to hold the current state of the track we're on and any pending operations on it for each drive
static TrackParams trackParams[3] = {{0, false, false, 0, 0, true, EjectNone}, 
                                    {1, false, false, 0, 0, true, EjectNone},
                                    {2, false, false, 0, 0, true, EjectNone}};

// The current state of the track buffer and which drive owns it
// Start bufferOwnerTrack at something invalid so that we're forced to do a track load at the very start
static BufferStatus bufferStatus = {180, 1, false, 0, false};

// Pointers to trackParams and bufferStatus used by the UI (which runs on the SD task) to read the status of the drives
// We make disk2UITrackParams an array of 4 pointers instead of 3 so that the UI can always iterate through 4 drive slots without having to worry about out of bounds errors
// And we just fill the last slot with a duplicate of trackParams[2] since it doesn't matter
TrackParams* disk2UiTrackParams[4] = {&trackParams[0], &trackParams[1], &trackParams[2], &trackParams[2]};
BufferStatus* disk2UiBufferStatus = &bufferStatus;

// The current microstep that we're on for each drive; each track consists of 4 of these
static int32_t currentMicrostep[3] = {0, 0, 0};

// The following two LUTs were stolen pretty much directly from FujiNet
// I hate stepper motor phase stuff and it was easier to just use their LUTs instead of having to derive them from scrath like Twiggy
// This one takes PH[3:0] and converts it into a stepper motor ring position 0-7 or -1 if the phase is invalid
static int8_t phaseToRingPosition[16] = {-1, 0, 2, 1, 4, -1, 3, -1, 6, 7, -1, -1, 5, -1, -1, -1};
// And this one takes a ring position and converts it into a microstep delta to add to the current microstep count
static int8_t ringPositionToMicrostep[8]  = { 0, 1, 2, 3, 0, -3, -2, -1};

static bool currDriveSelect[3] = {1, 1, 1}; // The current and previous state of drive select for all 3 possible drives

static uint32_t selectedDrive = 0xFFFFFFFF; // The currently-selected drive, or 0xFFFFFFFF if none are selected
static uint32_t prevSelectedDrive = 0xFFFFFFFF; // And the previously-selected one
static bool prevTrulySelected = false; // And whether we were truly selected on the previous iteration

// Whether or not the disk change latch is currently asserted for each drive; only used on Disk ///
static bool diskChangedLatch[3] = {false, false, false};
// The previous state of diskInserted for each drive; used to detect when a disk is changed
static bool prevDiskInserted[3] = {false, false, false};

// The bit cell pointer from disk2Utils.cpp; we need to be able to rescale it here when we change tracks in WOZ mode
extern uint32_t cellPointer;
// And the current bit cell count for this track, also from disk2Utils
extern uint32_t currentBitCount;

// Ejects the disk in the specified Disk II or /// drive; this is mostly stolen from the Twiggy ejectDisk function
__attribute__((optimize("Ofast"))) IRAM_ATTR void ejectDisk2Disk(uint32_t drive, volatile SdTaskInterface* sdTaskInterface, uint8_t* disk2StagingBuffer, uint8_t* disk2GCRBuffer, DiskImageMetadata* metadata) {
    // Mark that the disk is no longer inserted in this drive
    metadata->diskInserted = false;
    if (bufferStatus.bufferDirty == true && bufferStatus.bufferOwnerDrive == trackParams[drive].drive) {
        // If the current track on one of the drives is dirty, then we need to write it out before we truly close the disk
        // Wait until the SD card task is finished with its current command before we dispatch it again
        // It's okay to block like this in the eject handler because we're ejecting the disk anyway
        while (sdTaskInterface->finished == false);
        // Unlike the Twiggy ejectDisk, we need to copy our track buffer into the staging buffer before we dispatch the write
        memcpy(disk2StagingBuffer, disk2GCRBuffer, DISK_II_MAX_TRACK_SIZE);
        bufferStatus.loadPending = false; // And clear loadPending since we're starting a new operation here
        sdTaskInterface->command = WRITE_READ_TRACK;
        sdTaskInterface->writeTrack = bufferStatus.bufferOwnerTrack;
        sdTaskInterface->readTrack = trackParams[drive].currentTrack;
        sdTaskInterface->writeDrive = bufferStatus.bufferOwnerDrive;
        sdTaskInterface->readDrive = trackParams[drive].drive;
        sdTaskInterface->finished = false;
        __sync_synchronize();
        sdTaskInterface->start = true;
    }
    // Now that we've written out the current track if necessary, we can actually eject the disk
    // So wait until the SD task is done with whatever it's doing
    while (sdTaskInterface->finished == false);
    if (bufferStatus.bufferDirty == true && bufferStatus.bufferOwnerDrive == trackParams[drive].drive) {
        bufferStatus.bufferDirty = false; // Now that we've written it out (if necessary), clear bufferDirty
    }
    sdTaskInterface->writeDrive = bufferStatus.bufferOwnerDrive; // writeDrive doesn't matter here
    sdTaskInterface->readDrive = trackParams[drive].drive; // Set readDrive to the drive we're ejecting
    trackParams[drive].pendingDispatch = false; // Clear the pendingDispatch flag since we're about to eject the disk
    sdTaskInterface->command = CLOSE_IMAGE; // Now tell it to close the image
    sdTaskInterface->finished = false;
    __sync_synchronize();
    sdTaskInterface->start = true; // And start the task
    // And finally, set bufferOwnerTrack to an invalid value to indicate that the buffer is no longer valid for this drive, if this drive is currently active
    // This will prevent any of the logic that relies on it from running when the disk is no longer present
    if (bufferStatus.bufferOwnerDrive == trackParams[drive].drive) {
        bufferStatus.bufferOwnerTrack = 180;
        bufferStatus.loadPending = false;
    }
}

// The main disk interface loop for the Disk II and ///
// It gets three additional arguments that the other interface loops don't get
// One is the staging buffer, which is used to stage a track read/write to/from the SD card before it's copied into the live buffer
// We do it this way because of how I chose to do reads/writes at the flux level here instead of at the sector level, which got rid of the stash that accomplished this same thing
// Another is driveCount, which changes based on how many drives we want to emulate (sensed by which breakout is attached)
// And the third is disk3Mode, which is true if we're emulating a Disk /// and false if we're emulating a Disk II
__attribute__((optimize("Ofast"))) IRAM_ATTR void disk2Loop(volatile SdTaskInterface* sdTaskInterface, uint8_t disk2StagingBuffer[DISK_II_TRACK_BUFFER_SIZE], uint8_t disk2GCRBuffer[DISK_II_TRACK_BUFFER_SIZE], DiskImageMetadata* metadata[4]) {
    // The Disk II (and /// to a slightly lesser extent) has the simplest interface of all the drives we emulate
    // There aren't any registers or really any intelligence at all
    // Whenever the drive select signal goes low, the drive should start sending data to the host over RDA just like Twiggy
    // And whenever WRQ goes low, we should start capturing data from WRD
    // There's an additional WRPROT line too, which gets carried on the same wire as PWM on Sony
    // We should set this high if the disk is write-protected and low if it's not
    // If none of our drives are selected, we should tri-state RDA and WRPROT in case there's a real drive trying to get on the bus
    // There's one additional nuance with the drive select though; a real Disk II leaves the drive selected for another second or so after the signal gets deasserted
    // So still keep putting our flux pulses on RDA, listening on WRD, stepping the heads, and asserting WRPROT for a one-second-ish period
    // Stepping the heads is handled using the same phase signals as Twiggy, except the phases work a little differently
    // The Disk II takes 4 steps to get from one track to the next and the phases are stepped in a different order than Twiggy
    // Given that FujiNet has already implemented Disk II stepping, I'll probably just steal their phase logic since this stuff makes my head hurt
    // Given that Disk II recalibrates by repeatedly slamming the head against track 0, we shouldn't let the head underflow from there
    // But it's probably a good idea to let it overflow past track 34 since some weird formats add a few extra tracks
    // That's the Disk II, and Disk /// is pretty much identical, just with a few minor differences
    // First up, the drive select signal does NOT enable comms with the drive; it simply spins the motor
    // To communicate with the drive, you must assert drive select while ALSO asserting the /INT/EXT signal
    // And second, the drive contains a latch that gets set whenever a disk is swapped, so that the host can detect that it was changed
    // Whenever the disk is swapped, RDA is forced permanently high until the host clears the latch by asserting PH1
    // This latch behavior (but not the /INT/EXT thing) can be disabled entirely by if the host sets the /A2EMUL line low, essentially turning it back into a Disk II

    // So now let's get to implementing things; start by establishing how many drives we're emulating
    // In single Disk II mode and internal Disk // mode, we only emulate one drive
    uint32_t driveCount = 1;
    // In dual disk II mode, we emulate two drives
    if (configSettings.emulMode == ModeDualDiskII) {
        driveCount = 2;
    }
    // In external Disk /// mode, we emulate three drives
    if (configSettings.emulMode == ModeExtDisk3) {
        driveCount = 3;
    }
    
    // Now go into an infinite loop here just like we do in the other interfaces
    while (1) {
        // Start by reading the latest states of all our GPIO pins
        gpioInReg = REG_READ(GPIO_IN_REG);
        gpioIn1Reg = REG_READ(GPIO_IN1_REG);

        // Now check each of our drive select signals to see if any drives are selected
        // And set the appropriate bits in currDriveSelect
        // This is a little more complicated than it may initially sound though because we have /EN3.5 to worry about in Disk II mode
        // The IIgs (and IIc+ I think) assert /EN3.5 when they want to talk to a 3.5" drive
        // The 3.5" drive must come first in the physical drive chain, so when it gets enabled, it blocks the Disk IIs from even seeing the drive select signal
        // When the 3.5" drive is not enabled (/EN3.5 high), then the Disk II can see the drive select signal and respond to it
        // So we need to check for both together to only enable our drives at the proper time
        // But there's a catch: we route the /EN3.5 signal over a pin on the IDC-20 that's normally reserved for GND
        // If the user uses one of our adapters to connect to their Apple II, then the adapter routes /EN3.5 to the proper pin and everything is good
        // But if they connect directly to the II with a standard cable, /EN3.5 will be stuck grounded all the time, which would prevent our Disk II from ever being selected
        // That's where the ignoreEN35 flag comes in; if it's set, then we ignore /EN3.5 entirely and just check for drive select
        // We initially set this flag to true at startup so that we assume /EN3.5 is broken by default
        // But that means we need to check for that and clear the flag if we see /EN3.5 go high at any point
        // Let's do that first
        if (ignoreEN35 && (gpioInReg & (1 << EN35))) {
            ignoreEN35 = false;
        }
        // Next, let's make a variable that tracks whether the current state of /EN3.5 is allowing drive enables or not
        // This is true if /EN3.5 is high or if we're ignoring it (both while in Disk II mode), or if we're in Disk /// mode (where /EN3.5 isn't even a thing)
        bool en35Good = (gpioInReg & (1 << EN35)) || ignoreEN35 || (configSettings.emulMode == ModeIntDisk3 || configSettings.emulMode == ModeExtDisk3);
        // Now set the actual drive select states in currDriveSelect
        // Ensure that we can't select more drives than are specified by driveCount, and account for en35Good as well
        currDriveSelect[0] = !(gpioInReg & (1 << ENABLE1)) && !(driveCount < 1) && en35Good; // ENABLE1 selects drive 0
        currDriveSelect[1] = !(gpioIn1Reg & (1 << (ENABLE2 - 32))) && !(driveCount < 2) && en35Good; // ENABLE2 selects drive 1
        currDriveSelect[2] = !(gpioInReg & (1 << ENABLE3)) && !(driveCount < 3) && en35Good; // ENABLE3 selects drive 2

        // Now iterate through all driveCount drives and update the selectedDrive variable to the currently-selected drive, or 0xFFFFFFFF if none are selected
        // If more than one is selected (which should be impossible), then just pick the lowest-numbered one
        selectedDrive = 0xFFFFFFFF; // Reset it to no drive selected
        for (uint32_t i = 0; i < ((driveCount > 3) ? 3 : driveCount); i++) {
            if (currDriveSelect[i]) {
                selectedDrive = i;
                break;
            }
        }

        // Now that we know what's selected, do some general housekeeping tasks
        // Start by checking if a track buffer load is pending, and if so, copy the stagingBuffer into our live buffer
        // We also need to be sure that the SD task is finished; otherwise, we'll copy an incomplete version of the track
        // And WRQ also needs to be high; we don't want to overwrite our live track buffer if the host is currently writing to it
        if (bufferStatus.loadPending && sdTaskInterface->finished && ((gpioInReg & (1 << WRQ)) != 0)) {
            memcpy(disk2GCRBuffer, disk2StagingBuffer, DISK_II_MAX_TRACK_SIZE);
            bufferStatus.loadPending = false; // Clear the loadPending flag since we just loaded it
            // There's a chance that, for a NIB image, the SD task changed the track's bit count if it saved and reread the track thanks to the expand/compress stuff
            // So also update currentBitCount to the value that's currently in disk2TrackBitCounts, and make sure cellPointer is within it
            currentBitCount = metadata[bufferStatus.bufferOwnerDrive]->disk2TrackBitCounts[bufferStatus.bufferOwnerTrack];
            if (cellPointer >= currentBitCount) {
                cellPointer = 0; // If it's out of bounds, just reset it to the start of the track
            }
        }

        // Next, dispatch any pending SD card ops, just like in Twiggy and Sony
        for (int drive = 0; drive < ((driveCount > 3) ? 3 : driveCount); drive++) {
            if (trackParams[drive].pendingDispatch && sdTaskInterface->finished) {
                // Only dispatch if there's actually something pending and the SD task is finished with its previous op
                if(tryToStartSDDisk2(sdTaskInterface, &trackParams[drive], &bufferStatus, disk2GCRBuffer, disk2StagingBuffer)) {
                    trackParams[drive].pendingDispatch = false; // If the dispatch succeeded, then clear the pendingDispatch flag since we just dispatched it
                }
            }
            // Also check if an eject is being requested for any of the drives, and if so, call ejectDisk2Disk to handle it
            if (trackParams[drive].ejectRequested != EjectNone) {
                ejectDisk2Disk(drive, sdTaskInterface, disk2StagingBuffer, disk2GCRBuffer, metadata[drive]);
                trackParams[drive].ejectRequested = EjectNone; // And clear the ejectRequested flag since we just handled it
            }
            // Next, set the diskChangedLatch for each drive based on whether its diskInserted state has changed since the last iteration
            if (metadata[drive]->diskInserted != prevDiskInserted[drive]) {
                diskChangedLatch[drive] = true;
                if (drive == selectedDrive) {
                    // If the drive is also the selected drive, then we also need to set our updateOutputs flag to signify that we need to update RDA and WRPROT
                    updateOutputs = true;
                }
            }
            prevDiskInserted[drive] = metadata[drive]->diskInserted; // And update prevDiskInserted to the current state
        }

        // Next up, do all of the stuff that only happens if a drive is actually selected
        if (selectedDrive < ((driveCount > 3) ? 3 : driveCount)) {
            // If a drive is selected, then we need to do several things
            // Start by computing a couple conditions that we need to know for the rest of the logic
            // The first is whether or not the drive is "truly selected", which is the case if drive select AND /INT/EXT are both asserted in Disk /// mode
            // In Disk II mode, we're always truly selected as long as drive select is asserted; we checked the EN35 condition earlier
            bool trulySelected = ((configSettings.emulMode == ModeIntDisk3 || configSettings.emulMode == ModeExtDisk3) && !(gpioInReg & (1 << INT_EXT))) 
                                    || (configSettings.emulMode == ModeSingleDiskII || configSettings.emulMode == ModeDualDiskII);
            // The second is the disk2Emul flag, which is true if we're emulating a Disk II from Disk /// mode (/A2EMUL low)
            // And it's always true in Disk II mode since obviously we're emulating a Disk II there
            bool disk2Emul = ((configSettings.emulMode == ModeIntDisk3 || configSettings.emulMode == ModeExtDisk3) && !(gpioInReg & (1 << A2EMUL))) || (configSettings.emulMode == ModeSingleDiskII || configSettings.emulMode == ModeDualDiskII);
            
            // Start by setting RDA and WRPROT to outputs since we're going to be driving them
            // Only do this on the first iteration after the drive is selected or a disk is inserted so that we don't waste time doing it every time for no reason
            // And only do this if we're truly selected in Disk /// mode
            if ((prevSelectedDrive != selectedDrive) || (prevTrulySelected != trulySelected) || updateOutputs) {
                updateOutputs = false; // Clear the updateOutputs flag since we're handling it now
                if (trulySelected) {
                    REG_WRITE(GPIO_ENABLE_W1TS_REG, (1 << RDA));
                    REG_WRITE(GPIO_ENABLE_W1TS_REG, (1 << WRPROT));
                    // And also set WRPROT based on the state of readOnly in the metadata for the selected drive
                    if (metadata[selectedDrive]->readOnly) {
                        REG_WRITE(GPIO_OUT_W1TS_REG, (1 << WRPROT));
                    } else {
                        REG_WRITE(GPIO_OUT_W1TC_REG, (1 << WRPROT));
                    }
                } else {
                    // Be completely sure that RDA and WRPROT are tri-stated on Disk /// if our conditions aren't met
                    REG_WRITE(GPIO_ENABLE_W1TC_REG, (1 << RDA));
                    REG_WRITE(GPIO_ENABLE_W1TC_REG, (1 << WRPROT));
                }
            }

            // Now check WRQ and go call receiveDisk2Flux if it's low and a disk is inserted
            // First determine if we have control over the buffer
            // This the case if our current drive owns the buffer, the current track is the same as the one in the buffer, and there's no pending dispatch
            bool bufferOwner = (bufferStatus.bufferOwnerDrive == selectedDrive) && (bufferStatus.bufferOwnerTrack == trackParams[selectedDrive].currentTrack) && !trackParams[selectedDrive].pendingDispatch;
            if (((gpioInReg & (1 << WRQ)) == 0) && metadata[selectedDrive]->diskInserted) {
                // If it ends up being a write op, we need to cancel any pending loads
                // If we don't, then we'll wind up overwriting our live track buffer with whatever the SD task is trying to load instead of the data that the host is currently writing
                // But we only have the authority to cancel a load if we're the current owner of the buffer
                // There's one other condition here too: on Disk ///, we only want to receive flux pulses if we're truly selected
                if (bufferOwner && trulySelected) {
                    bufferStatus.loadPending = false; // If we are in fact the buffer owner, then cancel any loads
                    
                    receiveDisk2Flux(disk2GCRBuffer, metadata[selectedDrive], &bufferStatus, ignoreEN35, configSettings, selectedDrive);
                    gpioInReg = REG_READ(GPIO_IN_REG); // Refresh gpioInReg after returning since it may have been a while
                }
                // If we don't own the buffer, or we're on Disk /// and the conditions aren't met, then do nothing
            } else if (metadata[selectedDrive]->diskInserted && bufferOwner) {
                // If WRQ is high, then transmit flux pulses over RDA (assuming a disk inserted)
                // Still make sure that we're the buffer owner though; if not, then we don't want to transmit because the data could be in an intermediate state or for another drive
                // This function returns after every single bit so that we can do other housekeeping tasks in the main loop
                // This is completely harmless if we're in Disk // mode with /INT/EXT high since we already set RDA to an input earlier anyway
                // But if we're in Disk /// mode, not emulating a Disk II, and the disk changed latch is set, then we need to tell it to hold RDA high
                transmitDisk2Flux(disk2GCRBuffer, metadata[selectedDrive], &bufferStatus, (!disk2Emul && diskChangedLatch[selectedDrive]));
            } else {
                // If no disk is inserted or we're not the buffer owner, then hold RDA high
                REG_WRITE(GPIO_OUT_W1TS_REG, (1 << RDA));
            }

            // Next, handle the stepper motor phase logic for the selected drive; start by reading in PH[3:0]
            // If we're in Disk /// mode, then only do this if we're truly selected (drive select AND /INT/EXT asserted)
            if (trulySelected) {
                // The pins are arranged PH[0:3] in gpioInReg, so we need to reverse them
                uint32_t currPH = ((gpioInReg & (1 << PH0)) ? 1 : 0) | ((gpioInReg & (1 << PH1)) ? 2 : 0) | ((gpioInReg & (1 << PH2)) ? 4 : 0) | ((gpioInReg & (1 << PH3)) ? 8 : 0);
                // Now feed currPH into the phaseToRingPosition LUT to get the current ring position
                int8_t currRingPosition = phaseToRingPosition[currPH];
                // The previous ring position is just the low 3 bits of the microstep count
                int8_t prevRingPosition = currentMicrostep[selectedDrive] & 0x7;
                // Now feed those into the ringPositionToMicrostep LUT to get the delta to add to the current microstep count
                // Only do this if the ring position is not -1 though
                if (currRingPosition != -1) {
                    // Update the current microstep count using the ringPositionToMicrostep LUT
                    currentMicrostep[selectedDrive] += ringPositionToMicrostep[(currRingPosition - prevRingPosition + 8) % 8];
                }
                // Don't let the currentMicrostep go below 0
                if (currentMicrostep[selectedDrive] < 0) {
                    currentMicrostep[selectedDrive] = 0;
                }
                // And don't let it go above MAX_MICROSTEP_COUNT
                if (currentMicrostep[selectedDrive] > MAX_MICROSTEP_COUNT) {
                    currentMicrostep[selectedDrive] = MAX_MICROSTEP_COUNT;
                }
                // Next, update the current track based on the microstep count
                // In the raw modes, each microstep is a quarter-track, so we divide by 4 to get the current track
                // But in WOZ mode, we actually need to count quarter-tracks, so we just use the raw microstep count directly
                if (metadata[selectedDrive]->imageType == WOZ) {
                    trackParams[selectedDrive].currentTrack = currentMicrostep[selectedDrive];
                } else {
                    trackParams[selectedDrive].currentTrack = currentMicrostep[selectedDrive] >> 2;
                }

                // Given that we just checked the phase signals, this is also a perfect time to clear the disk changed latch on Disk ///
                // But only do this if we're in Disk /// mode and not emulating a Disk II
                if (!disk2Emul) {
                    // If PH1 is asserted, then clear the latch for this drive since the host is acknowledging that it saw the change
                    if (gpioInReg & (1 << PH1)) {
                        diskChangedLatch[selectedDrive] = false;
                    }
                }

            }

            // If we just switched from one drive or track to another, then dispatch a read of the new drive's current track and possibly a write of the old drive's track
            // There's one situation in which we don't want to do this though, and it only applies when we're using a WOZ image
            // If we just changed tracks and both the previous and current tracks both point to the same TRKS entry, then it's not counted as a track change
            // So we're not supposed to dispatch a read/write of the new track in that case, since it's actually the same one as before
            bool changedTracks = metadata[selectedDrive]->imageType == WOZ ? (bufferStatus.bufferOwnerTrack >= 160 || metadata[selectedDrive]->wozTmap[trackParams[selectedDrive].currentTrack] != metadata[selectedDrive]->wozTmap[bufferStatus.bufferOwnerTrack]) 
                                                                            : (trackParams[selectedDrive].currentTrack != bufferStatus.bufferOwnerTrack);
            if (bufferStatus.bufferOwnerDrive != selectedDrive || changedTracks) {
                if (!trackParams[selectedDrive].pendingDispatch) {
                    // If a dispatch to the SD task isn't already pending, then we can set up a pending one with the current seek
                    trackParams[selectedDrive].pendingDispatch = true; // Mark that a dispatch is pending so we don't overwrite the pending command with a new one if the host seeks again
                }
                // Try to start the read and/or write for this seek on the SD card task if it isn't busy
                if (tryToStartSDDisk2(sdTaskInterface, &trackParams[selectedDrive], &bufferStatus, disk2GCRBuffer, disk2StagingBuffer)) {
                    trackParams[selectedDrive].pendingDispatch = false; // Clear the pendingDispatch flag since we just dispatched it
                }
            } else if (bufferStatus.bufferOwnerTrack != trackParams[selectedDrive].currentTrack) {
                // If we haven't "changed tracks" by the WOZ definition, but still executed a seek to a different track, then we still need to update bufferOwnerTrack to the new track so that we don't get stuck on the old one
                bufferStatus.bufferOwnerTrack = trackParams[selectedDrive].currentTrack;
            }

            // Also flash the activity LED just like we do in the other interfaces
            if ((esp_cpu_get_cycle_count() >> 25) & 1) {
                currLED = 1;
            } else {
                currLED = 0;
            }

            // Only do the actual write to the LED if its state has changed since the last iteration
            if (currLED != prevLED) {
                if (currLED) {
                    REG_WRITE(GPIO_OUT_W1TS_REG, 1 << LED);
                } else {
                    REG_WRITE(GPIO_OUT_W1TC_REG, 1 << LED);
                }
            }

            // Also set motorOn to true for whichever drive is selected
            trackParams[selectedDrive].motorOn = true;

            // Now that we're done with everything, update prevTrulySelected to the current trulySelected state
            prevTrulySelected = trulySelected;

        } else {
            // If no drive is selected, then we need to tri-state RDA and WRPROT and turn the LED off
            // Only do this on the very first iteration after the drive is deselected so that we don't waste a ton of time
            if (prevSelectedDrive != selectedDrive) {
                REG_WRITE(GPIO_ENABLE_W1TC_REG, (1 << RDA));
                REG_WRITE(GPIO_ENABLE_W1TC_REG, (1 << WRPROT));
                REG_WRITE(GPIO_OUT_W1TC_REG, 1 << LED);
                currLED = 0;
                // Also set motorOn to false for the previously-selected drive since it's no longer selected
                trackParams[prevSelectedDrive].motorOn = false;
                // And check to see if the buffer is dirty and needs to be written out; if so, then dispatch a write if one isn't already going
                if (bufferStatus.bufferDirty && !trackParams[bufferStatus.bufferOwnerDrive].pendingDispatch) {
                    trackParams[bufferStatus.bufferOwnerDrive].pendingDispatch = true;
                }
            }
        }

        // And last but not least, update the previous drive select to the current one
        prevSelectedDrive = selectedDrive;
        // As well as the previous LED state
        prevLED = currLED;
    }
}