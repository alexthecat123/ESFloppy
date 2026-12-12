#pragma once

// Header file for the ESFloppy OLED user interface code

#include <Arduino.h>
#include <SdFat.h>
#include <U8g2lib.h>
#include "types.h"
#include "ui.h"
#include "uiHelpers.h"
#include "uiState.h"

// All of the source code for ESFloppy's OLED-based UI

// Marks the whole screen as dirty and needing to be redrawn/sent to the OLED
void redrawWholeScreen();

// Marks the screen as needing to be redrawn, but only sends the region covering rows yStart through yEnd to the OLED
// This is much more efficient than redrawing the whole screen, and avoids blocking the SD task for the time of a full frame
void redrawRegion(uint32_t yStart, uint32_t yEnd);

// The error screen that can be pushed onto the screen stack to show an error message to the user
// Anything that wants to use it just fills in the errorMessageLines array with the text to show and then calls pushScreen
extern Screen errorScreen;

// This function pushes a new screen onto the screen stack and makes it the current screen
void pushScreen(Screen* newScreen);

// This function pops the current screen off the screen stack and makes the previous screen the current screen
void popScreen();

// This function gets called when we first enter the cat screen
void catEnter();

// This function gets called periodically while we're on the cat screen
void catTick(uint32_t currentTime);

// This function gets called when a button is pressed while we're on the cat screen
void catButtonPress(bool buttonStates[3]);

// This function gets called to draw my lovely LisaDraw cat drawing on the OLED
void catDrawScreen();

// This is the function that gets called when we first enter the welcome screen
void welcomeEnter();

// This is the function that gets called periodically while we're on the welcome screen
void welcomeTick(uint32_t currentTime);

// This is the function that handles button presses on the welcome screen
void welcomeButtonPress(bool buttonStates[3]);

// And this is the function that actually draws the welcome screen on the OLED
void welcomeDrawScreen();

// This function loads any images specified in ESFloppy.cfg into the drives at boot time, assuming we're in a mode that supports this
// If we're not in a supported mode, or the paths are invalid/unspecified, then this function just does basically nothing
void loadBootTimeImages();

// This is the function that gets called when we first enter the status screen
void statusEnter();

// This is the function that gets called periodically while we're on the status screen
void statusTick(uint32_t currentTime);

// This is the function that handles button presses on the status screen
void statusButtonPress(bool buttonStates[3]);

// And this is the function that actually draws the status screen on the OLED
void statusDrawScreen();

// This function gets called periodically to update the UI; it basically manages the screens and calls their appropriate functions
void uiUpdate();