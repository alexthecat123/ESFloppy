#pragma once

// Header file for all of our UI helper functions

#include <Arduino.h>
#include <U8g2lib.h>

// This is the OLED object for our display; it's actually defined in SDTask, but we need to reference it here so that we can use it in all our UI stuff
extern U8G2_SH1106_128X64_NONAME_F_HW_I2C OLED;

// These are the heights and widths of the various icons that we draw on the OLED
#define SONY_ICON_WIDTH 22
#define SONY_ICON_HEIGHT 24
#define BIG_35_FLOPPY_ICON_WIDTH 37
#define BIG_35_FLOPPY_ICON_HEIGHT 37
#define TWIGGY_ICON_WIDTH 24
#define TWIGGY_ICON_HEIGHT 24
#define CYLINDER_ICON_WIDTH 13
#define CYLINDER_ICON_HEIGHT 13
#define SMALL_HD_ICON_WIDTH 13
#define SMALL_HD_ICON_HEIGHT 11
#define SP_FLOPPY_ICON_WIDTH 13
#define SP_FLOPPY_ICON_HEIGHT 13
#define LISA1_ICON_WIDTH 40
#define LISA1_ICON_HEIGHT 24
#define LISA2_ICON_WIDTH 40
#define LISA2_ICON_HEIGHT 24
#define HAPPYMAC_ICON_WIDTH 25
#define HAPPYMAC_ICON_HEIGHT 32
#define HD20_ICON_WIDTH 40
#define HD20_ICON_HEIGHT 20
#define SMARTPORT_HD_ICON_WIDTH 57
#define SMARTPORT_HD_ICON_HEIGHT 25
#define SMARTPORT_FD_ICON_WIDTH 45
#define SMARTPORT_FD_ICON_HEIGHT 26
#define DISK2_SINGLE_WELCOME_ICON_WIDTH 43
#define DISK2_SINGLE_WELCOME_ICON_HEIGHT 29
#define DISK2_DUAL_WELCOME_ICON_WIDTH 93
#define DISK2_DUAL_WELCOME_ICON_HEIGHT 25
#define DISK3_INT_WELCOME_ICON_WIDTH 57
#define DISK3_INT_WELCOME_ICON_HEIGHT 32
#define DISK3_EXT_WELCOME_ICON_WIDTH 118
#define DISK3_EXT_WELCOME_ICON_HEIGHT 21
#define DISK3_ALT_WELCOME_ICON_WIDTH 43
#define DISK3_ALT_WELCOME_ICON_HEIGHT 30
#define MED_DISK2_D1_ICON_WIDTH 25
#define MED_DISK2_D1_ICON_HEIGHT 16
#define MED_DISK2_D2_ICON_WIDTH 25
#define MED_DISK2_D2_ICON_HEIGHT 16
#define SMALL_DISK3_ICON_WIDTH 19
#define SMALL_DISK3_ICON_HEIGHT 11
#define SD_ERROR_ICON_WIDTH 25
#define SD_ERROR_ICON_HEIGHT 34
#define ERROR_ICON_WIDTH 29
#define ERROR_ICON_HEIGHT 29
#define FW_ERROR_ICON_WIDTH 33
#define FW_ERROR_ICON_HEIGHT 25
#define FW_UPDATE_ICON_WIDTH 33
#define FW_UPDATE_ICON_HEIGHT 25
#define FW_SUCCESS_ICON_WIDTH 33
#define FW_SUCCESS_ICON_HEIGHT 25
// These are more icons, but they're a lot smaller because they have to fit within the menu rows
#define FOLDER_ICON_WIDTH 8
#define FOLDER_ICON_HEIGHT 6
#define UP_ONE_LEVEL_ICON_WIDTH 7
#define UP_ONE_LEVEL_ICON_HEIGHT 7

// Reads the current state of the buttons and returns them in the buttonStates array
// This also accounts for auto-repeat so that if a button is held down, it will repeatedly return true for that button after a certain period
void getButtonStates(bool buttonStates[3]);

// Returns the current state of the button given by button, but just its debounced level, not edges
bool getButtonHeld(uint32_t button);

// This function draws the Sony floppy icon on the OLED at the specified x/y coordinates and optionally in inverse video
void drawSonyIcon(uint32_t x, uint32_t y, bool inverseVideo);

// And this one draws the Twiggy icon at the specified coordinates and optionally in inverse video
void drawTwiggyIcon(uint32_t x, uint32_t y, bool inverseVideo);

// This draws a small "cylinder" hard disk icon, for use on the status screen next to DCD/SmartPort hard drives
void drawCylinderIcon(uint32_t x, uint32_t y, bool inverseVideo);

// And this draws a small diskette icon for the SmartPort floppy status screen
void drawFloppyIcon(uint32_t x, uint32_t y, bool inverseVideo);

// This draws the big version of the 3.5" diskette icon
void drawBigFloppyIcon(uint32_t x, uint32_t y);

// Another one to draw a Lisa 1 icon, the same one that the Lisa itself uses as the Preferences icon
void drawLisa1Icon(uint32_t x, uint32_t y);

// As well as a Lisa 2 icon, also the Lisa Preferences one
void drawLisa2Icon(uint32_t x, uint32_t y);

// A Happy Mac icon
void drawHappyMacIcon(uint32_t x, uint32_t y);

// A Hard Disk 20 icon
void drawHD20Icon(uint32_t x, uint32_t y);

// A small Hard Disk icon for the DCD and SmartPort HD status screens
void drawSmallHDIcon(uint32_t x, uint32_t y, bool inverseVideo);

// A SmartPort hard disk icon
void drawSmartPortHDIcon(uint32_t x, uint32_t y);

// A UniDisk 3.5" icon
void drawSmartPortFDIcon(uint32_t x, uint32_t y);

// A single Disk II welcome icon
void drawDisk2SingleWelcomeIcon(uint32_t x, uint32_t y);

// A dual Disk II welcome icon
void drawDisk2DualWelcomeIcon(uint32_t x, uint32_t y);

// An internal Disk /// welcome icon
void drawDisk3IntWelcomeIcon(uint32_t x, uint32_t y);

// An external Disk /// welcome icon
void drawDisk3ExtWelcomeIcon(uint32_t x, uint32_t y);

// Draws an alternate version of the Disk /// welcome icon; a single external drive
void drawDisk3WelcomeIcon(uint32_t x, uint32_t y);

// A medium-sized Disk II drive 1 icon
void drawMedDisk2D1Icon(uint32_t x, uint32_t y, bool inverseVideo);

// A medium-sized Disk II drive 2 icon
void drawMedDisk2D2Icon(uint32_t x, uint32_t y, bool inverseVideo);

// A small Disk /// icon for triple-drive Disk /// emulation
void drawSmallDisk3Icon(uint32_t x, uint32_t y, bool inverseVideo);

// Here's another that draws an SD card error icon
void drawSDErrorIcon(uint32_t x, uint32_t y);

// And this one draws the big circled X used on the general error screen
void drawErrorIcon(uint32_t x, uint32_t y);

// This one draws the folder icon for directories in the file picker
// The y coordinate represents the top of the menu row, not the top of the icon
void drawFolderIcon(uint32_t x, uint32_t y);

// Here's the up arrow icon for the ".." menu entry, once again with the y coordinate being the top of the menu row
void drawUpOneLevelIcon(uint32_t x, uint32_t y);

// Draws an icon reprsenting a failed firmware update
void drawFwUpdateErrorIcon(uint32_t x, uint32_t y);

// Draws an icon representing a firmware update in progress
void drawFwUpdateProgressIcon(uint32_t x, uint32_t y);

// Draws an icon representing a successful firmware update
void drawFwUpdateSuccessIcon(uint32_t x, uint32_t y);

// Draws full-screen pictures of my cat, Puss
void drawPussPicture(uint32_t pictureIndex);

// This function is really simple; it just marks every single page as dirty to force the entire display to be resent
void markAllPagesDirty();

// This function marks just the pages from rows yStart through yEnd (inclusive) as dirty
// Each page only takes about 3ms to draw versus about 24ms for the whole display, so this saves an absurd amount of time if you're just redrawing a page or two
void markRegionDirty(uint32_t yStart, uint32_t yEnd);

// Sends a page of data to the OLED over I2C if there are any pages marked as dirty; returns true if it actually sent something and false if not
// Note that this only sends one page per call even if multiple are dirty so that it doesn't block the SD card task for more than about 3ms per call
bool sendOneOLEDPage();

// Draws a text string at (x, y) clipped to a window of windowWidth pixels
// The draw will start charOffset characters into the string, allowing for easy horizontal scrolling effects
// Returns the full (unclipped) width of the string so the caller can tell whether it needs to scroll to fit it within the window
uint32_t drawClippedText(uint32_t x, uint32_t y, uint32_t windowWidth, const char* text, uint32_t charOffset);

// Draws a string in inverse video at (x, y) and returns the total width of the box
// If fullWidth is true, then the box will be the full width of the display, regardless of the string width
uint32_t drawInvertedString(uint32_t x, uint32_t y, const char* text, bool fullWidth);

// Draws a menu row at the specified y coordinate, in inverse video if it's selected
// Just like drawClippedText, this also supports a charOffset for horizontal scrolling of the text and returns the full string width
// reservedWidth is how many pixels to keep clear at the right-hand end of the row for an icon; the inverse video box is still full width either way
uint32_t drawMenuRow(uint32_t y, const char* text, uint32_t charOffset, bool selected, uint32_t reservedWidth = 0);

// Displays a firmware update error message on the OLED, complete with a nice little icon and a "Press SEL to continue" message
void drawFwUpdateError(const char* errorMesage);

// Displays a firmware update progress message on the OLED, along with the old and new version numbers
void drawFwUpdateProgress(uint32_t bytesDone, uint32_t bytesTotal, const char* newVersion);

// Displays a firmware update success message on the OLED
void drawFwUpdateSuccess(const char* newVersion);