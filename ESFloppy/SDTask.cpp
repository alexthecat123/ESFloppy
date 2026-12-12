#include <Arduino.h>
#include "esp_ota_ops.h"
#include "esp_rom_crc.h"
#include <U8g2lib.h>
#include <SdFat.h>
#include <Wire.h>
#include "config.h"
#include "configFileSD.h"
#include "diskLib.h"
#include "fwVersion.h"
#include "GCRLib.h"
#include "GPIO.h"
#include "profont6.h"
#include "SDTask.h"
#include "types.h"
#include "ui.h"
#include "uiHelpers.h"

// The SD card, OLED, and serial task that runs on the other core
// It handles reading/writing tracks to the SD card, updating the OLED, and handling serial comms
// This way, the main core can focus on the timing-sensitive protocol stuff without having to worry about all this overhead

SPIClass SD_SPI(HSPI); // These two lines make sure that we use hardware SPI at 20MHz for the SD card
#define SD_CONFIG SdSpiConfig(SD_CS, DEDICATED_SPI, SD_SCK_MHZ(20), &SD_SPI)

// Create the OLED display object; we want a SH1106-based 128x64 I2C display
U8G2_SH1106_128X64_NONAME_F_HW_I2C OLED(U8G2_R0, U8X8_PIN_NONE);

// Make an instance of the RTCStaging struct and place it in RTC memory
// By putting it into RTC memory, it'll persist across soft resets, so we can use it to stage NVS writes that will then happen on the next boot
// We have to stage them like this because Preferences requires interrupts to be enabled on both cores in order to write to NVS, but we disable them on the other core almost immediately
RTC_NOINIT_ATTR RTCStaging rtcStaging;

SdFat32 SDCard; // The SD card object
SdCard* card; // A pointer to the card object so we can use it in other files
File32 disk[4]; // The disk images for the drives; 0 is upper Twiggy, 1 is lower Twiggy/Sony, and 2/3 are only used in DCD/SmartPort mode
FatFile rootDir; // The root directory of the SD card

// Pointers to the disk image metadata for the four drives; these are declared in ESFloppy_Main.cpp
extern DiskImageMetadata* diskMetadataPointers[4];

// A buffer to hold a decoded Disk II or /// track
static uint8_t disk2DecodedBuffer[4096];

// The raw SD card data buffer from diskLib that we'll reuse here for the  firmware update code to save RAM
extern uint8_t rawDataBuffer[23552];

// The self-sync pattern used on all of Apple's GCR-encoded disks; used here for the Disk II and ///
static const uint8_t selfSync[5] = {0xFF, 0x3F, 0xCF, 0xF3, 0xFC}; 

// Whether the buffer was dirty before the SD task executed its command; used by the UI to determine whether the last op was a read or write
bool bufferWasDirty[4] = {false, false, false, false};

static char debugString[MAX_DEBUG_STRING_LENGTH]; // A string buffer for sending debug messages to the SD card task for printing over serial

DiskConfig diskAssignments; // The disk image assignments for DCD and SmartPort hard disk modes, read from the config file on the SD card

extern ConfigSettings configSettings; // The struct that holds all of the system settings that are saved to NVS and loaded on boot

bool newCommand = false; // We set this to true whenever we start executing a new command; it's cleared by the UI

u8x8_msg_cb originalU8g2Callback; // A pointer to the original u8g2 gpio_and_delay_cb callback that we save before we replace it

// An array of three WOZ image TMAPs, one for each Disk II or /// drive
uint8_t tmap[3][160];
// And an array of the number of bits in each track for each Disk II or /// drive
// And then we'll update it with the actual values for each track when we load an image
// A raw image will hard-code the values to DISK_II_TRACK_CELLS for all tracks, but a WOZ will have different values for each quarter-track
uint16_t disk2TrackBitCounts[3][160];

// The cellPointer from disk2Utils.cpp; we need to be able to rescale it when we change tracks in WOZ mode
extern uint32_t cellPointer;
// And the currentBitCount, also from disk2Utils.cpp for the same reason
extern uint32_t currentBitCount;
// The current bit cell timing in CPU cycles
extern uint32_t currentBitCellTime;

// This is a replacement callback for the u8g2 library's gpio_and_delay_cb that ignores the 300ms delay that OLED.begin() normally does when resetting the OLED
// For some reason, it does this delay regardless of whether or not the reset pin is enabled, and it lengthens our init time
// Which we need to be quick so that we can respond to drive enumeration in SP/DCD modes
uint8_t ignoreDelaysU8g2Callback(u8x8_t* u8x8, uint8_t msg, uint8_t argInt, void* argPtr) {
    if (msg == U8X8_MSG_DELAY_MILLI) {
        // If the caller wants us to delay, just return without doing anything
        return 1;
    } else {
        // Otherwise, call the default callback that we saved in originalU8g2Callback to handle it as normal
        return originalU8g2Callback(u8x8, msg, argInt, argPtr);
    }
}

// This function tries to dispatch any pending SD card operations (if there are any) to the SD card task if it's finished with its previous operation
// Use this for floppy drives, not for DCD/SmartPort
__attribute__((optimize("Ofast"))) IRAM_ATTR bool tryToStartSDFloppy(volatile SdTaskInterface* sdTaskInterface, TrackParams* trackParams, BufferStatus* bufferStatus) {
    if (!trackParams->pendingDispatch || !sdTaskInterface->finished || bufferStatus->stashCount != 0) {
        return false; // If there's nothing to dispatch, the SD card task isn't finished, or we haven't emptied the stash yet, then return false
    }
    if (!disk[trackParams->drive].isOpen()) {
        // If the disk image for the drive we're accessing isn't open, then we can't dispatch anything to the SD card task
        // So just return true to make the caller think that everything's okay
        // This should be okay because the Twiggy controller shouldn't ever interact with an ejected disk anyway
        // And of course set our flags to indicate that there's nothing pending anymore
        __sync_synchronize();
        sdTaskInterface->start = false;
        sdTaskInterface->finished = true;
        return true;
    }

    // Otherwise, start up the SD task with the pending operation
    // We need to set the command for the task to execute; if the track is dirty do a write, if it's not do a read
    // But downgrade a write to a read if the drive we're trying to write to is ejected
    if ((bufferStatus->bufferDirty && !disk[bufferStatus->bufferOwnerDrive].isOpen()) || !(bufferStatus->bufferDirty)) {
        sdTaskInterface->command = READ_TRACK;
    } else {
        sdTaskInterface->command = WRITE_READ_TRACK;
    }
    sdTaskInterface->writeTrack = bufferStatus->bufferOwnerTrack; // The track that we need to write back to the disk image
    sdTaskInterface->readTrack = trackParams->currentTrack; // Whatever track we ended up on and need to read
    sdTaskInterface->writeDrive = bufferStatus->bufferOwnerDrive; // We want to write writeTrack to the drive that currently owns the track buffer
    bufferStatus->bufferOwnerDrive = trackParams->drive; // Update the buffer owner drive and track to the ones we're currently working with
    bufferStatus->bufferOwnerTrack = trackParams->currentTrack;
    bufferStatus->bufferDirty = false; // Mark that the buffer is no longer dirty if it was before
    sdTaskInterface->readDrive = trackParams->drive; // And read readTrack from the drive that we're currently working with
    sdTaskInterface->finished = false; // We're obviously not finished anymore since we're dispatching a new operation
    __sync_synchronize(); // Call synchronize to make sure that everything above here is done before we move on
    sdTaskInterface->start = true; // Start the SD task
    return true; // And return true to indicate that we dispatched a new operation
}

// This is an alternate tryToStartSD for Disk II and /// emulation, which deals with some additional complexity of how we handle the track buffer
__attribute__((optimize("Ofast"))) IRAM_ATTR bool tryToStartSDDisk2(volatile SdTaskInterface* sdTaskInterface, TrackParams* trackParams, BufferStatus* bufferStatus, uint8_t* liveBuffer, uint8_t* stagingBuffer) {
    // If there's nothing pending, an existing SD op is in progress, or a Disk II load is already pending, then there's nothing to do here, so return false
    if (!trackParams->pendingDispatch || !sdTaskInterface->finished || bufferStatus->loadPending) {
        return false;
    }

    // Otherwise, we can actually get to work dispatching an SD card op
    // First, just check if there's a disk in the drive at all; if not, then just go ahead and call tryToStartSDFloppy without touching our buffers
    // This ensures that we don't accidentally discard a drive's pending writes if we switch to an empty drive while the buffer is dirty
    if (!disk[trackParams->drive].isOpen()) {
        return tryToStartSDFloppy(sdTaskInterface, trackParams, bufferStatus);
    }

    // Also be sure that the disk has been marked as inserted before we proceed; if it hasn't, then the disk's metadata may not have been filled in yet
    if (!diskMetadataPointers[trackParams->drive]->diskInserted) {
        return false; // If the disk isn't inserted, then we can't do anything, so just return false; we'll try again later
    }

    // We know that we have control over the stagingBuffer at this point, given that the SD task isn't running and we don't have a load pending
    // So go ahead and copy the liveBuffer into the stagingBuffer if it's dirty so that we can prep to write it out to the image
    if (bufferStatus->bufferDirty) {
        memcpy(stagingBuffer, liveBuffer, DISK_II_MAX_TRACK_SIZE);
        // Also save the length that the live buffer previously was into disk2TrackBitCounts
        // This way, if we write a NIB track back to the card and re-read it, we have the proper track length; it can change thanks to the expand/compress stuff
        diskMetadataPointers[bufferStatus->bufferOwnerDrive]->disk2TrackBitCounts[bufferStatus->bufferOwnerTrack] = currentBitCount;
    }

    // After that, simulate what a real drive would do while it's seeking like this; fill the liveBuffer with garbage (self-sync) instead of valid data
    for (uint32_t i = 0; i + 5 <= DISK_II_MAX_TRACK_SIZE; i += 5) {
        memcpy(&liveBuffer[i], selfSync, 5);
    }
    // And now actually try to dispatch the SD card op using the normal tryToStartSDFloppy function
    // We already know that we've met all of its conditions for dispatching an op based on the checks we did above, so it'll return true
    tryToStartSDFloppy(sdTaskInterface, trackParams, bufferStatus);
    // Next, we need to rescale the cellPointer from disk2Utils.cpp to the new track length since the length may have changed if this is a WOZ image
    // We don't want to just zero the cellPointer or let it continue from where it is because that won't account for the proper rotation of the disk
    // And certain copy-protection schemes will break if we don't do this
    // These lines will do nothing if the image isn't a WOZ or NIB, since the bit count is constant for every image type except those
    uint32_t newBitCount = diskMetadataPointers[bufferStatus->bufferOwnerDrive]->disk2TrackBitCounts[bufferStatus->bufferOwnerTrack];
    // Rescale the cellPointer to the new track length; only do this if the currentBitCount is nonzero to avoid division by zero
    cellPointer = (currentBitCount != 0) ? (cellPointer * newBitCount) / currentBitCount : 0;
    currentBitCount = newBitCount; // Update the currentBitCount to the new value
    // Next we need to do something interesting; for WOZ images, we have to rescale the track data to a 200ms rotation time
    // At 300RPM (the speed of a real Disk II), a full rotation takes 200ms, so we need to make sure that our full track comes out in that time, regardless of its length
    // This is important because certain copy-protection schemes rely on the timing of the data coming off the disk to be consistent
    // And it actually means that we ignore the wozOptimalBitTiming field in the WOZ metadata since that can cause the track to be longer or shorter than 200ms
    if (diskMetadataPointers[bufferStatus->bufferOwnerDrive]->imageType == WOZ) {
        // If the image is a WOZ, then do the rescale
        currentBitCellTime = (48000000 + newBitCount / 2) / newBitCount;
    } else {
        // If it's not, then the bit cell time is just 960; meaning a 4us bit cell
        currentBitCellTime = 960;
    }
    bufferStatus->loadPending = true; // And mark that we have a load pending
    return true; // And return true
}

// And this function is the same as the two above, but for the block-based DCD/SmartPort modes
__attribute__((optimize("Ofast"))) IRAM_ATTR bool tryToStartSDBlock(volatile SdTaskInterface* sdTaskInterface, uint32_t driveNum, uint32_t blockNum, bool write) {
    // This is significantly simpler than the floppy version because we don't have to worry about a shared buffer that may belong to a different drive
    // The DCD/SmartPort interfaces make sure that the current drive is done with its operation before starting a new one
    // So really all we need to do here is copy the parameters into the SD task interface and start it up if it's not already running
    if (!sdTaskInterface->finished) {
        return false; // If the SD card task isn't finished with its previous operation, then we can't start a new one
    }
    sdTaskInterface->command = (write) ? WRITE_BLOCK : READ_BLOCK; // Set the command to either read or write a block depending on the write parameter
    sdTaskInterface->writeDrive = driveNum; // Set the drive and block numbers for the operation
    sdTaskInterface->readDrive = driveNum;
    sdTaskInterface->writeTrack = blockNum;
    sdTaskInterface->readTrack = blockNum;
    sdTaskInterface->finished = false; // Mark that the SD card task is no longer finished since we're starting a new operation
    __sync_synchronize(); // Call synchronize to make sure that everything above here is done before we move on
    sdTaskInterface->start = true; // Start the SD card task
    return true; // And return true to indicate that we dispatched a new operation
}

volatile char debugRingBuf[16][MAX_DEBUG_STRING_LENGTH]; // The ring buffer that holds debug messages to be printed over serial
volatile uint32_t debugHead = 0; // Head and tail pointers for the ring buffer
volatile uint32_t debugTail = 0;

// This function is used to send debug messages (character strings) from the main core to the SD card task core
// They're stored in a ring buffer and printed over serial whenever the SD core gets a chance
void debugPrint(char* inString, uint32_t length) {
    if (length >= MAX_DEBUG_STRING_LENGTH) {
        return; // If the string is too long, then we can't print it
    }
    uint32_t nextSlot = (debugHead + 1) & 15; // Find the next open slot in the ring buffer that we can write this string to
    if (nextSlot == debugTail) {
        return; // If the ring buffer is full, then just give up; debug messages aren't THAT important
    }
    // Otherwise, copy the string into the buffer
    strncpy((char*)debugRingBuf[debugHead], inString, length); // Copy the string into the ring buffer at the head pointer
    debugRingBuf[debugHead][length] = '\0'; // Null-terminate the string too
    __sync_synchronize(); // Make sure that all the writes to the ring buffer are done before we update the head pointer
    // And now update the head pointer to indicate that there's a new message in the buffer
    debugHead = nextSlot;
}

// Checks if the firmware version string given in newVersion is newer than the string in currentVersion
// Returns true if newVersion is newer than currentVersion, false otherwise
// This is capable of comparing version strings with up to 3 decimal points (like 1.2.3 for instance)
// If you omit a decimal point, it assmumes the missing parts are 0 (so 1 is the same as 1.0.0)
bool isNewerVersion(const char* newVersion, const char* currentVersion) {
    uint32_t currentDigits[3] = {0, 0, 0}; // Arrays to hold the three parts of the version string for both versions
    uint32_t newDigits[3] = {0, 0, 0};
    // Split both version strings into their three parts using sscanf
    sscanf(currentVersion, "%u.%u.%u", &currentDigits[0], &currentDigits[1], &currentDigits[2]);
    sscanf(newVersion, "%u.%u.%u", &newDigits[0], &newDigits[1], &newDigits[2]);
    // Now iterate through the three parts of the version strings and compare them, starting with the most significant part
    for (uint32_t i = 0; i < 3; i++) {
        if (newDigits[i] != currentDigits[i]) {
            // Check if the new version's digit is different from the current version's, and if so, return
            // Return true if the new digit is greater and false if it's less
            return newDigits[i] > currentDigits[i];
        }
    }
    // If we get here, then the two versions were the same, so return false since newVersion isn't newer
    return false;
}

// This function checks to see if a firmware update file is present on the SD card and if so, upgrades/downgrades the firmware
void attemptFirmwareUpdate() {
    // First up, try to open the firmware update file on the SD card
    File32 updateFile;
    if (!updateFile.open("/esfloppy_fw.bin", O_RDONLY)) {
        // If we can't open the file, then it probably doesn't exist and there's no update to do, so just return
        return;
    }

    // If we succeeded in opening it, then we need to take a look at its header to make sure that it's valid
    FirmwareUpdateHeader header;
    if (updateFile.read(&header, sizeof(FirmwareUpdateHeader)) != sizeof(FirmwareUpdateHeader)) {
        // If we couldn't read the header, then the file is probably corrupted, so just close it and return without doing anything
        updateFile.close();
        return;
    }

    header.versionString[7] = '\0'; // Make sure the version string is null-terminated

    // But if we did read the header, then we need to make sure that it's an actual header and not just garbage data
    if (strncmp(header.magicString, "ESFloppy", 8) != 0) {
        // Start by making sure that the magic string is in fact "ESFloppy" and return if not
        updateFile.close();
        return;
    }

    // Now we know it's a real firmware file; check its version string to see if it's less than or equal to the current firmware version
    // If so, then there's no need to update, so just return
    // Add an extra check too so that the user can override the version requirement if they hold PREV and NEXT at the same time
    // If they do, this, we ignore the version check and allow them to "upgrade" to an older (or the same) FW version if they want to
    if (!isNewerVersion(header.versionString, FIRMWARE_VERSION) && !((digitalRead(PREV) == LOW) && (digitalRead(NEXT) == LOW))) {
        // If so, then there's no need to update, so return once again
        updateFile.close();
        return;
    }

    // If we get here, then we actually have an update to do, so see if we have a place to store it
    // In its default partition scheme, the ESP32 should have two OTA partitions that we can use to store firmware
    // We're using one of them for the current firmware, so find the other one and use it for the new one
    const esp_partition_t* updatePartition = esp_ota_get_next_update_partition(NULL);
    if ((updatePartition == NULL) || (header.firmwareSize > updatePartition->size)) {
        // If we couldn't find a partition to write to (the ESP is programmed with the wrong scheme) or the firmware is too big for the partition, then print an error
        updateFile.close();
        drawFwUpdateError("No space for new FW!");
        return;
    }

    // If we made it here, then we should be in good shape to actually start the update
    esp_ota_handle_t updateHandle;
    if (esp_ota_begin(updatePartition, header.firmwareSize, &updateHandle) != ESP_OK) {
        // If we failed to start the update, then print another error and return
        updateFile.close();
        drawFwUpdateError("Can't start update!");
        return;
    }

    // Now that we've started the update, we need to read the firmware data from the file and write it to the updatePartition
    uint8_t* fwBuffer = rawDataBuffer; // We're low on RAM, so reuse the rawDataBuffer from diskLib as a temp buffer for reading the firmware from the file
    uint32_t runningCRC = 0; // A running CRC that we compute as we write the firmware data to the partition
    uint32_t bytesWritten = 0; // How many bytes we've written so far
    while (bytesWritten < header.firmwareSize) {
        // Keep going until we've written the entire firmware file to the partition
        // Read data in chunks of 4KB (or less if we're at the end of the file and there's less than that left)
        uint32_t bytesToRead = min((uint32_t)4096, header.firmwareSize - bytesWritten);
        uint32_t bytesRead = updateFile.read(fwBuffer, bytesToRead);
        if (bytesRead != bytesToRead) {
            // If we didn't read the expected number of bytes, then something is wrong with the file, so abort, print an error, and return
            esp_ota_abort(updateHandle);
            updateFile.close();
            drawFwUpdateError("Can't read FW file!");
            return;
        }
        
        // Now try and write the data to the update partition
        if (esp_ota_write(updateHandle, fwBuffer, bytesRead) != ESP_OK) {
            // If we failed to write the data, then abort, print an error, and return just like before
            esp_ota_abort(updateHandle);
            updateFile.close();
            drawFwUpdateError("Failed to write FW!");
            return;
        }

        // Now update our running CRC with the data we just wrote
        runningCRC = esp_rom_crc32_le(runningCRC, fwBuffer, bytesRead);
        // Update the bytesWritten counter
        bytesWritten += bytesRead;
        // And update the progress bar on the OLED
        drawFwUpdateProgress(bytesWritten, header.firmwareSize, header.versionString);
    }

    // Once we're out of that loop, the firmware should be fully written, and we just need to finalize the update
    // Start by checking the CRC of the firmware we just wrote to make sure that it matches the expected CRC in the header
    if (runningCRC != header.firmwareCRC) {
        // If not, then abort with an error
        esp_ota_abort(updateHandle);
        updateFile.close();
        drawFwUpdateError("FW CRC mismatch!");
        return;
    }

    // If the CRC matches, then finalize the update
    if (esp_ota_end(updateHandle) != ESP_OK) {
        // If we failed to finalize the update, then abort with an error
        updateFile.close();
        drawFwUpdateError("Bad FW image!");
        return;
    }

    // And the very last thing: if all of that succeeded, then we need to switch the boot partition to the new firmware's partition
    // The beauty of this method is that if anything fails up to this point, the ESP will just keep booting from the old partition and nothing breaks
    // We only switch to the new partition here at the very end
    if (esp_ota_set_boot_partition(updatePartition) != ESP_OK) {
        // Abort with yet another error if this failed too
        updateFile.close();
        drawFwUpdateError("Boot switch failed!");
        return;
    }

    // If all of that succeeded, then we actually succeeded with the firmware update, so close the file and display a success message
    updateFile.close();
    drawFwUpdateSuccess(header.versionString);
    // The success message blocks until the user presses SEL, so when we get here, they'll have acknowledged the update and we can reboot into the new firmware
    ESP.restart();
}

// This is the actual task itself that runs on the other core
void sdCardTask(void* params) {
    SdTaskParams* sdTaskParams = (SdTaskParams*)params; // First, cast the params pointer from void to the correct type (SdTaskParams)
    Serial.begin(115200); // Serial is handled from this task, so start it here
    Serial.setTxTimeoutMs(0); // Make sure that serial doesn't block if nothing is reading from the other end
    Serial.println("Starting ESFloppy...");
    SD_SPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS); // Start comms with the SD card using our hardware SPI instance
    // Now initialize the OLED
    Wire.begin(OLED_SDA, OLED_SCL); // Start the I2C bus for the OLED
    // And now, we would normally just call OLED.begin() to initialize it
    // But it takes 300ms longer than it should because of a delay in the library that waits for the OLED to reset, even if we don't have a reset pin
    // So we need to replace u8g2's gpio_and_delay_cb callback with our own that ignores the delay, call OLED.begin(), and then restore the original callback
    originalU8g2Callback = OLED.getU8x8()->gpio_and_delay_cb; // Save the original callback
    OLED.getU8x8()->gpio_and_delay_cb = ignoreDelaysU8g2Callback; // Replace it with our own
    OLED.begin(); // Init the OLED (which will now take about 35ms instead of 300ms)
    OLED.getU8x8()->gpio_and_delay_cb = originalU8g2Callback; // And then put the original one back
    // Clear the display since there might be garbage on it after reset
    OLED.clearBuffer();
    // Set the default font and text settings for the OLED
    //OLED.setFont(u8g2_font_Untitled16PixelSansSerifBitmap_tr);
    OLED.setFont(u8g2_font_profont6_tr); // u8g2_font_profont11_tf
    OLED.setFontRefHeightExtendedText(); // Not sure what this one does; I copy-pasted it from one of the u8g2 examples
    OLED.setDrawColor(1);
    OLED.setFontPosTop(); // Same goes for this one
    OLED.setFontDirection(0);
    // And now move onto the SD card
    if (!SDCard.begin(SD_CONFIG)) { // Initialize the SD card with our hardware SPI instance
        Serial.println("SD card initialization failed! Halting..."); // And print an error/go into an infinite loop on failure
        // Display an error message and the "bad SD card" icon on the OLED as well
        OLED.clearBuffer();
        OLED.drawStr(((OLED.getDisplayWidth() - OLED.getStrWidth("SD card init failed!")) / 2), 0, "SD card init failed!");
        OLED.drawStr(((OLED.getDisplayWidth() - OLED.getStrWidth("Is a card inserted?")) / 2), MENU_ITEM_HEIGHT * 1, "Is a card inserted?");
        drawSDErrorIcon(((128 - SD_ERROR_ICON_WIDTH) / 2), ((MENU_ITEM_HEIGHT * 2) + (OLED.getDisplayHeight() - (MENU_ITEM_HEIGHT * 2) - SD_ERROR_ICON_HEIGHT) / 2));
        OLED.sendBuffer();
        while(1) {
            // Make sure to call vTaskDelay instead of just a plain while(1) loop so that the watchdog doesn't reset the ESP32
            vTaskDelay(1);
        }
    }
    card = SDCard.card(); // Now that the card is initialized, store a pointer to its object
    // Now try to open the SD card's root directory as an experiment to make sure that we can actually read from it
    if (!rootDir.open("/")) {
        // If we fail, then the SD card is bad or maybe has an unsupported filesystem, so print an error just like we did earlier and halt
        Serial.println("Failed to open SD card root directory! Halting...");
        OLED.clearBuffer();
        OLED.drawStr(((OLED.getDisplayWidth() - OLED.getStrWidth("Can't open SD root!")) / 2), 0, "Can't open SD root!");
        OLED.drawStr(((OLED.getDisplayWidth() - OLED.getStrWidth("Make sure it's FAT32.")) / 2), MENU_ITEM_HEIGHT * 1, "Make sure it's FAT32.");
        drawSDErrorIcon(((128 - SD_ERROR_ICON_WIDTH) / 2), ((MENU_ITEM_HEIGHT * 2) + (OLED.getDisplayHeight() - (MENU_ITEM_HEIGHT * 2) - SD_ERROR_ICON_HEIGHT) / 2));
        OLED.sendBuffer();
        while(1) {
            vTaskDelay(1);
        }
    }
    // Now that we know we can talk to the SD card, check for a firmware update file and if it's present, update the firmware
    attemptFirmwareUpdate();
    // If we end up here, then there was no firmware update to do (the ESP will reboot if there was one)
    // So now go ahead and deal with the config settings stored in NVS
    initConfig();
    // Start by checking the magic number in RTC memory to see if the config settings have been changed and need to be written out to NVS
    // We do that here during the next reboot instead of immediately when the settings are changed since writes to NVS require interrupts to be enabled on BOTH cores
    // Also check that the reset reason was a software reset as opposed to a crash or something, just to be safe
    if (rtcStaging.magicNumber == RTC_MAGIC_NUMBER && esp_reset_reason() == ESP_RST_SW) {
        // If the magic number is correct, then we need to write the config settings to NVS
        writeConfig(rtcStaging.settings);
    }
    rtcStaging.magicNumber = 0; // Clear the magic number in RTC memory so we only write the config settings to NVS once per change
    configSettings = readConfig(); // And now read in whatever the current settings are from NVS into our configSettings struct
    closeConfig();
    // Set the OLED contrast to the saved brightness value we just read from NVS
    OLED.setContrast(configSettings.brightness);
    // And set the system type for all image metadata structs to the proper system type based on the NVS emulMode
    // Note that we don't do anything with driveType here; it gets auto-loaded from the disk image metadata whenever a disk is inserted
    // So the entire point of our emulMode setting is to prevent the UI from allowing the user to load a disk that doesn't match the desired type
    if (configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeTwiggy) {
        // If we're in either of the Lisa modes, then the system type is Lisa
        diskMetadataPointers[0]->systemType = SystemLisa;
        diskMetadataPointers[1]->systemType = SystemLisa;
        diskMetadataPointers[2]->systemType = SystemLisa;
        diskMetadataPointers[3]->systemType = SystemLisa;
    } else if (configSettings.emulMode == ModeSonyMac || configSettings.emulMode == ModeDCD) {
        // But if we're in the Sony Mac or DCD (HD20) mode, then the system type is Mac
        diskMetadataPointers[0]->systemType = SystemMac;
        diskMetadataPointers[1]->systemType = SystemMac;
        diskMetadataPointers[2]->systemType = SystemMac;
        diskMetadataPointers[3]->systemType = SystemMac;
    } else if (configSettings.emulMode == ModeSmartPortHD || configSettings.emulMode == ModeSmartPortFD 
            || configSettings.emulMode == ModeSingleDiskII || configSettings.emulMode == ModeDualDiskII 
            || configSettings.emulMode == ModeIntDisk3 || configSettings.emulMode == ModeExtDisk3) {
        // And if we're in SmartPort or Disk II or Disk /// mode, then the system type is Apple II/III
        diskMetadataPointers[0]->systemType = SystemAppleIIandIII;
        diskMetadataPointers[1]->systemType = SystemAppleIIandIII;
        diskMetadataPointers[2]->systemType = SystemAppleIIandIII;
        diskMetadataPointers[3]->systemType = SystemAppleIIandIII;
    }

    // Now that all of that stuff has been configured, let's initialize our GPIO pins
    // Since we reuse several of the same pins for different purposes depending on the emulation mode, we need to pass our emulMode into initPins
    initPins((EmulMode)configSettings.emulMode);

    readConfigFile(&diskAssignments); // Next, read the DCD/SmartPort disk image assignments from the config file (if there are any)
    sdTaskParams->diskMetadata[0]->driveIndex = 0; // Set the drive index for the upper drive (or Disk II)
    sdTaskParams->diskMetadata[1]->driveIndex = 1; // And also for the lower/Sony/other Disk II drive
    sdTaskParams->diskMetadata[2]->driveIndex = 2; // And for the other two drives for DCD/SmartPort/Disk ///
    sdTaskParams->diskMetadata[3]->driveIndex = 3;
    // Also set the wozTmap pointers for each of the metadata structs to point to the correct TMAP in our tmap array
    sdTaskParams->diskMetadata[0]->wozTmap = tmap[0];
    sdTaskParams->diskMetadata[1]->wozTmap = tmap[1];
    sdTaskParams->diskMetadata[2]->wozTmap = tmap[2];
    // As well as the disk2TrackBitCounts pointers
    sdTaskParams->diskMetadata[0]->disk2TrackBitCounts = disk2TrackBitCounts[0];
    sdTaskParams->diskMetadata[1]->disk2TrackBitCounts = disk2TrackBitCounts[1];
    sdTaskParams->diskMetadata[2]->disk2TrackBitCounts = disk2TrackBitCounts[2];
    // Drive 3 doesn't have a tmap or disk2TrackBitCounts since we only ever have a max of 3 Disk II or /// drives
    // But we still need to alias Drive 3's wozTmap and disk2TrackBitCounts to something so we don't have a null pointer; some of my code assumes uniform metadata structs for all 4 drives
    // So just point them to the same arrays as Drive 2's; this drive will never touch them anyway
    sdTaskParams->diskMetadata[3]->wozTmap = tmap[2];
    sdTaskParams->diskMetadata[3]->disk2TrackBitCounts = disk2TrackBitCounts[2];

    // Now that we have the disk assignments, open the disk images that are assigned to the drives
    // If we're not in one of the modes that actually uses the diskAssignments, then this just won't do anything
    // Note that we need to do this now, BEFORE we show the welcome screen, so that we're able to respond to any rapid enumerations from the host
    // The Apple II in SmartPort mode and the Mac in DCD mode will enumerate drives very quickly after power-on, and we need to be able to respond well before the status screen shows up
    // If we miss the enumeration window, then too bad; the host won't ever see the drive
    loadBootTimeImages();

    Serial.println("ESFloppy is ready!"); // We're pretty much ready to go at this point, so print a ready message
    __sync_synchronize(); // And make sure that everything above here is truly done before we continue
    
    // Since the images are now loaded and emulation is ready to go even if the UI isn't up yet, we can tell the main core that we're ready to start emulating
    // From this moment onward, we should be able to respond to any enumerations that the host might try to send us
    // And hopefully we reach this point within no more than a couple hundred milliseconds after power-on...
    sdTaskParams->sdTaskInterface->initDone = true;

    // Initialization is done now, and we don't ever want this task to exit, so infinite-loop in here
    while (1) {
        if (!sdTaskParams->sdTaskInterface->start) {
            // If we haven't been told to start processing a request, then just wait a little while and check again
            // While we're at it, might as well print out any debug messages that have been sent to us from the main core
            while ((debugTail != debugHead) && !sdTaskParams->sdTaskInterface->start) {
                Serial.print((const char*)debugRingBuf[debugTail]); // Print the next debug message in the ring buffer
                debugTail = (debugTail + 1) & 15; // And move the tail pointer to the next message in the ring buffer
            }
            // Also call the uiUpdate function to update the OLED if necessary
            uiUpdate();
            vTaskDelay(1);
            continue;
        }
        // Otherwise, we need to get to work processing the request
        // First, call __sync_synchronize to make sure that the compiler doesn't optimize/rearrange any of our accesses to the shared sdTaskInterface struct
        // Basically, it ensures that everything above __sync_synchronize is done before everything below it
        // If we put a corresponding call at the site where we set start = true, then we can be sure that optimization doesn't cause the two tasks to write the struct at the same time
        __sync_synchronize();
        newCommand = true; // Don't forget to set our newCommand flag to true
        // Things are pretty easy from here on; first check if we need to write a track, and if so, do it
        if (sdTaskParams->sdTaskInterface->command == WRITE_READ_TRACK) {
            bufferWasDirty[sdTaskParams->sdTaskInterface->writeDrive] = true; // Mark that the buffer was dirty before we executed this command
            
            // There are two different ways to write a track depending on whether it's Sony/Twiggy or Disk II or ///
            // So handle both paths here, starting with Disk II and ///
            if (configSettings.emulMode == ModeSingleDiskII || configSettings.emulMode == ModeDualDiskII || configSettings.emulMode == ModeIntDisk3 || configSettings.emulMode == ModeExtDisk3) {
                // If it's a Disk II (or ///), then we need to start by decoding the GCR data into the decoded track buffer if this is a raw image
                // We don't need to do this for a WOZ image since there we just want to write the flux directly to the file
                ImageType imageType = sdTaskParams->diskMetadata[sdTaskParams->sdTaskInterface->writeDrive]->imageType;
                bool isRaw = (imageType == RAW_DO || imageType == RAW_PO || imageType == RAW_5and3);
                if (isRaw) {
                    // Remember that we're reusing trackBufferGCR from Sony/Twiggy as our live buffer, and trackBufferDecoded as our staging buffer to save RAM
                    decodeDiskIITrackFromGCR(sdTaskParams->sdTaskInterface->writeTrack, (uint8_t*)sdTaskParams->trackBufferDecoded, disk2DecodedBuffer, sdTaskParams->diskMetadata[sdTaskParams->sdTaskInterface->writeDrive]);
                }
                // Now write the track to the disk image; if it's a raw image, then write the decoded track buffer, otherwise write the raw GCR data directly from the staging buffer (trackBufferDecoded)
                writeDiskIITrack(sdTaskParams->sdTaskInterface->writeTrack, &disk[sdTaskParams->sdTaskInterface->writeDrive], isRaw ? disk2DecodedBuffer : (uint8_t*)sdTaskParams->trackBufferDecoded, sdTaskParams->diskMetadata[sdTaskParams->sdTaskInterface->writeDrive]);
            } else {
                // If it's a Sony/Twiggy drive, then we need to decode the GCR data into the decoded track buffer and then write it to the disk image
                // No memcpy needed here because we have the stash to handle the race condition for us; in hindsight a stupid way of doing things but I know better now
                decodeSonyTwiggyTrackFromGCR(sdTaskParams->sdTaskInterface->writeTrack, sdTaskParams->trackBufferGCR, sdTaskParams->trackBufferDecoded, sdTaskParams->diskMetadata[sdTaskParams->sdTaskInterface->writeDrive]);
                // If a -1 arrives here (the Twiggy timing track), then it goes through as a 255 and writeTrack rejects it, just like we want
                writeSonyTwiggyTrack(sdTaskParams->sdTaskInterface->writeTrack, &disk[sdTaskParams->sdTaskInterface->writeDrive], sdTaskParams->trackBufferDecoded, sdTaskParams->diskMetadata[sdTaskParams->sdTaskInterface->writeDrive]);
            }
        }
        if (sdTaskParams->sdTaskInterface->command == READ_TRACK || sdTaskParams->sdTaskInterface->command == WRITE_READ_TRACK) {
            // If the command is either a read OR write, then we now need to read the requested track and encode it to GCR
            // Once again, handle both the Disk II and Sony/Twiggy cases
            if (configSettings.emulMode == ModeSingleDiskII || configSettings.emulMode == ModeDualDiskII || configSettings.emulMode == ModeIntDisk3 || configSettings.emulMode == ModeExtDisk3) {
                // In the Disk II and /// case, start by reading the track from the SD card
                // If it's a raw image, then read it into the decoded track buffer, but if it's a WOZ, then read it straight into the staging buffer (trackBufferDecoded) since we don't need to encode it into GCR
                ImageType imageType = sdTaskParams->diskMetadata[sdTaskParams->sdTaskInterface->readDrive]->imageType;
                bool isRaw = (imageType == RAW_DO || imageType == RAW_PO || imageType == RAW_5and3);
                if (!readDiskIITrack(sdTaskParams->sdTaskInterface->readTrack, &disk[sdTaskParams->sdTaskInterface->readDrive], isRaw ? disk2DecodedBuffer : (uint8_t*)sdTaskParams->trackBufferDecoded, sdTaskParams->diskMetadata[sdTaskParams->sdTaskInterface->readDrive])) {
                    // If the read failed, fill the staging buffer with self-sync so that the drive sees this as an empty track
                    // Remember, to save memory, the staging buffer is just sdTaskParams->trackBufferDecoded from Sony/Twiggy mode
                    for (uint32_t i = 0; i + 5 <= DISK_II_MAX_TRACK_SIZE; i += 5) {
                        memcpy(&((uint8_t*)sdTaskParams->trackBufferDecoded)[i], selfSync, 5);
                    }
                } else if (isRaw) {
                    // If the read succeeded, and it's a raw image, then encode it into GCR and store it in our staging buffer (trackBufferDecoded)
                    // If we fail to encode a sector, it'll just get left alone as whatever it was before
                    encodeDiskIITrackToGCR(sdTaskParams->sdTaskInterface->readTrack, disk2DecodedBuffer, (uint8_t*)sdTaskParams->trackBufferDecoded, sdTaskParams->diskMetadata[sdTaskParams->sdTaskInterface->readDrive]);
                }
            } else {
                // And now do the Sony/Twiggy case
                // Same deal here with the -1 for the Twiggy timing track as in the write case; readTrack will reject it and not read anything
                readSonyTwiggyTrack(sdTaskParams->sdTaskInterface->readTrack, &disk[sdTaskParams->sdTaskInterface->readDrive], sdTaskParams->trackBufferDecoded, sdTaskParams->diskMetadata[sdTaskParams->sdTaskInterface->readDrive]);
                encodeSonyTwiggyTrackToGCR(sdTaskParams->sdTaskInterface->readTrack, sdTaskParams->trackBufferDecoded, sdTaskParams->trackBufferGCR, sdTaskParams->diskMetadata[sdTaskParams->sdTaskInterface->readDrive]);
            }
        }
        else if (sdTaskParams->sdTaskInterface->command == CLOSE_IMAGE) {
            // If the command is to close the disk image for the currently-selected drive, then obey
            closeImage(&disk[sdTaskParams->sdTaskInterface->readDrive], sdTaskParams->diskMetadata[sdTaskParams->sdTaskInterface->readDrive]);
            // If we're in SmartPort FD mode, then we also need to clear the disk assignment for that drive in the config file
            if (configSettings.emulMode == ModeSmartPortFD) {
                diskAssignments.spFdImagePaths[sdTaskParams->sdTaskInterface->readDrive][0] = '\0';
                // And write the config back out to the SD card
                writeConfigFile(&diskAssignments);
            }
        } else if (sdTaskParams->sdTaskInterface->command == READ_BLOCK) {
            // If the command is a block read for the DCD/SmartPort modes, then read the requested block and store it into the track buffer
            // I'll just reuse trackBufferDecoded so that we don't have to allocate a separate buffer for no reason
            if (sdTaskParams->diskMetadata[sdTaskParams->sdTaskInterface->readDrive]->diskInserted) {
                if (readLBA(sdTaskParams->sdTaskInterface->readTrack, &disk[sdTaskParams->sdTaskInterface->readDrive], (uint8_t*)sdTaskParams->trackBufferDecoded, sdTaskParams->diskMetadata[sdTaskParams->sdTaskInterface->readDrive])) {
                    sdTaskParams->sdTaskInterface->resultCode = 0; // If the read succeeded, set the result code to 0 to indicate success
                } else {
                    // Otherwise, the block was out of range, so set the result code to 1 to indicate this
                    sdTaskParams->sdTaskInterface->resultCode = 1;
                }
            } else {
                // If the disk isn't inserted, then we can't read anything, so set the result code to 2 to indicate this
                sdTaskParams->sdTaskInterface->resultCode = 2;
            }
        } else if (sdTaskParams->sdTaskInterface->command == WRITE_BLOCK) {
            // And same deal with a block write with the same result codes as for the read
            if (sdTaskParams->diskMetadata[sdTaskParams->sdTaskInterface->writeDrive]->diskInserted) {
                if (writeLBA(sdTaskParams->sdTaskInterface->writeTrack, &disk[sdTaskParams->sdTaskInterface->writeDrive], (uint8_t*)sdTaskParams->trackBufferDecoded, sdTaskParams->diskMetadata[sdTaskParams->sdTaskInterface->writeDrive])) {
                    sdTaskParams->sdTaskInterface->resultCode = 0;
                } else {
                    sdTaskParams->sdTaskInterface->resultCode = 1;
                }
            } else {
                sdTaskParams->sdTaskInterface->resultCode = 2;
            }
        }
        // Now that we're done, synchronize again to make sure that everything above here is truly done before we say we're done
        __sync_synchronize();
        // And finally, set finished high and start low to tell the main core that we're done
        sdTaskParams->sdTaskInterface->start = false;
        sdTaskParams->sdTaskInterface->finished = true;
    }
}