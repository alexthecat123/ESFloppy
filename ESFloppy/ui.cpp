#include <Arduino.h>
#include <SdFat.h>
#include <U8g2lib.h>
#include "config.h"
#include "configFileSD.h"
#include "diskLib.h"
#include "types.h"
#include "ui.h"
#include "uiErrorScreen.h"
#include "uiFilePicker.h"
#include "uiHelpers.h"
#include "uiSettingsMenu.h"
#include "uiState.h"
#include "veryImportantFile.cpp"

// All of the source code for ESFloppy's OLED-based UI

// The maximum number of screens that we can have on the stack at once
// Note that this is NOT the max directory depth, which is something completely different and is handled within the file browser screen itself
// This is just the total number of "high-level" screens that we can have on the stack, like status, file browser, and settings
#define SCREEN_STACK_SIZE 8

#define WRITE_INDICATOR_DURATION 500 // How long (in ms) the write indicator stays on after a write occurs
#define STATUS_INDICATOR_DURATION 100 // How long (in ms) the status indicator stays non-idle a read or write occurs

#define FADE_DELAY 30000 // How long (in ms) of inactivity before the OLED dims itself

// We need a stack to hold multiple different screens so that we can push and pop them as we navigate through the UI
// This makes going back to a previous screen easy since we can just pop it off the stack
Screen* screenStack[SCREEN_STACK_SIZE] = {nullptr}; // Initialize the screen stack to all null pointers
uint32_t screenStackIndex = 0; // How many screens are currently on the stack

Screen *currentScreen = nullptr; // A pointer to the current screen that we're on in the UI

// Flag that gets set whenever something on screen has changed and the framebuffer needs to be resent to the OLED
static bool redrawScreen = true;

// The disk image metadata and the image files that are currently inserted (or not) in the drives
// These are the same ones that are set up in SDTask and used throughout the emulator, but we need them here too
extern DiskImageMetadata* diskMetadataPointers[4];
extern File32 disk[4];

// This is the struct that holds all of the system settings that are saved to NVS and loaded on boot
ConfigSettings configSettings;

// The real-time status of the drives, straight from sonyInterface, twiggyInterface, and disk2Interface, so we can show it on the status screen
// These are literally just the TrackParams and BufferStatus structs used internally by the drive interfaces, so they're always fully up to date
extern TrackParams* sonyUiTrackParams;
extern BufferStatus* sonyUiBufferStatus;
extern TrackParams* twiggyUiTrackParams[2];
extern BufferStatus* twiggyUiBufferStatus;
extern TrackParams* disk2UiTrackParams[4]; // We only have a max of 3 Disk /// drives, but we make an array of 4 so the UI can always iterate over 4 drive slots without OOB worries
extern BufferStatus* disk2UiBufferStatus;

// The sdTaskInterface struct that we use to communicate with the SD card task; used to get drive status in the block-based emulation modes
extern volatile SdTaskInterface sdTaskInterface;

extern DiskConfig diskAssignments; // The disk image assignments for DCD and SmartPort hard disk modes, read from the config file on the SD card

extern char driveFilenames[4][1024]; // The filenames of the disk images that are currently inserted into the drives; used by the file picker to check for duplicates

// The cat screen is the first thing that the user sees when they turn on ESFloppy
// It shows my "famous" LisaDraw cat drawing that you might've seen on Adrian's Digital Basement during his Lisa restoration series
// I realize that this is completely useless, but everyone who's seen it absolutely loves it, so it's staying in for sure
Screen catScreen = {
    catEnter, // The function that gets called when we enter the cat screen
    catTick, // The function that gets called periodically while we're on the cat screen
    catButtonPress, // The function that gets called when a button is pressed while we're on the cat screen
    catDrawScreen // The function that gets called to draw the cat screen
};

// The welcome screen is the next thing that the user sees once the cat goes away
// It shows a welcome message, tells them what drive type they're emulating, and gives them the option to go to the settings screen
Screen welcomeScreen = {
    welcomeEnter, // The function that gets called when we enter the welcome screen
    welcomeTick, // The function that gets called periodically while we're on the welcome screen
    welcomeButtonPress, // The function that gets called when a button is pressed while we're on the welcome screen
    welcomeDrawScreen // The function that gets called to draw the welcome screen
};

// The settings screen can be accessed from the welcome screen and allows the user to configure their ESFloppy
// You can't exit this screen and go to any other screen; your only option is to reboot
Screen settingsScreen = {
    settingsEnter,
    settingsTick,
    settingsButtonPress,
    settingsDrawScreen
};

// The status screen is the screen that we show when the UI is idle; it shows the current state of the drives/disks
Screen statusScreen = {
    statusEnter,
    statusTick,
    statusButtonPress,
    statusDrawScreen
};

// The file picker screen is probably pretty self-explanatory; it's what lets the user choose what image they want to insert into a drive
Screen filePickerScreen = {
    filePickerEnter,
    filePickerTick,
    filePickerButtonPress,
    filePickerDrawScreen
};

// The error screen that we show when something goes wrong, complete with a custom message and X icon
Screen errorScreen = {
    errorEnter,
    errorTick,
    errorButtonPress,
    errorDrawScreen
};

// Marks the whole screen as dirty and needing to be redrawn/sent to the OLED
void redrawWholeScreen() {
    redrawScreen = true;
    markAllPagesDirty();
}

// Marks the screen as needing to be redrawn, but only sends the region covering rows yStart through yEnd to the OLED
// This is much more efficient than redrawing the whole screen, and avoids blocking the SD task for the time of a full frame
void redrawRegion(uint32_t yStart, uint32_t yEnd) {
    redrawScreen = true;
    markRegionDirty(yStart, yEnd);
}

// This function pushes a new screen onto the screen stack and makes it the current screen
void pushScreen(Screen* newScreen) {
    // If the current screen is not null, then we need to push it onto the stack
    // Make sure that the stack isn't full too
    if (currentScreen != nullptr && screenStackIndex < SCREEN_STACK_SIZE) {
        screenStack[screenStackIndex] = currentScreen; // Push the current screen onto the top of the stack
        screenStackIndex++; // And increment to the next slot in the stack for the next push
    }
    currentScreen = newScreen; // Make the new screen the current screen
    currentScreen->enter(); // And call the enter function for the new screen
    redrawWholeScreen(); // The whole screen just changed, so everything has to be redrawn
}

// This function pops the current screen off the screen stack and makes the previous screen the current screen
void popScreen() {
    // Make sure that the stack isn't empty before we pop it
    if (screenStackIndex > 0) {
        screenStackIndex--;
        currentScreen = screenStack[screenStackIndex]; // Otherwise, make the previous screen the current screen
        screenStack[screenStackIndex] = nullptr; // And clear out the slot that we just popped
    } else {
        // If the stack is in fact empty, then go back to the status screen
        currentScreen = &statusScreen;
    }
    // Now that the screen has changed, call its enter function and redraw the whole screen just like for pushScreen
    currentScreen->enter();
    redrawWholeScreen();
}

// Returns how many drives the current emulation mode actually has; DCD and SmartPort have four, Twiggy has two, Sony has one
// Single Disk II and internal Disk /// have one, dual Disk II has two, and external Disk /// has three
static uint32_t getDriveCount() {
    if (configSettings.emulMode == ModeDCD || configSettings.emulMode == ModeSmartPortHD || configSettings.emulMode == ModeSmartPortFD) {
        return 4;
    } else if (configSettings.emulMode == ModeTwiggy || configSettings.emulMode == ModeDualDiskII) {
        return 2;
    } else if (configSettings.emulMode == ModeExtDisk3) {
        return 3;
    } else {
        return 1;
    }
}

// This function returns the drive index that corresponds to a given display slot on the status screen
// In all but Sony mode, drive 0 goes to slot 0 (the top slot), drive 1 to the next one, and so on
// But in Sony mode, the single drive (drive 1) always goes into slot 0 and the bottom slot is unused
static uint32_t driveForScreenSlot(uint32_t slot) {
    if (configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeSonyMac) {
        return 1; // In Sony mode, the single drive is always drive 1
    }
    return slot; // Otherwise, just return the slot number as the drive index
}

// Returns the proper trackParams struct for a given drive, depending on whether we're in Twiggy, Sony, or Disk II or /// mode
static TrackParams* getTrackParams(uint32_t drive) {
    // In Twiggy mode, return the appropriate trackParams for the given drive
    if (configSettings.emulMode == ModeTwiggy) {
        return twiggyUiTrackParams[drive];
    // But in Sony mode, just return the one single trackParams struct that we have
    } else if (configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeSonyMac) {
        return sonyUiTrackParams;
    // And in Disk II and /// mode, return the appropriate trackParams just like for Twiggy
    } else {
        return disk2UiTrackParams[drive];
    }
}

// This is the same thing as getTrackParams, but for the bufferStatus struct instead of trackParams
static BufferStatus* getBufferStatus() {
    if (configSettings.emulMode == ModeTwiggy) {
        return twiggyUiBufferStatus;
    } else if (configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeSonyMac) {
        return sonyUiBufferStatus;
    } else {
        return disk2UiBufferStatus;
    }
}

uint32_t welcomeStartTime = 0; // The time at which we entered the welcome (or cat) screen, so we can tell how long we've been on it
uint32_t lastInteractionTime = 0; // The last time there was any user or disk interaction; used to determine when to dim the display

// This function gets called when we first enter the cat screen
void catEnter() {
    // There's really not much at all to do here
    welcomeStartTime = millis(); // Just record the time we entered the cat screen
    // And then mark the whole screen as dirty since it's about to get redrawn with our lovely cat image
    redrawWholeScreen();
}

// This function gets called periodically while we're on the cat screen
void catTick(uint32_t currentTime) {
    // The only thing we need to do here is figure out how long we've been on the cat screen and leave if it's been long enough
    if (currentTime - welcomeStartTime >= 1000) {
        // If it's been more than 1 second, then we need to get out of here and go to the welcome screen
        // Clear out the screen stack just to be safe, and then go to the welcome screen
        screenStackIndex = 0;
        screenStack[0] = nullptr;
        currentScreen = &welcomeScreen;
        currentScreen->enter();
    }

}

// This function gets called when a button is pressed while we're on the cat screen
void catButtonPress(bool buttonStates[3]) {
    // We don't actually care about button presses on this screen, so just do nothing here
}

// This function gets called to draw my lovely LisaDraw cat drawing on the OLED
void catDrawScreen() {
    OLED.clearBuffer();
    OLED.drawXBM(0, 0, 128, 64, catDrawingBits);
}

// This function gets called when we first enter the welcome screen
void welcomeEnter() {
    // This is literally identical to catEnter; just get the start time and mark the whole screen as dirty
    welcomeStartTime = millis();
    redrawWholeScreen();
}

// This function gets called periodically while we're on the welcome screen
void welcomeTick(uint32_t currentTime) {
    // As with the cat screen, figure out if we've been here for long enough and leave if so
    if (currentTime - welcomeStartTime >= 3000) {
        // If it's been more than 3 seconds, then get out of here and go to the status screen
        // If the user wanted to go to the settings screen, they would've pressed SEL and welcomeButtonPress would've handled it
        // Clear out the screen stack so that we don't accidentally go back to the welcome screen once in operational mode
        screenStackIndex = 0;
        screenStack[0] = nullptr;
        currentScreen = &statusScreen;
        currentScreen->enter();
    }

}

// This function gets called when a button is pressed while we're on the welcome screen
void welcomeButtonPress(bool buttonStates[3]) {
    // The only button that matters on the welcome screen is SEL; if it's pressed, then we need to head to the settings screen
    if (buttonStates[1]) {
        pushScreen(&settingsScreen);
    }
}

// This function gets called to draw the welcome screen on the OLED
// The screen is in the following format:
/*
   Welcome to ESFloppy!
   Mode: Lisa 400K/800K
    |---------------|
    |     Icon      |
    |_______________|
   SEL: Open settings...
*/
void welcomeDrawScreen() {
    char buffer[40]; // Use this temp buffer to build some of the lines of text that we need to draw
    OLED.clearBuffer(); // Clear the OLED's framebuffer before we draw anything
    // Start by drawing the welcome message at the top of the screen
    snprintf(buffer, sizeof(buffer), "Welcome to ESFloppy!");
    OLED.drawStr(((128 - OLED.getStrWidth(buffer)) / 2), 0, buffer); // Make sure to center it horizontally too
    // Next, build the emulation mode string based on the emulMode setting
    // For 400K/800K we want "Lisa 400K/800K" or "Mac 400K/800K", but for Twiggy just say "Twiggy" regardless of system type
    if (configSettings.emulMode == ModeTwiggy) {
        snprintf(buffer, sizeof(buffer), "Mode: Twiggy");
    } else if (configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeSonyMac) {
        snprintf(buffer, sizeof(buffer), "Mode: %s 400K/800K", (configSettings.emulMode == ModeSonyLisa) ? "Lisa" : "Mac");
    } else if (configSettings.emulMode == ModeDCD) {
        // In DCD mode, just say Hard Disk 20 since the user probably has no idea what DCD means
        snprintf(buffer, sizeof(buffer), "Mode: Hard Disk 20");
    } else if (configSettings.emulMode == ModeSmartPortHD) {
        // We also have SmartPort hard drive mode
        snprintf(buffer, sizeof(buffer), "Mode: SmartPort HD");
    } else if (configSettings.emulMode == ModeSmartPortFD) {
        // And SmartPort floppy drive mode
        snprintf(buffer, sizeof(buffer), "Mode: UniDisk 3.5\"");
    } else if (configSettings.emulMode == ModeSingleDiskII) {
        // Single Disk II drive emulation
        snprintf(buffer, sizeof(buffer), "Mode: Single Disk II");
    } else if (configSettings.emulMode == ModeDualDiskII) {
        // Dual Disk II drive emulation
        snprintf(buffer, sizeof(buffer), "Mode: Dual Disk II");
    } else if (configSettings.emulMode == ModeIntDisk3) {
        // Internal Disk /// drive emulation
        snprintf(buffer, sizeof(buffer), "Mode: Int. Disk ///");
    } else if (configSettings.emulMode == ModeExtDisk3) {
        // External Disk /// drive emulation
        snprintf(buffer, sizeof(buffer), "Mode: Ext. Disk ///");
    }

    OLED.drawStr(((128 - OLED.getStrWidth(buffer)) / 2), (2 + (MENU_ITEM_HEIGHT * 1)), buffer); // And draw it once it's built, making sure to center it too
    // Now draw the appropriate system icon in the middle of the screen based on the current emulation mode
    if (configSettings.emulMode == ModeTwiggy) {
        // For Twiggy, draw a Lisa 1 icon
        drawLisa1Icon(((128 - LISA1_ICON_WIDTH) / 2), (((MENU_ITEM_HEIGHT * 7) - (2 + (MENU_ITEM_HEIGHT * 2)) - LISA1_ICON_HEIGHT) / 2) + (2 + (MENU_ITEM_HEIGHT * 2)));
    } else if (configSettings.emulMode == ModeSonyLisa) {
        // For Lisa 400K/800K, draw a Lisa 2 icon
        drawLisa2Icon(((128 - LISA2_ICON_WIDTH) / 2), (((MENU_ITEM_HEIGHT * 7) - (2 + (MENU_ITEM_HEIGHT * 2)) - LISA2_ICON_HEIGHT) / 2) + (2 + (MENU_ITEM_HEIGHT * 2)));
    } else if (configSettings.emulMode == ModeSonyMac) {
        // For Mac 400K/800K, draw a Happy Mac icon
        drawHappyMacIcon(((128 - HAPPYMAC_ICON_WIDTH) / 2), (((MENU_ITEM_HEIGHT * 7) - (2 + (MENU_ITEM_HEIGHT * 2)) - HAPPYMAC_ICON_HEIGHT) / 2) + (2 + (MENU_ITEM_HEIGHT * 2)));
    } else if (configSettings.emulMode == ModeDCD) {
        // For DCD, draw a Hard Disk 20 icon
        drawHD20Icon(((128 - HD20_ICON_WIDTH) / 2), (((MENU_ITEM_HEIGHT * 7) - (2 + (MENU_ITEM_HEIGHT * 2)) - HD20_ICON_HEIGHT) / 2) + (2 + (MENU_ITEM_HEIGHT * 2)));
    } else if (configSettings.emulMode == ModeSmartPortHD) {
        // For SmartPort hard drive mode, draw another hard disk icon
        drawSmartPortHDIcon(((128 - SMARTPORT_HD_ICON_WIDTH) / 2), (((MENU_ITEM_HEIGHT * 7) - (2 + (MENU_ITEM_HEIGHT * 2)) - SMARTPORT_HD_ICON_HEIGHT) / 2) + (2 + (MENU_ITEM_HEIGHT * 2)));
    } else if (configSettings.emulMode == ModeSmartPortFD) {
        // For SmartPort floppy drive mode, draw a UniDisk 3.5
        drawSmartPortFDIcon(((128 - SMARTPORT_FD_ICON_WIDTH) / 2), (((MENU_ITEM_HEIGHT * 7) - (2 + (MENU_ITEM_HEIGHT * 2)) - SMARTPORT_FD_ICON_HEIGHT) / 2) + (2 + (MENU_ITEM_HEIGHT * 2)));
    } else if (configSettings.emulMode == ModeSingleDiskII) {
        // There are four different possibilities for Disk II and /// icons, starting with the single Disk II icon
        drawDisk2SingleWelcomeIcon(((128 - DISK2_SINGLE_WELCOME_ICON_WIDTH) / 2), (((MENU_ITEM_HEIGHT * 7) - (2 + (MENU_ITEM_HEIGHT * 2)) - DISK2_SINGLE_WELCOME_ICON_HEIGHT) / 2) + (2 + (MENU_ITEM_HEIGHT * 2)));
    } else if (configSettings.emulMode == ModeDualDiskII) {
        // We also have a dual Disk II icon
        drawDisk2DualWelcomeIcon(((128 - DISK2_DUAL_WELCOME_ICON_WIDTH) / 2), (((MENU_ITEM_HEIGHT * 7) - (2 + (MENU_ITEM_HEIGHT * 2)) - DISK2_DUAL_WELCOME_ICON_HEIGHT) / 2) + (2 + (MENU_ITEM_HEIGHT * 2)));
    } else if (configSettings.emulMode == ModeIntDisk3) {
        // The internal Disk /// icon, which is an Apple ///
        drawDisk3IntWelcomeIcon(((128 - DISK3_INT_WELCOME_ICON_WIDTH) / 2), (((MENU_ITEM_HEIGHT * 7) - (2 + (MENU_ITEM_HEIGHT * 2)) - DISK3_INT_WELCOME_ICON_HEIGHT) / 2) + (2 + (MENU_ITEM_HEIGHT * 2)));
    } else if (configSettings.emulMode == ModeExtDisk3) {
        // And the external Disk /// icon
        drawDisk3ExtWelcomeIcon(((128 - DISK3_EXT_WELCOME_ICON_WIDTH) / 2), (((MENU_ITEM_HEIGHT * 7) - (2 + (MENU_ITEM_HEIGHT * 2)) - DISK3_EXT_WELCOME_ICON_HEIGHT) / 2) + (2 + (MENU_ITEM_HEIGHT * 2)));
    }
    // And finally, put the settings prompt below all of that, ensuring it's horizontally centered as well
    snprintf(buffer, sizeof(buffer), "SEL: Open Settings...");
    OLED.drawStr(((128 - OLED.getStrWidth(buffer)) / 2), (MENU_ITEM_HEIGHT * 7), buffer);
}


// These are all of the things that the status screen remembers in between ticks so that ti can tell when something has changed and needs to be redrawn
extern bool bufferWasDirty[4]; // Whether the buffer was dirty before the SD task executed its command; this is written by the SD task itself
static char imageFilename[4][256]; // The filename of each disk image
static uint32_t chainLength; // The number of drives in the SmartPort or DCD chain
static bool diskInserted[4]; // Whether or not each disk was inserted last time we checked
static int32_t lastTrack[4]; // The track number that each drive was on
static uint32_t prevDCDBlock[4] = {0, 0, 0, 0}; // The last block number that we accessed on each DCD drive
static bool lastSide[4]; // The side of the disk that each drive was on
static bool lastMotorState[4]; // Each drive's motor state
static uint32_t writeIndicatorStopTime[4]; // The time at which the write indicator for each drive should stop being displayed
static bool lastWriteIndicator[4]; // The last state of the write indicator for each drive, so we can tell when it changes and needs to be redrawn
static uint32_t scrollOffset[4]; // How far in characters each drive's filename has scrolled so far
static uint32_t scrollTime[4]; // When the last scroll step happened for each drive's filename
uint32_t selectedDrive = 1; // Which drive is currently selected for the user to interact with; not relevant for Sony mode
static uint32_t selHoldTime = 0; // How long SEL has been held down for; used to check for long presses
static bool selPressed = false; // Whether the SEL button is currently held down to begin with
static bool selActedUpon = false; // Whether or not we've already acted upon a SEL button press yet
static uint32_t selTargetDrive = 0; // The drive that's being targeted by the current SEL press
extern bool newCommand; // Whether or not we executed a new command since the last tick; used for the block-based modes

// This function refreshes the filename of the disk image that's inserted into the given drive
// This actually accesses the filesystem, so it can be slow and should only be called when the image has changed
static void refreshImageFilename(uint32_t drive) {
    imageFilename[drive][0] = '\0';
    // Only proceed if the disk is actually inserted and the file is open
    if (diskMetadataPointers[drive]->diskInserted && disk[drive].isOpen()) {
        // If the disk is inserted and the file is open, then copy its name into the appropriate imageFilename buffer
        if (disk[drive].getName(imageFilename[drive], sizeof(imageFilename[drive])) == 0) {
            // If the copy fails for some reason, then put a placeholder name in there so that we don't end up with a blank string
            strncpy(imageFilename[drive], "ERROR: Failed to get image name!", sizeof(imageFilename[drive]) - 1);
            imageFilename[drive][sizeof(imageFilename[drive]) - 1] = '\0'; // Don't forget to null-terminate!
        }
    }
    scrollOffset[drive] = 0; // We just stuck a new filename into the buffer, so reset the scroll offset back to the start
    scrollTime[drive] = millis(); // And same goes for the scroll timer
}

// Builds the disk type string for a given drive into the provided buffer of the given length
static void buildTypeString(uint32_t drive, char* outString, uint32_t length) {
    DiskImageMetadata* metadata = diskMetadataPointers[drive]; // Start by getting the metadata for this drive
    // Now build the string based on the drive type, image type, and whether tags are present
    const char* geometryString = ""; // First we need to figure out the geometry string based on the drive type
    // This is 400K, 800K, Twiggy, Disk II or ///, and then empty strings for DCD/SmartPort since we don't use them there
    if (metadata->driveType == Drive400) {
        geometryString = "400K";
    } else if (metadata->driveType == Drive800) {
        geometryString = "800K";
    } else if (metadata->driveType == DriveTwiggy) {
        geometryString = "Twiggy";
    } else if (metadata->driveType == DriveDCD) {
        geometryString = "";
    } else if (configSettings.emulMode == ModeSingleDiskII || configSettings.emulMode == ModeDualDiskII || configSettings.emulMode == ModeIntDisk3) {
        if (metadata->imageType == RAW_DO || metadata->imageType == RAW_PO) {
            geometryString = "16-Sector ";
        } else if (metadata->imageType == WOZ) {
            // For WOZ, we need to check the wozBootSectorFormat field in our metadata to determine ou image geometry
            switch (metadata->wozBootSectorFormat) {
                case 0:
                    // 0 is an unknown format, but don't display "Unknown" because it's a very common case
                    // Just keep it blank instead so that only "WOZ" shows on the screen from down below
                    geometryString = "";
                    break;
                case 1:
                    // 1 means 16-sector
                    geometryString = "16-Sector ";
                    break;
                case 2:
                    // 2 means 13-sector
                    geometryString = "13-Sector ";
                    break;
                case 3:
                    // 3 means mixed 13/16-sector
                    geometryString = "13/16-Sector ";
                    break;
                default:
                    // Anything else is unknown too; once again keep it blank
                    geometryString = "";
                    break;
            }
        } else if (metadata->imageType == NIB) {
            // NIB stays blank since we can't say anything about its geometry
            geometryString = "";
        } else {
            geometryString = "13-Sector ";
        }
    } else if (configSettings.emulMode == ModeExtDisk3) {
        // Keep the string shorter for external Disk /// than for internal and Disk II since the UI is more cramped
        if (metadata->imageType == RAW_DO || metadata->imageType == RAW_PO) {
            geometryString = "16S ";
        } else if (metadata->imageType == WOZ) {
            // For WOZ, check the wozBootSectorFormat field again to figure out our geometry
            switch (metadata->wozBootSectorFormat) {
                case 0:
                    // Unknown goes blank again, just like before
                    geometryString = "";
                    break;
                case 1:
                    geometryString = "16S ";
                    break;
                case 2:
                    geometryString = "13S ";
                    break;
                case 3:
                    geometryString = "13/16S ";
                    break;
                default:
                    geometryString = "";
                    break;
            }
        } else if (metadata->imageType == NIB) {
            geometryString = "";
        } else {
            geometryString = "13S ";
        }
    } else if (metadata->driveType == DriveSmartPortHD || metadata->driveType == DriveSmartPortFD) {
        geometryString = "";
    }
    // Then use an snprintf to combine this with some other info for specific drive types; for instance, Sony/Twiggy drives show the format and whether the image has tags
    // As an example, a 400K DC42 with tags would display as "400K DC42 Image + Tags"
    // When we're in ARCHIVE mode, we show the type as "400K (or 800K) Archive"
    if (metadata->driveType == Drive400 || metadata->driveType == Drive800 || metadata->driveType == DriveTwiggy) {
        snprintf(outString, length, "%s %s%s", geometryString,
                (metadata->imageType == DC42) ? "DC42" : (metadata->imageType == ARCHIVE) ? "Archive" : "Raw",
                metadata->tagsPresent ? "+Tags" : "");
    // Disk II and /// show the 16-sector or 13-sector format (if applicable), and whether it's a DO, PO, NIB, or WOZ image
    // Shorten it for the external Disk /// since we have less space to work with in the UI there
    } else if (configSettings.emulMode == ModeSingleDiskII || configSettings.emulMode == ModeDualDiskII || configSettings.emulMode == ModeIntDisk3) {
        snprintf(outString, length, "%s%s", geometryString, 
                (metadata->imageType == RAW_DO || metadata->imageType == RAW_5and3) ? "DOS" : (metadata->imageType == RAW_PO) ? "ProDOS" : (metadata->imageType == NIB) ? "NIB Image" : "WOZ");
    } else if (configSettings.emulMode == ModeExtDisk3) {
        snprintf(outString, length, "%s%s", geometryString, 
                (metadata->imageType == RAW_DO || metadata->imageType == RAW_5and3) ? "DO" : (metadata->imageType == RAW_PO) ? "PO" : (metadata->imageType == NIB) ? "NIB" : "WOZ");
    } else {
        snprintf(outString, length, "%s", geometryString);
    }

    // In Sony, Single Disk II, and Internal Disk /// mode, we show the write protect "lock" icon at the end of the type string if the image is write protected
    if (metadata->driveType == Drive400 || metadata->driveType == Drive800 || configSettings.emulMode == ModeSingleDiskII || configSettings.emulMode == ModeIntDisk3) {
        if (metadata->readOnly && metadata->diskInserted) {
            // Append the lock icon to the end of the string; it's character 0x7F in the font
            strncat(outString, " \x7F", length - strlen(outString) - 1);
        }
    }
}

// Draws a Twiggy or Disk II drive's status using half the screen (32 pixels)
// y is the coordinate of the top of the block
// The format of the screen is:
/*
|------| 0 LOS 1.0.dc42
| Icon | Twiggy DC42+Tags
|______| Trk 00 S0 Idle
*/
static void drawDriveCompact(uint32_t drive, uint32_t y, uint32_t currentTime) {
    char buffer[40]; // Use this temp buffer to build some of the lines of text that we need to draw
    DiskImageMetadata* metadata = diskMetadataPointers[drive]; // Get the metadata for this drive's image
    TrackParams* trackParams = getTrackParams(drive); // And its trackParams

    // Start by drawing the Twiggy or Disk II drive icon itself
    // Draw it in inverse video if the drive is selected for user interaction, otherwise draw it normally
    if (configSettings.emulMode == ModeTwiggy) {
        drawTwiggyIcon(1, y + 4, (drive == selectedDrive));
    } else {
        (drive == 0) ? drawMedDisk2D1Icon(1, y + (((OLED.getHeight() / 2) - MED_DISK2_D1_ICON_HEIGHT) / 2), (drive == selectedDrive)) : drawMedDisk2D2Icon(1, y + (((OLED.getHeight() / 2) - MED_DISK2_D2_ICON_HEIGHT) / 2), (drive == selectedDrive));
    }

    // Now draw the drive number badge in the top-left corner next to the filename; it's drawn in inverse video for readability
    // If the drive is write-protected, then draw a lock icon in the badge as well; the lock is character 0x7F in the font
    snprintf(buffer, sizeof(buffer), "%d%s", (int)(drive + 1), (metadata->readOnly && metadata->diskInserted) ? "\x7F" : "");
    uint32_t badgeWidth = drawInvertedString(28, y, buffer, false); // Draw the inverse badge and get its width
    uint32_t nameStartX = 28 + badgeWidth + 4; // And then figure out where the filename should start based on that width

    // Everything else changes depending on whether or not a disk is inserted
    if (metadata->diskInserted) {
        // If a disk is inserted, then start by drawing the filename of the image
        // Remember that we want to scroll it if it's too long to fit, so use drawClippedText for that
        drawClippedText(nameStartX, y, 128 - nameStartX, imageFilename[drive], scrollOffset[drive]);
        // Next build and draw the image type string (the "Twiggy DC42+Tags" or "16-Sector ProDOS" line)
        buildTypeString(drive, buffer, sizeof(buffer));
        OLED.drawStr(28, y + 2 + (MENU_ITEM_HEIGHT * 1), buffer);
        // A Twiggy's two heads are on opposite sides of the spindle, so one carriage position means two different
        // track numbers: side 0 is at 45 - T and side 1 is at T. Showing just one of them would not match what the Lisa thinks
        // Now draw the track/side/status line, which is a bit more complex than what we'd do for Sony
        // On Twiggy, the track number differs depending on which side we're on; it's just currentTrack for side 1, but 45-currentTrack for side 0
        // And there's also a currentTrack = -1 case for the calibration track, which we also need to handle
        // Start by building the track portion of the string
        char trackString[15];
        if (trackParams->currentTrack < 0) {
            // If we're on the calibration track, then just display "Trk CAL" instead of a number, regardless of which side we're on
            // This case will never happen for Disk II or ///, so it's harmless there
            snprintf(trackString, sizeof(trackString), "Trk CAL");
        } else {
            // Otherwise, display the track number based on the side
            // We have to do this differently for Twiggy vs Disk II and /// because Twiggy's side 0 tracks are 45 - T while Disk II is just T
            if (configSettings.emulMode == ModeTwiggy) {
                snprintf(trackString, sizeof(trackString), "Trk %02d ", ((trackParams->side == 0) ? (int)(45 - trackParams->currentTrack) : (int)trackParams->currentTrack));
            } else {
                // If it's a WOZ image, then we need to divide the track number by 4 to get the actual track number, since WOZ tracks are stored as quarter-tracks
                snprintf(trackString, sizeof(trackString), "Track %02d", metadata->imageType == WOZ ? (int)trackParams->currentTrack >> 2 : (int)trackParams->currentTrack);
            }
        }
        // Now do the side portion of the string, which is just "S0" or "S1"
        // This won't be used on Disk II or ///; only on Twiggy
        char sideString[3];
        snprintf(sideString, sizeof(sideString), "S%d", (int)trackParams->side);
        // And finally, the status portion of the string, which is "Idle", "Read", or "Write" depending on the motor state and whether the buffer was dirty before the SD task executed its most recent command
        char statusString[6];
        if (!trackParams->motorOn) {
            // If the motor is off, then the drive is idle
            snprintf(statusString, sizeof(statusString), "Idle ");
        } else if (currentTime < writeIndicatorStopTime[drive]) {
            // If the motor is on and the write indicator set by the status tick function is still active, then the drive is writing
            snprintf(statusString, sizeof(statusString), "Write");
        } else {
            // If the motor is on but the write indicator is inactive, then the drive is reading
            snprintf(statusString, sizeof(statusString), "Read ");
        }

        // Now combine all of those into the final line and draw it
        // For a Twiggy, this will be "Trk 00 S0 Idle" or similar, while for Disk II and /// it will be "Track 00  Idle"
        snprintf(buffer, sizeof(buffer), "%s %s %s", trackString, (configSettings.emulMode == ModeTwiggy) ? sideString : "", statusString);
        OLED.drawStr(28, y + 4 + (MENU_ITEM_HEIGHT * 2), buffer);
    } else {
        // If a disk is NOT inserted, then just display a message telling the user to insert one
        OLED.drawStr(nameStartX, y, "No disk!");
        snprintf(buffer, sizeof(buffer), "Pick drive %d and", (int)(drive + 1));
        OLED.drawStr(28, y + 2 + (MENU_ITEM_HEIGHT * 1), buffer);
        OLED.drawStr(28, y + 4 + (MENU_ITEM_HEIGHT * 2), "hit SEL to load.");
    }
}

// Draws a Sony, single Disk II, or single (internal) Disk /// drive's status using the whole screen
// y is the coordinate of the top of the block, which should pretty much always be 0 here
// The format of the screen is:
/*
LOS 3.0 Disk 1.image
Non-Macintosh Disk
400K DC42 + Tags
|-----| Idle
|Icon | Track 00 Side 0
|_____| Buffer dirty!
SEL: Force Eject
*/
static void drawDriveExpanded(uint32_t drive, uint32_t y, uint32_t currentTime) {
    char lineBuffer[63]; // This is the temp buffer that we'll use to build the various lines of text that we need to draw
    DiskImageMetadata* metadata = diskMetadataPointers[drive]; // Get the metadata for this drive so we can figure out what to draw
    TrackParams* trackParams = getTrackParams(drive); // And also get its trackParams

    // If a disk isn't inserted, then just fill the top two lines of the screen with a message telling the user to insert one
    if (!metadata->diskInserted) {
        //OLED.drawFrame(3, y + 6, 22, 24);
        OLED.drawStr(0, y, "No disk inserted!");
        OLED.drawStr(0, y + 1 + (MENU_ITEM_HEIGHT * 1), "Hit SEL to load one.");
        // Also put the disk icon in the center of the screen instead of off to the side
        if (configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeSonyMac) {
            drawBigFloppyIcon(((OLED.getWidth() - BIG_35_FLOPPY_ICON_WIDTH) / 2), y + (MENU_ITEM_HEIGHT * 2) + (((OLED.getHeight() - (MENU_ITEM_HEIGHT * 2)) - BIG_35_FLOPPY_ICON_HEIGHT) / 2));
        } else if (configSettings.emulMode == ModeSingleDiskII) {
            drawDisk2SingleWelcomeIcon(((OLED.getWidth() - DISK2_SINGLE_WELCOME_ICON_WIDTH) / 2), y + (MENU_ITEM_HEIGHT * 2) + (((OLED.getHeight() - (MENU_ITEM_HEIGHT * 2)) - DISK2_SINGLE_WELCOME_ICON_HEIGHT) / 2));
        } else if (configSettings.emulMode == ModeIntDisk3) {
            drawDisk3WelcomeIcon(((OLED.getWidth() - DISK3_ALT_WELCOME_ICON_WIDTH) / 2), y + (MENU_ITEM_HEIGHT * 2) + (((OLED.getHeight() - (MENU_ITEM_HEIGHT * 2)) - DISK3_ALT_WELCOME_ICON_HEIGHT) / 2));
        }
        return; // And that's about it
    }

    // But if a disk is inserted, then we have some more fun stuff to print
    // First up, draw the Sony or Disk II or /// drive icon in the bottom half of the screen on the left side
    if (configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeSonyMac) {
        drawSonyIcon(3, y + 4 + (MENU_ITEM_HEIGHT * 3), false);
    } else if (configSettings.emulMode == ModeSingleDiskII) {
        drawDisk2SingleWelcomeIcon(3, y + 4 + (MENU_ITEM_HEIGHT * 2));
    } else if (configSettings.emulMode == ModeIntDisk3) {
        drawDisk3WelcomeIcon(3, y + 4 + (MENU_ITEM_HEIGHT * 2));
    }

    // Then continue by printing the filename of the disk image, which scrolls if it's too long to fit on the screen
    drawClippedText(0, y, 128, imageFilename[drive], scrollOffset[drive]);

    // Next, print the image's volume name if it's a DC42 in Sony mode, or a "No Name" line if it's a raw Sony
    // The volume name is a Pascal string, not a C string, so copy it to our buffer and null-terminate it before we mess with it
    // If the name is "-not a Macintosh disk-", then print "Non-Macintosh Disk" instead, since that's a bit more user-friendly
    // If we're in ARCHIVE mode, print the name as "Container Disk"
    if ((configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeSonyMac) && (metadata->imageType == DC42)) {
        // Start by copying the volume name into our string buffer
        uint32_t nameLength = metadata->header.nameLength;
        if (nameLength > sizeof(lineBuffer) - 1) {
            // Make sure we don't overflow our buffer by capping the name length to the buffer length
            nameLength = sizeof(lineBuffer) - 1;
        }
        for(uint32_t i = 0; i < nameLength; i++) {
            lineBuffer[i] = metadata->header.volumeName[i];
        }
        lineBuffer[nameLength] = '\0'; // Don't forget the null terminator

        // then do the "not a macintosh disk" check
        if (strcmp(lineBuffer, "-not a Macintosh disk-") == 0) {
            OLED.drawStr(0, y + 1 + (MENU_ITEM_HEIGHT * 1), "Non-Macintosh Disk");
        } else {
            OLED.drawStr(0, y + 1 + (MENU_ITEM_HEIGHT * 1), lineBuffer); // Otherwise, just draw the volume name as-is
        }
    } else if ((configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeSonyMac) && (metadata->imageType == RAW)) {
        OLED.drawStr(0, y + 1 + (MENU_ITEM_HEIGHT * 1), "No Name"); // Draw "No Name" for raw Sony images
    } else if ((configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeSonyMac) && (metadata->imageType == ARCHIVE)) {
        // Draw "Container Disk" for archive images
        OLED.drawStr(0, y + 1 + (MENU_ITEM_HEIGHT * 1), "Container Disk");
    }

    // Next up is the disk type string, which is built in the buildTypeString function that we wrote earlier
    buildTypeString(drive, lineBuffer, sizeof(lineBuffer));
    // This goes on line 2 if we're in Disk II or /// mode, or Line 3 in Sony mode
    bool sonyMode = (configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeSonyMac);
    OLED.drawStr(0, y + 2 + (MENU_ITEM_HEIGHT * (sonyMode ? 2 : 1)), lineBuffer);

    // Now onto the bottom half of the screen; we need to print the main drive status, which is "Idle", "Read", or "Write" depending on what the drive is doing
    // This is based on the state of the motor and the bufferStatus struct
    // The horizontal position is dependent on whether we're in Sony mode or Disk II or /// mode
    if (!trackParams->motorOn) {
        // If the motor is off, then the drive is idle
        OLED.drawStr(sonyMode ? 30 : (DISK2_SINGLE_WELCOME_ICON_WIDTH + 8), y + 3 + (MENU_ITEM_HEIGHT * (sonyMode ? 3 : 2)), "Idle");
    } else if (currentTime < writeIndicatorStopTime[drive]) {
        // If the motor is on and the write indicator set by the status tick function is still active, then the drive is writing
        OLED.drawStr(sonyMode ? 30 : (DISK2_SINGLE_WELCOME_ICON_WIDTH + 8), y + 3 + (MENU_ITEM_HEIGHT * (sonyMode ? 3 : 2)), "Write");
    } else {
        // If the motor is on but the write indicator is inactive, then the drive is reading
        OLED.drawStr(sonyMode ? 30 : (DISK2_SINGLE_WELCOME_ICON_WIDTH + 8), y + 3 + (MENU_ITEM_HEIGHT * (sonyMode ? 3 : 2)), "Read");
    }

    // Next up we need to print the current track and side numbers that we're accessing
    // Force the side number to 0 if the motor is off since HDS is meaningless (just a register address) when the motor is off
    // Don't print the side part at all if this is a Disk II or ///
    if (configSettings.emulMode == ModeSonyMac || configSettings.emulMode == ModeSonyLisa) {
        snprintf(lineBuffer, sizeof(lineBuffer), "Track %02d  Side %d", (int)trackParams->currentTrack, ((trackParams->motorOn && diskMetadataPointers[drive]->driveType != Drive400) ? (int)trackParams->side : 0));
    } else {
        // If it's a WOZ image, then we need to divide the track number by 4 to get the actual track number, since WOZ tracks are stored as quarter-tracks
        snprintf(lineBuffer, sizeof(lineBuffer), "Track %02d", metadata->imageType == WOZ ? (int)trackParams->currentTrack >> 2 : (int)trackParams->currentTrack);
    }
    OLED.drawStr(sonyMode ? 30 : (DISK2_SINGLE_WELCOME_ICON_WIDTH + 8), y + 4 + (MENU_ITEM_HEIGHT * (sonyMode ? 4 : 3)), lineBuffer);

    // And then we need to print the buffer dirty indicator if the buffer is currently dirty, as a warning to the user that they shouldn't turn off the power
    if (getBufferStatus()->bufferDirty) {
        OLED.drawStr(sonyMode ? 30 : (DISK2_SINGLE_WELCOME_ICON_WIDTH + 8), y + 5 + (MENU_ITEM_HEIGHT * (sonyMode ? 5 : 4)), "Buffer dirty!");
    } else {
        // If the buffer isn't dirty, then just leave the line blank
        OLED.drawStr(sonyMode ? 30 : (DISK2_SINGLE_WELCOME_ICON_WIDTH + 8), y + 5 + (MENU_ITEM_HEIGHT * (sonyMode ? 5 : 4)), "");
    }

    // And last but not least, we need to print "SEL: Force Eject" for Sony and "SEL: Eject" for Disk II and ///
   if (configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeSonyMac) {
        OLED.drawStr(2, y + 6 + (MENU_ITEM_HEIGHT * 6), "SEL: Force Eject");
    } else {
        OLED.drawStr(2, y + 6 + (MENU_ITEM_HEIGHT * 6), "SEL: Eject");
    }
}

// Draws an external Disk /// drive's status, taking up a third of the height of the screen
// Given that the screen is 64 pixels tall but each line is 8 pixels tall, we can only fit 2 lines of text per drive
// So the format of each drive's status is:
/*
|------| 2 fileName.po
| ICON | 16S PO Trk 00 Read
|______|
*/
static void drawDriveThirdHeight(uint32_t drive, uint32_t y, uint32_t currentTime) {
      char buffer[40]; // Use this temp buffer to build some of the lines of text that we need to draw
    DiskImageMetadata* metadata = diskMetadataPointers[drive]; // Get the metadata for this drive's image
    TrackParams* trackParams = getTrackParams(drive); // And its trackParams

    // Now draw the Disk /// icon for this drive, in inverse video if this is the currently-selected drive
    if (selectedDrive == drive) {
        drawSmallDisk3Icon(1, y + (((OLED.getHeight() / 3) - SMALL_DISK3_ICON_HEIGHT) / 2), true);
    } else {
        drawSmallDisk3Icon(1, y + (((OLED.getHeight() / 3) - SMALL_DISK3_ICON_HEIGHT) / 2), false);
    }

    // Now do the drive number badge in inverse video next to the filename
    // Since external Disk /// drives are numbered 2-4 (drive 1 is internal), add 2 to the drive number
    // And if the drive is write-protected, then draw a lock icon (character 0x7F) in the badge too
    snprintf(buffer, sizeof(buffer), "%d%s", (int)(drive + 2), (metadata->readOnly && metadata->diskInserted) ? "\x7F" : "");
    uint32_t badgeWidth = drawInvertedString(SMALL_DISK3_ICON_WIDTH + 4, y, buffer, false); // Draw the inverse badge and get its width
    uint32_t nameStartX = SMALL_DISK3_ICON_WIDTH + 4 + badgeWidth + 4; // And then figure out where the filename should start based on that width

    // Now chgeck if a disk in inserted because the rest of the display depends on that
    if (metadata->diskInserted) {
        // If so, then draw the image's filename, taking scrolling into account
        drawClippedText(nameStartX, y, 128 - nameStartX, imageFilename[drive], scrollOffset[drive]);
        // Next build and draw the image type, track, and status line, which is really packed since we only have 2 lines here
        // Start with the type; just kidding, we don't have room for it, so it's commented out now
        // buildTypeString(drive, buffer, sizeof(buffer));
        // Then the track
        char trackString[15];
        // If it's a WOZ image, then we need to divide the track number by 4 to get the actual track number, since WOZ tracks are stored as quarter-tracks
        snprintf(trackString, sizeof(trackString), "Track %02d", metadata->imageType == WOZ ? (int)trackParams->currentTrack >> 2 : (int)trackParams->currentTrack);
        // And finally, the status
        char statusString[6];
        if (!trackParams->motorOn) {
            // If the motor is off, then the drive is idle
            snprintf(statusString, sizeof(statusString), "Idle");
        } else if (currentTime < writeIndicatorStopTime[drive]) {
            // If the motor is on and the write indicator set by the status tick function is still active, then the drive is writing
            snprintf(statusString, sizeof(statusString), "Write");
        } else {
            // If the motor is on but the write indicator is inactive, then the drive is reading
            snprintf(statusString, sizeof(statusString), "Read");
        }

        // Now combine all three of these strings together into a single line in the buffer and draw it
        // I've actually omitted the type string since there ended up not being room for it, so it's just "Track 00 Read" now
        //snprintf(buffer, sizeof(buffer), "%s %s %s", buffer, trackString, statusString);
        snprintf(buffer, sizeof(buffer), "%s %s", trackString, statusString);
        OLED.drawStr(SMALL_DISK3_ICON_WIDTH + 4, y + 2 + (MENU_ITEM_HEIGHT * 1), buffer);
    } else {
        // If a disk is NOT inserted, then just display a message telling the user to insert one
        OLED.drawStr(nameStartX, y, "No disk!");
        OLED.drawStr(SMALL_DISK3_ICON_WIDTH + 4, y + 2 + (MENU_ITEM_HEIGHT * 1), "Hit SEL to load.");
    }
}

// Draws a single DCD/SmartPort drive's status on the screen at the specified y coordinate
// The format of each drive's status is:
/*
ICON 1 fileName.image 
ICON 32 MB Read  000503
*/
static void drawDriveDCDSP(uint32_t drive, uint32_t y, uint32_t currentTime) {
    char lineBuffer[63]; // A temp buffer for generating the lines of text that we draw in this pane
    DiskImageMetadata* metadata = diskMetadataPointers[drive]; // Get the metadata for this drive
    
    // First, draw the drive icon centered vertically on the left side of the screen
    // Draw it in normal video if the drive is not selected, and in inverse video if it is
    // Draw the appropriate icon depending on whether this is SmartPort floppy mode or DCD/SmartPort hard drive mode
    if (configSettings.emulMode == ModeSmartPortFD) {
        drawFloppyIcon(0, y + (((MENU_ITEM_HEIGHT * 2) - SP_FLOPPY_ICON_HEIGHT) / 2), (selectedDrive == drive));
    } else {
        drawSmallHDIcon(0, y + (((MENU_ITEM_HEIGHT * 2) - SMALL_HD_ICON_HEIGHT) / 2), (selectedDrive == drive));
    }

    // Then draw the drive number badge next to the icon on the first line of text in inverse video, just like we do for Twiggy
    // And once again, draw the 0x7F lock icon if the drive is write-protected
    snprintf(lineBuffer, sizeof(lineBuffer), "%d%s", (int)(drive + 1), (metadata->readOnly && metadata->diskInserted) ? "\x7F" : "");
    uint32_t badgeWidth = drawInvertedString(configSettings.emulMode == ModeSmartPortFD ? SP_FLOPPY_ICON_WIDTH + 2 : CYLINDER_ICON_WIDTH + 2, y, lineBuffer, false); // Draw the inverse badge and get its width
    uint32_t nameStartX = (configSettings.emulMode == ModeSmartPortFD ? SP_FLOPPY_ICON_WIDTH : CYLINDER_ICON_WIDTH) + badgeWidth + 4; // And then figure out where the filename should start based on that width

    // That stuff all gets done regardless of whether or not a disk is inserted, but the rest of the text changes depending on this
    if (metadata->diskInserted) {
        // First, we need to draw the filename of the disk image right next to the drive number
        drawClippedText(nameStartX, y, 128 - nameStartX, imageFilename[drive], scrollOffset[drive]);

        // And then we need to move down to the second line of text to draw a few other things
        // First make a string representing the size of the image in B, KB, MB, or GB depending on how big it is
        uint32_t partitionSize = metadata->partitionSize;
        char sizeString[20];
        if (partitionSize < 1024) {
            // If the image is less than 1K, display it in bytes
            snprintf(sizeString, sizeof(sizeString), "%dB", (int)partitionSize);
        } else if (partitionSize < 1024 * 1024) {
            // If the image is less than 1MB but at least 1K, display it in KB
            snprintf(sizeString, sizeof(sizeString), "%dKB", (int)(partitionSize / 1024));
        } else if (partitionSize < 1024 * 1024 * 1024) {
            // If it's less than 1GB but at least 1MB, display it in MB
            snprintf(sizeString, sizeof(sizeString), "%dMB", (int)(partitionSize / (1024 * 1024)));
        } else {
            // And if you're crazy and made an absolutely HUGE image, then show it in GB
            snprintf(sizeString, sizeof(sizeString), "%dGB", (int)(partitionSize / (1024 * 1024 * 1024)));
        }

        // Next we need to show the drive's status, which can be "Idle", "Read", "Write", just like with floppies
        // And then of course we also need to show which block we're currently accessing
        char statusString[20];
        // We want to hold the status string on the screen for a moment after a read/write has finished so the user can see it before returning to idle
        // statusTick will keep lastWriteIndicator[drive] true until STATUS_INDICATOR_DURATION has elapsed, so we just hold the string until that occurs
        // No need to make a separate timer specifically for SP/DCD; it's perfectly fine to reuse the write indicator timer from floppies even though we're doing reads AND writes here
        if (!lastWriteIndicator[drive]) {
            // If lastWriteIndicator is false (which we're repurposing to mean that the hold timeout has elapsed), then update the status to Idle
            snprintf(statusString, sizeof(statusString), "Idle  %06X", (int)prevDCDBlock[drive]);
        } else {
            // Otherwise, just hold the status string at whatever it currently is
            if (sdTaskInterface.command == READ_BLOCK && sdTaskInterface.readDrive == drive) {
                snprintf(statusString, sizeof(statusString), "Read  %06X", (int)sdTaskInterface.readTrack);
            } else if (sdTaskInterface.command == WRITE_BLOCK && sdTaskInterface.writeDrive == drive) {
                snprintf(statusString, sizeof(statusString), "Write %06X", (int)sdTaskInterface.writeTrack);
            } else {
                snprintf(statusString, sizeof(statusString), "Idle  %06X", (int)prevDCDBlock[drive]);
            }
        }

        // Now combine the sizeString and statusString into a single line and draw it on the second line of text
        // When combining the two together, always start statusString at lineBuffer[7] so that different-length sizeStrings don't move it around
        snprintf(lineBuffer, sizeof(lineBuffer), "%-7s%s", sizeString, statusString);
        OLED.drawStr(configSettings.emulMode == ModeSmartPortFD ? SP_FLOPPY_ICON_WIDTH + 2 : CYLINDER_ICON_WIDTH + 2, y + (MENU_ITEM_HEIGHT * 1), lineBuffer);
    } else {
        // If a disk is NOT inserted, then print the appropriate message
        // This can be one of two things
        if ((drive == ((chainLength > 3) ? 3 : chainLength)) || configSettings.emulMode == ModeSmartPortFD) {
            // If this is the next drive in the chain or we're in SmartPort floppy mode where you can insert a disk into any unit, then tell the user to hit SEL to insert a disk
            OLED.drawStr(nameStartX, y, "No disk!");
            snprintf(lineBuffer, sizeof(lineBuffer), "Hit SEL to load.");
            OLED.drawStr(configSettings.emulMode == ModeSmartPortFD ? SP_FLOPPY_ICON_WIDTH + 2 : CYLINDER_ICON_WIDTH + 2, y + (MENU_ITEM_HEIGHT * 1), lineBuffer);
        } else {
            // Otherwuse, just print the "No Disk" part so that the user understands we can't use this unit until others are used
            OLED.drawStr(nameStartX, y, "No disk!");
        }
    }
}

// This function loads any images specified in ESFloppy.cfg into the drives at boot time, assuming we're in a mode that supports this
// If we're not in a supported mode, or the paths are invalid/unspecified, then this function just does basically nothing
void loadBootTimeImages() {
    // If we're in DCD or SmartPort hard disk mode, then we need to look in diskAssignments to see if there are any drives that already have images assigned
    if (configSettings.emulMode == ModeDCD) {
        // Look through diskAssignments and fill any slots that have a dcdPathStatus of 0 (good) with the corresponding image
        // The moment we find a drive with a dcdPathStatus of anything other than 1, the chain has been broken, so stop looking and set chainLength to the last drive in the chain
        chainLength = 0; // Start by assuming that there are no drives in the chain
        for (uint32_t drive = 0; drive < 4; drive++) {
            if (diskAssignments.dcdPathStatus[drive] == 0) {
                // If the dcdPathStatus is 0, then this drive has a valid image assigned to it
                // So try and open that image
                OpenResult openResult = openImage(diskAssignments.dcdImagePaths[drive], &disk[drive], diskMetadataPointers[drive]);
                if (openResult == ResultSuccess) {
                    // If we successfully opened the image, then increment chainLength
                    chainLength++;
                    // And copy the image filename into driveFilenames so that the file picker can check for duplicates later
                    strcpy(driveFilenames[drive], diskAssignments.dcdImagePaths[drive]);
                } else {
                    // If not, then the chain has been broken, so we're done
                    break;
                }
            } else {
                // If the dcdPathStatus is anything other than 0, then the chain has been broken, so stop looking
                break;
            }
        }
        // Now that we have the chainLength, clear out any drives beyond the end of the chain in diskAssignments
        // This way, if the user assigns a new image to a drive that would then re-link these into the chain, there aren't any random images that "magically" appear the next time we reset
        for (uint32_t drive = chainLength; drive < 4; drive++) {
            diskAssignments.dcdImagePaths[drive][0] = '\0'; // Clear the image path
            diskAssignments.dcdPathStatus[drive] = 1; // And mark as invalid (not really necessary though)
        }
        // Write the new cleared-out diskAssignments back to the SD card
        writeConfigFile(&diskAssignments);

        // Also make sure selectedDrive defaults to the next drive off the end of the chain or the last drive in the chain if there are no more drives left
        selectedDrive = (chainLength > 3) ? 3 : chainLength;
    }

    if (configSettings.emulMode == ModeSmartPortHD) {
        // Do the exact same thing for SmartPort hard disk mode
        chainLength = 0;
        for (uint32_t drive = 0; drive < 4; drive++) {
            if (diskAssignments.spHdPathStatus[drive] == 0) {
                // If the path is valid, try to open the image
                OpenResult openResult = openImage(diskAssignments.spHdImagePaths[drive], &disk[drive], diskMetadataPointers[drive]);
                if (openResult == ResultSuccess) {
                    chainLength++;
                    strcpy(driveFilenames[drive], diskAssignments.spHdImagePaths[drive]);
                } else {
                    break;
                }
            } else {
                break;
            }
        }

        for (uint32_t drive = chainLength; drive < 4; drive++) {
            diskAssignments.spHdImagePaths[drive][0] = '\0';
            diskAssignments.spHdPathStatus[drive] = 1;
        }
        writeConfigFile(&diskAssignments);

        selectedDrive = (chainLength > 3) ? 3 : chainLength;
    }

    if (configSettings.emulMode == ModeSmartPortFD) {
        // In SmartPort floppy drive mode, all the drives are always available, so just set chainLength to 3
        chainLength = 3;
        // And then try to open any images that are specified in diskAssignments for each of the 4 drives
        // We don't need to worry about the chain being broken here since all drives are always available, so it's a lot easier here
        for (uint32_t drive = 0; drive < 4; drive++) {
            if (diskAssignments.spFdPathStatus[drive] == 0) {
                OpenResult openResult = openImage(diskAssignments.spFdImagePaths[drive], &disk[drive], diskMetadataPointers[drive]);
                if (openResult == ResultSuccess) {
                    strcpy(driveFilenames[drive], diskAssignments.spFdImagePaths[drive]);
                }
                // Don't do anything if the open fails; we already validated that the path was good when we read the config file, so it's probably a temporary SD card issue
            }
        }
    }

    // Now do the same drive-assignment stuff for Disk II and ///, which is also really easy since there are no chains to worry about
    if (configSettings.emulMode == ModeSingleDiskII || configSettings.emulMode == ModeDualDiskII) {
        for (uint32_t drive = 0; drive < (configSettings.emulMode == ModeSingleDiskII ? 1 : 2); drive++) {
            if (diskAssignments.disk2PathStatus[drive] == 0) {
                OpenResult openResult = openImage(diskAssignments.disk2ImagePaths[drive], &disk[drive], diskMetadataPointers[drive]);
                if (openResult == ResultSuccess) {
                    strcpy(driveFilenames[drive], diskAssignments.disk2ImagePaths[drive]);
                }
            }
        }
        // Also set selectedDrive to 0 so that the top drive is selected by default
        selectedDrive = 0;
    }

    if (configSettings.emulMode == ModeIntDisk3) {
        if (diskAssignments.disk3PathStatus[0] == 0) {
            OpenResult openResult = openImage(diskAssignments.disk3ImagePaths[0], &disk[0], diskMetadataPointers[0]);
            if (openResult == ResultSuccess) {
                strcpy(driveFilenames[0], diskAssignments.disk3ImagePaths[0]);
            }
        }
        // No neeed to zero selectedDrive here since there's only one drive in this mode
    }

    if (configSettings.emulMode == ModeExtDisk3) {
        for (uint32_t drive = 0; drive < 3; drive++) {
            // Index into diskAssignments with drive + 1 since the first drive in diskAssignments is the internal Disk ///
            if (diskAssignments.disk3PathStatus[drive + 1] == 0) {
                OpenResult openResult = openImage(diskAssignments.disk3ImagePaths[drive + 1], &disk[drive], diskMetadataPointers[drive]);
                if (openResult == ResultSuccess) {
                    strcpy(driveFilenames[drive], diskAssignments.disk3ImagePaths[drive + 1]);
                }
            }
        }
        // Set selectedDrive to 0 because selectedDrive is still zero-indexed even though diskAssignments starts at one here
        selectedDrive = 0;
    }
}

// This is the function that gets called when we first enter the status screen
void statusEnter() {
    // Re-read all of the info about the images/drives so that we can show the latest stuff on the screen
    uint32_t driveCount = getDriveCount();
    for (uint32_t slot = 0; slot < driveCount; slot++) {
        uint32_t drive = driveForScreenSlot(slot);
        diskInserted[drive] = diskMetadataPointers[drive]->diskInserted;
        refreshImageFilename(drive);
        lastTrack[drive] = getTrackParams(drive)->currentTrack;
        lastSide[drive] = getTrackParams(drive)->side;
        lastMotorState[drive] = getTrackParams(drive)->motorOn;
    }
    // Reset the SEL hold-detection state variables too so that we don't accidentally mis-detect a hold when entering this screen
    selHoldTime = 0;
    selPressed = false;
    selActedUpon = false;
    redrawWholeScreen(); // Mark the whole screen as dirty so that it gets fully redrawn next time the UI updates
}

// This is the function that gets called periodically while we're on the status screen
void statusTick(uint32_t currentTime) {
    uint32_t slots = getDriveCount(); // Start by figuring out how many drives we actually have

    // And then iterate through each of these slots
    for (uint32_t slot = 0; slot < slots; slot++) {
        // Figure out which drive goes into this slot on the screen
        // In most modes, drive 0 goes to slot 0 and drive 1 goes to slot 1 and so on
        // But in Sony mode, the single drive (drive 1) always goes into slot 0
        uint32_t drive = driveForScreenSlot(slot);
        // Also figure out where the top of this drive's block is on the screen so we can draw it in the right place
        uint32_t blockTop = 0;
        if (configSettings.emulMode == ModeTwiggy || configSettings.emulMode == ModeDualDiskII) {
            blockTop = slot * 33;
        } else if (configSettings.emulMode == ModeSonyMac || configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeSingleDiskII || configSettings.emulMode == ModeIntDisk3) {
            blockTop = 0;
        } else if (configSettings.emulMode == ModeDCD || configSettings.emulMode == ModeSmartPortFD || configSettings.emulMode == ModeSmartPortHD) {
            blockTop = slot * 16;
        } else if (configSettings.emulMode == ModeExtDisk3) {
            blockTop = (slot == 0) ? 0 : (slot == 1) ? 21 : 43;
        }

        // Now check to see if the diskInserted state has changed since the last time we were here
        if (diskMetadataPointers[drive]->diskInserted != diskInserted[drive]) {
            // If so, then update the diskInserted state
            diskInserted[drive] = diskMetadataPointers[drive]->diskInserted;
            refreshImageFilename(drive); // And get the new filename for the new image that's now inserted (or clear it if the disk was removed)
            redrawWholeScreen(); // A bunch of stuff in the status block changes when we swap disks, so mark the whole thing as dirty
        }

        // Use the diskInserted state of each drive to update the chainLength if we're in DCD or SmartPort HD mode
        if (configSettings.emulMode == ModeDCD || configSettings.emulMode == ModeSmartPortHD) {
            // Start by assuming that the chain is empty
            uint32_t newChainLength = 0;
            // Then iterate through each drive and see if it should be added to the chain
            // A drive should be added if it's inserted and all lower-numbered drives are too
            // The moment we find a drive that's not inserted, the chain has been broken, so stop looking
            for (uint32_t drive = 0; drive < 4; drive++) {
                if (diskMetadataPointers[drive]->diskInserted) {
                    newChainLength++;
                } else {
                    break;
                }
            }
            // And finally, update our old value to the new one
            chainLength = newChainLength;
        } 

        // Next do most of the other stuff that can change while the disk is still inserted, like track number, motor state, and so on
        bool isSony = (configSettings.emulMode == ModeSonyMac || configSettings.emulMode == ModeSonyLisa);
        TrackParams* trackParams = getTrackParams(drive); // Start by getting the trackParams for this drive
        if (trackParams->currentTrack != lastTrack[drive] || trackParams->motorOn != lastMotorState[drive] || trackParams->side != lastSide[drive] || ((prevDCDBlock[drive] != sdTaskInterface.readTrack) && (sdTaskInterface.readDrive == drive))) {
            // If any of the things that we use to synthesize the info on the screen have changed, then update our latched values to the current ones
            lastTrack[drive] = trackParams->currentTrack;
            lastSide[drive] = trackParams->side;
            lastMotorState[drive] = trackParams->motorOn;
            prevDCDBlock[drive] = sdTaskInterface.readTrack;
            // And mark the region of the screen that contains the stuff that just changed as dirty
            // It's a different region depending on the emulation mode given that they take up different amounts of space on the screen
            if (configSettings.emulMode == ModeTwiggy || configSettings.emulMode == ModeDualDiskII) {
                redrawRegion(blockTop + 4 + (MENU_ITEM_HEIGHT * 2), blockTop + 4 + (MENU_ITEM_HEIGHT * 3));
            } else if (configSettings.emulMode == ModeSonyMac || configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeSingleDiskII || configSettings.emulMode == ModeIntDisk3) {
                redrawRegion(blockTop + 3 + (MENU_ITEM_HEIGHT * (isSony ? 3 : 2)), blockTop + 6 + (MENU_ITEM_HEIGHT * 6));
            } else if (configSettings.emulMode == ModeDCD || configSettings.emulMode == ModeSmartPortFD || configSettings.emulMode == ModeSmartPortHD) {
                redrawRegion(blockTop + (MENU_ITEM_HEIGHT * 1), blockTop + (MENU_ITEM_HEIGHT * 2));
            } else if (configSettings.emulMode == ModeExtDisk3) {
                redrawRegion(blockTop + (MENU_ITEM_HEIGHT * 1), blockTop + (MENU_ITEM_HEIGHT * 2));
            }
        }

        // Now handle the case where the image file has been written to, which is indicated by the buffer being dirty
        if (bufferWasDirty[drive] && configSettings.emulMode != ModeDCD && configSettings.emulMode != ModeSmartPortFD && configSettings.emulMode != ModeSmartPortHD) {
            // If the buffer was dirty before the SD task executed its most recent command, then mark it as no longer dirty
            bufferWasDirty[drive] = false;
            // And then set the write indicator for this drive to be displayed for a short time so the user knows a write occurred
            // We only do the write indicator like this in the floppy modes; note that this whole if statement doesn't run in the block-based modes
            writeIndicatorStopTime[drive] = currentTime + WRITE_INDICATOR_DURATION;
        }
        // This right here is the equivalent of the above for the block-based drives
        // Here, instead of the write indicator timer only applying to writes, we apply it to both reads AND writes
        // So this way, the Read or Write text will stay on the screen for a moment even after the op completes; otherwise you'd never see it
        if (newCommand && (sdTaskInterface.readDrive == drive || sdTaskInterface.writeDrive == drive) && (configSettings.emulMode == ModeDCD || configSettings.emulMode == ModeSmartPortFD || configSettings.emulMode == ModeSmartPortHD)) {
            // If a new command just came in, and its source OR destination is this drive, then start the write indicator timer
            // And notice that we use STATUS_INDICATOR_DURATION here instead of WRITE_INDICATOR_DURATION
            writeIndicatorStopTime[drive] = currentTime + STATUS_INDICATOR_DURATION;
            // And clear the newCommand flag so we don't keep re-triggering this
            newCommand = false;
        }

        // Now determine when we need to redraw the write indicator 
        // First, figureout whether the write indicator should be on or off right now
        bool writeIndicatorOn = (currentTime < writeIndicatorStopTime[drive]);
        if (writeIndicatorOn != lastWriteIndicator[drive]) {
            // If the write indicator state has changed since the last time we were here, then update our latched value to the current one
            lastWriteIndicator[drive] = writeIndicatorOn;
            // And mark the region of the screen that contains the write indicator as dirty so it gets redrawn
            // The row differs between Twiggy and Sony
            if (configSettings.emulMode == ModeTwiggy || configSettings.emulMode == ModeDualDiskII) {
                redrawRegion(blockTop + 4 + (MENU_ITEM_HEIGHT * 2), blockTop + 4 + (MENU_ITEM_HEIGHT * 3));
            } else if (configSettings.emulMode == ModeSonyMac || configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeSingleDiskII || configSettings.emulMode == ModeIntDisk3) {
                redrawRegion(blockTop + 3 + (MENU_ITEM_HEIGHT * (isSony ? 3 : 2)), blockTop + 3 + (MENU_ITEM_HEIGHT * (isSony ? 4 : 3)));
            } else if (configSettings.emulMode == ModeExtDisk3) {
                redrawRegion(blockTop + (MENU_ITEM_HEIGHT * 1), blockTop + (MENU_ITEM_HEIGHT * 2));
            } else if (configSettings.emulMode == ModeDCD || configSettings.emulMode == ModeSmartPortFD || configSettings.emulMode == ModeSmartPortHD) {
                redrawRegion(blockTop + (MENU_ITEM_HEIGHT * 1), blockTop + (MENU_ITEM_HEIGHT * 2));
            }
        }

        // Finally, implement the scrolling of the filename if it's too long to fit on the screen
        if (diskInserted[drive]) {
            // Start by figuring out the x-coordinate where the filename starts
            // It's the start of the screen on Sony
            // But it's the icon plus the drive number on Twiggy, DCD, the multi-drive Disk II and /// modes, and SmartPort
            // Don't forget to also add the width of the lock icon if the drive is write-protected, since that's part of the drive number badge too
            uint32_t nameStartX = 0;
            if (configSettings.emulMode == ModeTwiggy || configSettings.emulMode == ModeDualDiskII) {
                nameStartX = 28 + OLED.getStrWidth("0") + (diskMetadataPointers[drive]->readOnly ? OLED.getStrWidth("\x7F") : 0) + 6;
            } else if (configSettings.emulMode == ModeDCD || configSettings.emulMode == ModeSmartPortFD || configSettings.emulMode == ModeSmartPortHD) {
                nameStartX = (configSettings.emulMode == ModeSmartPortFD ? SP_FLOPPY_ICON_WIDTH : CYLINDER_ICON_WIDTH) + OLED.getStrWidth("0") + (diskMetadataPointers[drive]->readOnly ? OLED.getStrWidth("\x7F") : 0) + 6;
            } else if (configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeSonyMac || configSettings.emulMode == ModeSingleDiskII || configSettings.emulMode == ModeIntDisk3) {
                nameStartX = 0;
            } else if (configSettings.emulMode == ModeExtDisk3) {
                nameStartX = SMALL_DISK3_ICON_WIDTH + 4 + OLED.getStrWidth("0") + (diskMetadataPointers[drive]->readOnly ? OLED.getStrWidth("\x7F") : 0) + 6;
            }
            // Now determine how wide a character is in our font
            uint32_t charWidth = OLED.getMaxCharWidth(); // The font is fixed-width, so this is the same for every character
            // Use that data to figure out how many characters can fit in the space alotted for the filename
            // The charWidth check probably isn't really necessary, but we don't want to accidentally divide by 0
            uint32_t charsThatFit = (charWidth > 0) ? ((128 - nameStartX) / charWidth) : 1;
            uint32_t nameLength = strlen(imageFilename[drive]); // And finally, get the actual length of the filename
            if (nameLength > charsThatFit) {
                // If the name is too long to fit in our space, then we've got a problem and need to scroll it
                // First, get the offset of the last character that DOES fit in the space we have
                uint32_t lastCharOffset = nameLength - charsThatFit;
                bool atEnd = (scrollOffset[drive] >= lastCharOffset); // And check if we're already at the end of the filename
                // Now figure out how long we should wait before we take the next scroll step
                // If we're at the beginning or end of the filename, then we want to pause for SCROLL_PAUSE ms
                // But if we're in the middle of scrolling it, then we want to step every SCROLL_STEP ms
                uint32_t interval = (scrollOffset[drive] == 0 || atEnd) ? SCROLL_PAUSE : SCROLL_STEP;
                if ((currentTime - scrollTime[drive]) >= interval) {
                    // If it's time to take a scroll step, then reset the scroll timer
                    scrollTime[drive] = currentTime;
                    // And increment the scroll offset, wrapping back to 0 if we reach the end of the filename
                    scrollOffset[drive] = atEnd ? 0 : (scrollOffset[drive] + 1);
                    // Now mark the region of the screen that contains the filename as dirty so it gets redrawn
                    redrawRegion(blockTop, blockTop + MENU_ITEM_HEIGHT);
                }
            }
        }
    }
}

// This is the function that handles button presses on the status screen
void statusButtonPress(bool buttonStates[3]) {
    // Handling button presses differs between our different modes
    if (configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeSonyMac || configSettings.emulMode == ModeSingleDiskII || configSettings.emulMode == ModeIntDisk3) {
        // If we're in Sony or single Disk II or /// mode, then the only button that does anything is the SEL button
        // If a disk is inserted, then holding SEL will force an eject of that disk
        // There's only one drive in these modes, so make sure it's selected for interaction
        // This is drive 0 in Disk II and // mode, and drive 1 in Sony mode
        selectedDrive = (configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeSonyMac) ? 1 : 0;

        if (buttonStates[1]) {
            // If the user presses SEL, then record the time that it went down and mark that SEL is now held down if there's a disk inserted
            if (diskMetadataPointers[selectedDrive]->diskInserted) {
                selHoldTime = millis();
                selPressed = true;
                selActedUpon = false; // And that we haven't taken any action on it yet
            } else {
                // If there's no disk inserted, then just bring up the file picker so the user can select a disk to insert
                pushScreen(&filePickerScreen);
            }
        } else if (selPressed && getButtonHeld(1)) {
            // If selHeld says that SEL is held down and the debounced button state agrees, then check to see how long it's been down for
            if (!selActedUpon && (millis() - selHoldTime >= LONG_PRESS_DURATION)) {
                // If it's been held down for long enough and we haven't acted upon it yet, then force an eject of the disk
                TrackParams* params = getTrackParams(selectedDrive);
                params->ejectRequested = EjectForce;
                // If we're in single Disk II or internal Disk /// mode, then we also need to clear out the disk path in diskAssignments and write it back to the SD card now that the disk is ejected
                if (configSettings.emulMode == ModeSingleDiskII) {
                    diskAssignments.disk2ImagePaths[0][0] = '\0';
                    writeConfigFile(&diskAssignments);
                } else if (configSettings.emulMode == ModeIntDisk3) {
                    diskAssignments.disk3ImagePaths[0][0] = '\0';
                    writeConfigFile(&diskAssignments);
                }
                selActedUpon = true; // Mark that we've acted upon this SEL press so we don't do it again
            }
        }
    } else if (configSettings.emulMode == ModeTwiggy || configSettings.emulMode == ModeDualDiskII || configSettings.emulMode == ModeExtDisk3 || configSettings.emulMode == ModeDCD || configSettings.emulMode == ModeSmartPortHD || configSettings.emulMode == ModeSmartPortFD) {
        // In Twiggy, dual Disk II, external Disk ///, DCD, SmartPort HD, SmartPort FD modes, the buttons all work in pretty much the same way
        // NEXT and PREV select which of the drives to interact with (with the caveat that DCD and SmartPort HD only allow interaction with the last drive in the chain plus one more)
        // Pressing SEL requests a Twiggy eject of the disk in the selected drive if there is one
        // Holding SEL force-ejects the disk in the selected drive on DCD, SmartPort, Disk II and ///, and Twiggy
        // If there is no disk in the selected drive, pressing SEL brings up the file picker
        if (buttonStates[0]) {
            // If the left button is pressed, then select the previous drive (if allowed)
            if (configSettings.emulMode == ModeDCD || configSettings.emulMode == ModeSmartPortHD) {
                // In DCD and SmartPort HD modes, we can only select the last drive in the chain, or the next empty slot after that
                uint32_t lastDrive = chainLength > 3 ? 3 : (chainLength > 0) ? chainLength - 1 : 0; // Figure out which drive is the last one in the chain
                // If the currently-selected drive is the last one in teh chain, then wrap back around to the next empty slot
                if (selectedDrive == lastDrive) {
                    selectedDrive = (lastDrive == 3) ? lastDrive : (chainLength == 0) ? lastDrive : (lastDrive + 1);
                } else {
                    // Otherwise, we're on the drive that's one off the end of the chain, so go down to the last drive in the chain
                    selectedDrive = lastDrive;
                }
            } else {
                // In Twiggy, Disk II and ///, and SmartPort FD modes, we can select any of the drives, so just decrement normally and wrap around if needed
                selectedDrive = (selectedDrive == 0) ? (getDriveCount() - 1) : (selectedDrive - 1);
            }
            redrawWholeScreen(); // The whole screen needs to be redrawn since the selected drive changed
        } else if (buttonStates[2]) {
            // If the right button is pressed, then select the next allowable drive, also wrapping around if needed
            if (configSettings.emulMode == ModeDCD || configSettings.emulMode == ModeSmartPortHD) {
                // Apply the same logic as above for DCD/SmartPort HD modes; we're allowed access to the last drive in the chain and one more
                uint32_t lastDrive = chainLength > 3 ? 3 : (chainLength > 0) ? chainLength - 1 : 0; // Figure out which drive is the last one in the chain
                // If the currently-selected drive is the last one in the chain, then move forward to the next empty slot (or wrap around to the last drive if there are no empty slots)
                if (selectedDrive == lastDrive) {
                    selectedDrive = (lastDrive == 3) ? lastDrive : (chainLength == 0) ? lastDrive : (lastDrive + 1);
                } else {
                    // Otherwise, we're on the drive that's one off the end of the chain, so wrap around to the last drive in the chain
                    selectedDrive = lastDrive;
                }
            } else {
                // In Twiggy, Disk II and ///, and SmartPort FD modes, allow selecting any of the drives
                selectedDrive = (selectedDrive + 1) % getDriveCount();
            }
            redrawWholeScreen(); // Force a full redraw here too
        }
        // The user can press SEL here too, in which case we should eject the disk if there's one in place
        // There are two types of ejects that can happen here: a normal eject if the user presses SEL once, or a force eject if they hold it for LONG_PRESS_DURATION ms
        // The normal eject only works on Twiggy, but the force eject works on all of the multi-drive modes
        if (buttonStates[1]) {
            // If the user presses SEL, then record the time that it went down and mark that SEL is now held down if there's a disk inserted
            if (diskMetadataPointers[selectedDrive]->diskInserted) {
                selHoldTime = millis();
                selPressed = true;
                selActedUpon = false; // And that we haven't taken any action on it yet
                // Also set the current drive as the target drive for the SEL press so that it doesn't change if the user presses PREV/NEXT while holding SEL
                selTargetDrive = selectedDrive;
            } else {
                // If there's no disk inserted, then just bring up the file picker so the user can select a disk to insert
                pushScreen(&filePickerScreen);
            }
        } else if (selPressed && getButtonHeld(1)) {
            // If selHeld says that SEL is held down and the debounced button state agrees, then check to see how long it's been down for
            if (!selActedUpon && (millis() - selHoldTime >= LONG_PRESS_DURATION)) {
                // If it's been held down for long enough and we haven't acted upon it yet, then force an eject of the disk in selTargetDrive
                if (configSettings.emulMode == ModeTwiggy || configSettings.emulMode == ModeDualDiskII || configSettings.emulMode == ModeExtDisk3) {
                    // In Twiggy, Disk II, and Disk /// mode, we actually have to communicate with the drive on the other core to tell it to eject
                    TrackParams* params = getTrackParams(selTargetDrive);
                    params->ejectRequested = EjectForce; // Set the ejectRequested flag to EjectForce to force an eject
                } else {
                    // In all other modes, we can just do the eject from right here
                    // Which is nothing more than a call to closeImage() on the disk in selTargetDrive
                    closeImage(&disk[selTargetDrive], diskMetadataPointers[selTargetDrive]);
                }
                // One other thing though: If it's one of the modes where disks persist across reboots, we need to clear the image filename from diskAssignments so that the removal persists too
                // Those modes are DCD, SmartPort HD and FD, Disk II and Disk ///
                // Note that we don't handle single Disk II or internal Disk /// here since they're handled above with the single-drive logic
                if (configSettings.emulMode == ModeDCD) {
                    // In DCD mode, we need to clear the dcdImagePaths entry for this drive by makign it an empty string
                    diskAssignments.dcdImagePaths[selTargetDrive][0] = '\0';
                    writeConfigFile(&diskAssignments); // And then write the config file out to the card
                } else if (configSettings.emulMode == ModeSmartPortHD) {
                    // In SmartPort HD mode, it's the same except we clear the spImagePaths entry instead
                    diskAssignments.spHdImagePaths[selTargetDrive][0] = '\0';
                    writeConfigFile(&diskAssignments);
                } else if (configSettings.emulMode == ModeSmartPortFD) {
                    // And so on for the other modes
                    diskAssignments.spFdImagePaths[selTargetDrive][0] = '\0';
                    writeConfigFile(&diskAssignments);
                } else if (configSettings.emulMode == ModeDualDiskII) {
                    diskAssignments.disk2ImagePaths[selTargetDrive][0] = '\0';
                    writeConfigFile(&diskAssignments);
                } else if (configSettings.emulMode == ModeExtDisk3) {
                    // Disk /// is a little different since there's one drive in internal mode and three drives in external mode
                    // So treat the internal drive as drive 0 and the external ones as drives 1, 2, and 3 so that we can remember both separately
                    diskAssignments.disk3ImagePaths[selTargetDrive + 1][0] = '\0';
                    writeConfigFile(&diskAssignments);
                }
                selActedUpon = true; // Mark that we've acted upon this SEL press so we don't do it again
            }
        } else if (selPressed) {
            // Otherwise, if selPressed says that it's held, but it's not actually held down anymore, then we need to perform the short-press action
            // But only if we haven't already done the long-press action, and only if we're in Twiggy mode
            selPressed = false;
            if (!selActedUpon && configSettings.emulMode == ModeTwiggy) {
                selActedUpon = true;
                // If the user just briefly pressed SEL, then do a normal eject instead of a force eject
                TrackParams* params = getTrackParams(selTargetDrive);
                params->ejectRequested = EjectNormal; // Set the ejectRequested flag to EjectNormal to request a normal eject
            }
        }
    }
}

// And this is the function that actually draws the status screen on the OLED
void statusDrawScreen() {
    OLED.clearBuffer(); // Start by clearing the framebuffer so we can draw a fresh new screen
    uint32_t currentTime = millis(); // Get the current time so we can pass it to the draw functions for the drives
    if (configSettings.emulMode == ModeTwiggy || configSettings.emulMode == ModeDualDiskII) {
        // If we're in Twiggy or dual Disk II mode, then we have two drives that each get a 32-pixel tall slot on the screen
        drawDriveCompact(0, 0, currentTime); // So draw the top one (drive 0, the upper Twiggy) first
        OLED.drawHLine(0, 31, 128); // Then a dividing line
        drawDriveCompact(1, 33, currentTime); // And then the bottom one (drive 1, the lower Twiggy) offset 32 pixels down from the top of the OLED
    } else if (configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeSonyMac || configSettings.emulMode == ModeSingleDiskII || configSettings.emulMode == ModeIntDisk3) {
        // If we're in Sony, single Disk II, or internal Disk /// mode, then the single drive gets the privilege of using the entire screen
        drawDriveExpanded((configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeSonyMac) ? 1 : 0, 0, currentTime);
    } else if (configSettings.emulMode == ModeExtDisk3) {
        // If we're in external Disk /// mode, then we need to draw three 1/3-height blocks for the three drives
        drawDriveThirdHeight(0, 0, currentTime);
        OLED.drawHLine(0, 19, 128);
        drawDriveThirdHeight(1, 21, currentTime);
        OLED.drawHLine(0, 41, 128);
        drawDriveThirdHeight(2, 43, currentTime);
    } else if (configSettings.emulMode == ModeDCD || configSettings.emulMode == ModeSmartPortFD || configSettings.emulMode == ModeSmartPortHD) {
        // If we're in DCD or one of the SmartPort modes, then we have four drives that each get a 16-pixel tall slot on the screen
        drawDriveDCDSP(0, 0, currentTime);
        //OLED.drawHLine(0, 15, 128);
        drawDriveDCDSP(1, 16, currentTime);
        //OLED.drawHLine(0, 31, 128);
        drawDriveDCDSP(2, 32, currentTime);
        //OLED.drawHLine(0, 47, 128);
        drawDriveDCDSP(3, 48, currentTime);
    }
}

bool displayDimmed = false; // Whether the display is currently dimmed or not

// This function gets called periodically to update the UI; it basically manages the screens and calls their appropriate functions
void uiUpdate() {
    // If the current screen is null, then we need to set it to the cat screen and call its enter function so that it can initialize itself
    // We used to just go straight to the welcome screen here, but I couldn't resist showing off my lovely LisaDraw cat drawing
    if (currentScreen == nullptr) {
        currentScreen = &catScreen;
        currentScreen->enter();
    }

    // Now get the current time
    uint32_t currentTime = millis();

    // And then get the current states of the buttons (accounting for auto-repeat) and store them in an array
    bool buttonStates[3] = {false, false, false};
    getButtonStates(buttonStates);

    // If any button is pressed, then record the time so we can determine when to dim the display
    // Also reset the lastInteractionTime if a drive motor comes on so that the display is bright when there's actual disk activity
    if (buttonStates[0] || buttonStates[1] || buttonStates[2] || getTrackParams(0)->motorOn || getTrackParams(1)->motorOn || !sdTaskInterface.finished) {
        lastInteractionTime = currentTime;
    }

    // Now figure out whether or not we should dim the display
    // If it's been a while since the last button press and the user has enabled dimming, then we need to dim it
    bool shouldDim = configSettings.dimDisplay && (currentTime - lastInteractionTime >= FADE_DELAY);
    if (shouldDim != displayDimmed) {
        // If the current dimmed state is different than the desired dimmed state, then we need to change it
        // So either dim to 1/8 of the full brightness value or restore to the full brightness value
        // We do it this way so that we only run setContrast once; it does a whole I2C transaction on each call which is really inefficient
        OLED.setContrast(shouldDim ? (configSettings.brightness / 8) : configSettings.brightness);
        displayDimmed = shouldDim; // And then update our record of the current dimmed state
    }

    // Call the button press function for the current screen
    currentScreen->buttonPress(buttonStates);
    // As well as the tick function
    currentScreen->tick(currentTime);

    // Only redraw the framebuffer if something actually changed; no point in wasting precious clock cycles if there's nothing to update
    // Keep in mind that this is only updating the framebuffer in RAM, not sending anything out over I2C, but still it's better not to waste time
    if (redrawScreen) {
        currentScreen->drawScreen();
        redrawScreen = false;
    }

    // And finally, actually send the framebuffer out to the OLED over I2C if there's anything to actually send
    // This function only sends one 8-line page per call, so it only blocks for about 3ms instead of more like 24ms
    // If we sent the whole frame at once, the SD card task wouldn't be able to respond to the Lisa fast enough and everything would break
    sendOneOLEDPage();
}
