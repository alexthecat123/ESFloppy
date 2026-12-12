#include <Arduino.h>
#include "config.h"
#include "fwVersion.h"
#include "types.h"
#include "ui.h"
#include "uiHelpers.h"
#include "uiState.h"

// The settings menu for the ESFloppy UI

extern ConfigSettings configSettings; // The global configuration settings struct that we use throughout the UI
ConfigSettings pendingSettings; // And a copy of it that we use to hold any pending changes that the user hasn't actually saved yet

// The rtcStaging struct that we use to stage config settings to RTC memory so that they can be written to NVS on the next boot
extern RTC_NOINIT_ATTR RTCStaging rtcStaging;

// Let's start by actually creating the menus that we want to show in the settings screen using the structs from uiState.h
// The top-level menu looks like this:
/*
ESFloppy Settings
Emulation Mode...
Contrast: 255
Screen Dim: On
Save and Reboot
Discard and Reboot
About...
*/
// The "Emulation Mode..." item opens a submenu that looks like this:
/*
Emulation Mode
Back...
Lisa 400K/800K
Mac 400K/800K
Twiggy
...
*/
// Contrast is a Menu_Numeric that lets you set the OLED contrast from 0 to 255 in increments of 1
// And screen dim is a Menu_Toggle that just lets you turn the dimming feature on or off

static void popMenu(); // Forward declaration of the popMenu function so that we can use it in the menu items below

// Forward declarations of the About and My Cat screen functions
static void aboutEnter();

static void aboutTick(uint32_t currentTime);

static void aboutButtonPress(bool buttonStates[3]);

static void aboutDrawScreen();

static void pussEnter();

static void pussTick(uint32_t currentTime);

static void pussButtonPress(bool buttonStates[3]);

static void pussDrawScreen();

// These two Screen structs are used for the About... and My Cat... menu items
Screen aboutScreen = {
    aboutEnter, // The function that gets called when we enter the about screen
    aboutTick, // The function that gets called periodically while we're on the about screen
    aboutButtonPress, // The function that gets called when a button is pressed while we're on the about screen
    aboutDrawScreen // The function that gets called to draw the about screen
};

Screen pussScreen = {
    pussEnter, // The function that gets called when we enter the puss screen
    pussTick, // The function that gets called periodically while we're on the puss screen
    pussButtonPress, // The function that gets called when a button is pressed while we're on the puss screen
    pussDrawScreen // The function that gets called to draw the puss screen
};

// Now onto the stuff that's actually useful
// Start by making all of the MenuItems for the emulation mode submenu
static const MenuItem emulationModeItems[] = {
    // Our first menu is a Menu_Action that just pops the current menu off the stack and returns to the previous one
    {"Back...", Menu_Action, nullptr, 0, 0, 0, 0, nullptr, nullptr, []() { popMenu(); }},
    // Each of these is a Menu_Enum that sets the emulMode setting to the appropriate value
    // Notice that we point these at pendingSettings.emulMode instead of configSettings.emulMode so we're not changing the actual live setting
    {"Twiggy", Menu_Enum, &pendingSettings.emulMode, 0, 0, 0, ModeTwiggy, nullptr, []() { popMenu(); }, nullptr},
    {"Lisa 400K/800K", Menu_Enum, &pendingSettings.emulMode, 0, 0, 0, ModeSonyLisa, nullptr, []() { popMenu(); }, nullptr},
    {"Mac 400K/800K", Menu_Enum, &pendingSettings.emulMode, 0, 0, 0, ModeSonyMac, nullptr, []() { popMenu(); }, nullptr},
    {"Hard Disk 20", Menu_Enum, &pendingSettings.emulMode, 0, 0, 0, ModeDCD, nullptr, []() { popMenu(); }, nullptr},
    {"Single Disk ][", Menu_Enum, &pendingSettings.emulMode, 0, 0, 0, ModeSingleDiskII, nullptr, []() { popMenu(); }, nullptr},
    {"Dual Disk ][", Menu_Enum, &pendingSettings.emulMode, 0, 0, 0, ModeDualDiskII, nullptr, []() { popMenu(); }, nullptr},
    {"Internal Disk ///", Menu_Enum, &pendingSettings.emulMode, 0, 0, 0, ModeIntDisk3, nullptr, []() { popMenu(); }, nullptr},
    {"External Disk ///", Menu_Enum, &pendingSettings.emulMode, 0, 0, 0, ModeExtDisk3, nullptr, []() { popMenu(); }, nullptr},
    {"SmartPort HD", Menu_Enum, &pendingSettings.emulMode, 0, 0, 0, ModeSmartPortHD, nullptr, []() { popMenu(); }, nullptr},
    {"UniDisk 3.5\"", Menu_Enum, &pendingSettings.emulMode, 0, 0, 0, ModeSmartPortFD, nullptr, []() { popMenu(); }, nullptr}
};

// Now make the submenu for emulation mode selection
static Menu emulationModeMenu = {
    "Emulation Mode", // The menu title
    emulationModeItems, // The array of items in the menu
    11 // The number of items in the menu
};

// Now do all of the MenuItems for the main menu
static const MenuItem mainMenuItems[] = {
    // The Menu_Submenu for selecting the emulation mode; all we need to fill in is the submenu pointer
    {"Emulation Mode", Menu_Submenu, nullptr, 0, 0, 0, 0, &emulationModeMenu, nullptr, nullptr},
    // The Menu_Numeric for contrast; fill in the value pointer, min/max values (8/255), and step amount (8)
    // And also make the onChange function set the OLED contrast to the new value whenever it changes
    // Once again, use pendingSettings instead of configSettings so that the change isn't live until the user saves it
    {"Contrast", Menu_Numeric, &pendingSettings.brightness, 8, 255, 8, 0, nullptr, []() { OLED.setContrast(pendingSettings.brightness); }, nullptr},
    // The Menu_Toggle for screen dimming; just fill in the value pointer
    {"Screen Dim", Menu_Toggle, &pendingSettings.dimDisplay, 0, 0, 0, 0, nullptr, nullptr, nullptr},
    // The Menu_Action for saving and rebooting; all we need is the function, which puts the settings into RTC memory, marks them as valid, and then reboots the ESP32
    // On the next boot, SDTask will see the magic number and write them to NVS before doing anything else
    // We write the pendingSettings not configSettings since pendingSettings is the one that actually changed
    {"Save and Reboot", Menu_Action, nullptr, 0, 0, 0, 0, nullptr, nullptr, []() { rtcStaging.settings = pendingSettings; rtcStaging.magicNumber = RTC_MAGIC_NUMBER; ESP.restart(); }},
    // A Menu_Action for exiting without saving; it just reboots without doing anything else
    {"Discard and Reboot", Menu_Action, nullptr, 0, 0, 0, 0, nullptr, nullptr, []() { ESP.restart(); }},
    // And finally an About... item that shows the firmware version
    {"About...", Menu_Action, nullptr, 0, 0, 0, 0, nullptr, nullptr, []() { pushScreen(&aboutScreen); }},
    // Let's add one more too
    {"My Cat...", Menu_Action, nullptr, 0, 0, 0, 0, nullptr, nullptr, []() { pushScreen(&pussScreen); }}
};

// And finally, the main menu itself
static const Menu mainMenu = {
    "ESFloppy Settings",
    mainMenuItems,
    7
};

static const Menu* currentMenu; // The currently-selected menu
static uint32_t currentItemIndex = 0; // The index of the currently-selected item in the current menu
static uint32_t frameStartIndex = 0; // The index of the first item that's visible on the screen in the current menu; used for scrolling
static bool editingItem = false; // Whether or not we're editing the setting that's configured by the selected item

// A nice and easy way to be able to move in and out of submenus is with a menu stack
// So let's make one
static const Menu* menuStack[8]; // 8 deep is plenty for our tiny settings menu; we really only need 2
static uint32_t itemIndexStack[8]; // We also need to keep track of which item was selected in each menu so we can return to it when we pop back up
static uint32_t frameStartIndexStack[8]; // And we also need to keep track of the frame start index for each menu so that we can return to it when we pop back up
static uint32_t menuStackPointer = 0; // The pointer to the current top of the menu stack

// Pops a menu off the stack and makes it the current menu
static void popMenu() {
    // If the stack pointer is 0, then abort
    if (menuStackPointer > 0) {
        // Otherwise, grab the top menu and item index off the stack and make them the current ones
        menuStackPointer--;
        currentMenu = menuStack[menuStackPointer];
        currentItemIndex = itemIndexStack[menuStackPointer];
        frameStartIndex = frameStartIndexStack[menuStackPointer];
    }
}

// This function gets called when we first enter the settings screen
void settingsEnter() {
    // Start by getting our state in order; the main menu is the current menu
    // We only want to initialize the state when we first enter the settings screen, not ever time we return here from a submenu
    static bool firstTime = true;
    if (firstTime) {
        currentMenu = &mainMenu;
        currentItemIndex = 0; // The first item in the menu is selected by default
        frameStartIndex = 0; // The first item in the menu is visible by default
        editingItem = false; // And we're not editing anything yet
        menuStackPointer = 0; // Reset the stack pointer just to be safe, although it should already be 0

        // Copy the current configSettings into pendingSettings so that we can make changes to it without affecting the live settings
        // It's VERY important that we only do this the first time, or else all changes will get lost if the user goes into the My Cat or About screens
        pendingSettings = configSettings;

        // We're done with the first-time initialization, so set the flag to false so we don't do it again
        firstTime = false;
    }

    // Now adjust the number of items that get drawn on the emulation mode submenu based on the state of LISAFPGA_SENSE
    // If it's low, then we're running on a LisaFPGA board and should only show the Twiggy and Lisa Sony options
    // If it's high, then we're on a standalone ESFloppy board and should show everything
    if (digitalRead(LISAFPGA_SENSE) == LOW) {
        emulationModeMenu.itemCount = 3;
    } else {
        emulationModeMenu.itemCount = 11;
    }

    // And finally, mark the whole screen as dirty so that it gets redrawn with the settings menu
    redrawWholeScreen();
}

// This function gets called periodically while we're on the settings screen
void settingsTick(uint32_t currentTime) {

}   

// This function gets called when a button is pressed while we're on the settings screen
void settingsButtonPress(bool buttonStates[3]) {
    // First, let's see if the SEL button is being pressed
    if (buttonStates[1]) {
        // If so, then there are two potential cases that we can be in
        if (editingItem) {
            // If we're currently editing a setting, then we need to stop editing it and return to the menu
            editingItem = false;
        } else {
            // Otherwise, we're not editing a setting, so we need to execute the action for the currently-selected item
            const MenuItem* selectedItem = &currentMenu->items[currentItemIndex];
            // Figure out what to do based on the type of the selected item
            // Once we're done with the action, we need to execute the item's onChange function if it exists
            switch (selectedItem->type) {
                case Menu_Submenu:
                    // If it's a submenu, then we need to push the current menu onto the stack and switch to the submenu
                    if (menuStackPointer < 8) { // Make sure we don't overflow the stack
                        menuStack[menuStackPointer] = currentMenu;
                        itemIndexStack[menuStackPointer] = currentItemIndex;
                        frameStartIndexStack[menuStackPointer] = frameStartIndex;
                        menuStackPointer++;
                        currentMenu = selectedItem->submenu;
                        if (currentMenu == &emulationModeMenu) {
                            // If we're entering the emulation mode submenu, then set currentItemIndex to the one that corresponds to the current emulMode setting
                            // This isn't technically necessary, but it's convenient for the user, so might as well do it
                            for (uint32_t i = 0; i < currentMenu->itemCount; i++) {
                                if ((currentMenu->items[i].type == Menu_Enum) && (currentMenu->items[i].enumValue == pendingSettings.emulMode)) {
                                    currentItemIndex = i;
                                    break;
                                }
                            }
                        } else {
                            currentItemIndex = 0; // Otherwise start with the first item selected
                        }
                        if (selectedItem->onChange) {
                            // And then call onChange if it exists
                            selectedItem->onChange();
                        }
                        frameStartIndex = 0; // The first item in the menu is visible by default
                    }
                    break;
                case Menu_Toggle:
                    // If it's a toggle, then we just need to flip the boolean value
                    *(bool*)selectedItem->value = !(*(bool*)selectedItem->value);
                    if (selectedItem->onChange) {
                        selectedItem->onChange();
                    }
                    break;
                case Menu_Numeric:
                    // If it's a numeric, then we need to start editing it
                    editingItem = true;
                    // Don't call onChange here; the value hasn't actually changed yet
                    break;
                case Menu_Enum:
                    // If it's an enum, then we need to set the value to this item's enumValue
                    *(uint32_t*)selectedItem->value = selectedItem->enumValue;
                    if (selectedItem->onChange) {
                        selectedItem->onChange();
                    }
                    break;
                case Menu_Action:
                    // And if it's an action, then we just need to call the action function, if it exists
                    if (selectedItem->action) {
                        selectedItem->action();
                    }
                    break;
            }            
        }
        // Now mark the screen as dirty and in need of a redraw
        redrawWholeScreen();
    }
    // Next up, let's see if the PREV (AKA the UP) button is being pressed
    if (buttonStates[0]) {
        // If so, then we once again need to do one of two different things
        if (editingItem) {
            // If we're currently editing a setting, then we need to decrement the value of the setting
            const MenuItem* selectedItem = &currentMenu->items[currentItemIndex];
            if (selectedItem->type == Menu_Numeric) {
                // If it's a numeric (the only thing that's editable), then we need to decrement the value by the step amount
                uint32_t* valuePtr = (uint32_t*)selectedItem->value;
                // Just make sure it doesn't go below the minimum value
                // This can also look like integer underflow, so check if the new value is greater than the max too
                if (((*valuePtr - selectedItem->stepAmount) > selectedItem->minValue) && !((*valuePtr - selectedItem->stepAmount) > selectedItem->maxValue)) {
                    *valuePtr -= selectedItem->stepAmount;
                } else {
                    *valuePtr = selectedItem->minValue;
                }
                // Call the item's onChange function if it exists
                if (selectedItem->onChange) {
                    selectedItem->onChange();
                }
            }
        } else {
            // Otherwise, we're not editing a setting, so we need to move the selection up in the menu
            if (currentItemIndex > 0) {
                currentItemIndex--;
            }
        }
        redrawWholeScreen();
    }
    // The final case is when the NEXT (AKA the DOWN) button is being pressed
    if (buttonStates[2]) {
        // This is basically the same as the PREV button case, but in reverse
        if (editingItem) {
            // Increment the numeric value of the currently-selected item if we're editing it
            const MenuItem* selectedItem = &currentMenu->items[currentItemIndex];
            if (selectedItem->type == Menu_Numeric) {
                uint32_t* valuePtr = (uint32_t*)selectedItem->value;
                if (((*valuePtr + selectedItem->stepAmount) < selectedItem->maxValue) && !((*valuePtr + selectedItem->stepAmount) < selectedItem->minValue)) {
                    *valuePtr += selectedItem->stepAmount;
                } else {
                    *valuePtr = selectedItem->maxValue;
                }
                // Call the item's onChange function if it exists
                if (selectedItem->onChange) {
                    selectedItem->onChange();
                }
            }
        } else {
            // Otherwise, move the selection down to the next menu item
            if (currentItemIndex + 1 < currentMenu->itemCount) {
                currentItemIndex++;
            }
        }
        redrawWholeScreen();
    }
    // One other thing here: if a button press just moved the selection to a different item that's off-screen, then we need to scroll
    // Technically we don't need to handle scrolling for the settings menu, but it'll be good practice for the file picker
    // So what we need to do is start drawing items starting at frameStartIndex and stop when we run out of space on the screen
    // But there's also the chance that the currently-selected item isn't visible on the screen, and we need to make sure it is
    // So if it's less than frameStartIndex or off the bottom of the screen, then adjust frameStartIndex so that it is visible
    // Start by doing the check for whether it's off the screen
    if (currentItemIndex < frameStartIndex) {
        // If it's above the top of the screen, then just set frameStartIndex to the current item index
        frameStartIndex = currentItemIndex;
    } else if (currentItemIndex >= (frameStartIndex + ((OLED.getDisplayHeight() - MENU_ITEM_HEIGHT) / MENU_ITEM_HEIGHT))) {
        // If it's below the bottom of the screen, then set frameStartIndex so that the current item is at the bottom of the screen
        frameStartIndex = currentItemIndex - ((OLED.getDisplayHeight() - MENU_ITEM_HEIGHT) / MENU_ITEM_HEIGHT) + 1;
    }
}

// This function formats the text for a menu item based on its type and value
void formatItemText(const MenuItem* item, char* buffer, uint32_t bufferSize) {
    switch (item->type) {
        case Menu_Submenu:
            // A submenu is just the label followed by "..."
            snprintf(buffer, bufferSize, "%s...", item->label);
            break;
        case Menu_Toggle:
            // A toggle is the label followed by ": On" or ": Off" depending on the boolean value
            snprintf(buffer, bufferSize, "%s: %s", item->label, (*(bool*)item->value) ? "On" : "Off");
            break;
        case Menu_Numeric:
            // A numeric is the label followed by ": " and the numeric value
            // The value is in brackets if it's being edited and just the plain value otherwise
            if (editingItem && item == &currentMenu->items[currentItemIndex]) {
                snprintf(buffer, bufferSize, "%s: <%d>", item->label, *(int*)item->value);
            } else {
                snprintf(buffer, bufferSize, "%s: %d", item->label, *(int*)item->value);
            }
            break;
        case Menu_Enum:
            // An enum is either nothing or an arrow, followed by the label depending on whether the enum value matches this item's enumValue
            snprintf(buffer, bufferSize, "%s%s", (*(int*)item->value == item->enumValue) ? "-> " : "", item->label);
            break;
        case Menu_Action:
            // An action is perhaps the most boring one; it's just the label
            snprintf(buffer, bufferSize, "%s", item->label);
            break;
    }
}

// This function gets called to draw the settings screen on the OLED
void settingsDrawScreen() {
    // Drawing a menu might sound complex, but it really isn't too bad
    // Start by clearing the framebuffer so we can draw a fresh new screen
    OLED.clearBuffer();
    // And then draw the title of the current menu at the top of the screen
    // Make sure to center it horizontally too
    OLED.drawStr(((128 - OLED.getStrWidth(currentMenu->title)) / 2), (0 * MENU_ITEM_HEIGHT), currentMenu->title);
    // To denote that it's the title, draw a horizontal line underneath it
    OLED.drawHLine(0, MENU_ITEM_HEIGHT, 128);
    // Now we need to draw each of the items in the menu
    char buffer[40]; // Use this temp buffer to build the text for each item
    // Iterate through the items starting at frameStartIndex and draw them until we run out of space on the screen or run out of items
    for (uint32_t i = frameStartIndex; i < currentMenu->itemCount; i++) {
        // For each item, we need to figure out where it goes on the screen
        uint32_t yPosition = (i - frameStartIndex + 1) * MENU_ITEM_HEIGHT;
        if (yPosition + MENU_ITEM_HEIGHT > OLED.getDisplayHeight()) {
            // If the item would go off the bottom of the screen, then we need to stop drawing items
            break;
        }
        // Now we need to get the text for the item; the format of the text varies depending on the item type, so call formatItemText to get it
        formatItemText(&currentMenu->items[i], buffer, sizeof(buffer));
        // Now draw the item in either normal or inverse video depending on whether it's the currently-selected item
        if (i == currentItemIndex) {
            // Make the inverse video box the full width of the display so that it looks like a proper selection highlight
            drawMenuRow(yPosition, buffer, 0, true);
        } else {
            drawMenuRow(yPosition, buffer, 0, false);
        }
    }
}

// This function gets called when we first enter the About screen
static void aboutEnter() {
    // The only thing we need to do here is force a redraw of the whole screen so that the About screen gets drawn
    redrawWholeScreen();
}

// This function gets called periodically while we're on the About screen
static void aboutTick(uint32_t currentTime) {
    // There's nothing to do here at all; this screen is completely static
}

// This function gets called when a button is pressed while we're on the About screen
static void aboutButtonPress(bool buttonStates[3]) {
    // Any SEL press while on this screen should just pop it off the stack and return to the previous screen
    if (buttonStates[1]) {
        popScreen();
    }
}

// This function is what actually draws the About screen on the OLED
static void aboutDrawScreen() {
    // For now, the only thing I can think of to put here is the firmware version
    char buffer[64];
    snprintf(buffer, sizeof(buffer), "FW Version: %s", FIRMWARE_VERSION);
    OLED.clearBuffer();
    // Draw a title and horizontal separator underneath it
    OLED.drawStr(((128 - OLED.getStrWidth("About ESFloppy")) / 2), 0, "About ESFloppy");
    OLED.drawHLine(0, MENU_ITEM_HEIGHT, OLED.getDisplayWidth());
    // Then draw the version string below that
    OLED.drawStr(((128 - OLED.getStrWidth(buffer)) / 2), MENU_ITEM_HEIGHT * 2, buffer);
    // Next, draw my name and a link to my GitHub
    OLED.drawStr(((128 - OLED.getStrWidth("Alex Anderson-McLeod")) / 2), MENU_ITEM_HEIGHT * 4, "Alex Anderson-McLeod");
    OLED.drawStr(((128 - OLED.getStrWidth("GitHub: alexthecat123")) / 2), MENU_ITEM_HEIGHT * 5, "GitHub: alexthecat123");
    // And finally, draw a "press SEL to continue" prompt at the bottom of the screen
    OLED.drawStr(((128 - OLED.getStrWidth("Press SEL...")) / 2), MENU_ITEM_HEIGHT * 7, "Press SEL...");
}

static uint32_t currentPussPicture = 0; // The index of the current picture of Puss that we're showing in the My Cat screen

// This function gets called when we first enter the My Cat screen
static void pussEnter() {
    // This is just like aboutEnter, except that we also need to reset the currentPussPicture index to 0 so we start with the first picture
    redrawWholeScreen();
    currentPussPicture = 0;
}

// This function gets called periodically while we're on the My Cat screen
static void pussTick(uint32_t currentTime) {
    // As with the About screen, nothing to do here
}

// This function gets called when a button is pressed while we're on the My Cat screen
static void pussButtonPress(bool buttonStates[3]) {
    if (buttonStates[1]) {
        // If SEL is pressed, then move to the next Puss picture
        currentPussPicture++;
        // If we've run out of pictures, then pop the screen off the stack and return to the previous screen
        if (currentPussPicture >= 8) {
            popScreen();
        } else {
            // Otherwise, redraw the screen with the new picture
            redrawWholeScreen();
        }
    }
}

// This function is what actually draws the My Cat screen on the OLED
static void pussDrawScreen() {
    // Just display the picture that corresponds to the currentPussPicture index
    // Index 0 is a special case that shows the "Press any button to see my cat!" prompt
    if (currentPussPicture == 0) {
        OLED.clearBuffer();
        // Tell the user what they're about to get into
        OLED.drawStr(((128 - OLED.getStrWidth("Press SEL to")) / 2), MENU_ITEM_HEIGHT * 2, "Press SEL to");
        OLED.drawStr(((128 - OLED.getStrWidth("see my cat!")) / 2), MENU_ITEM_HEIGHT * 3, "see my cat!");
        OLED.drawStr(((128 - OLED.getStrWidth("His name is Puss.")) / 2), MENU_ITEM_HEIGHT * 5, "His name is Puss.");
    } else {
        // Otherwise, draw the actual picture
        drawPussPicture(currentPussPicture - 1);
    }
}