#include <Arduino.h>
#include <SdFat.h>
#include "configFileSD.h"
#include "types.h"

// This source file contains all of the necessary code for reading and writing the config file on the SD card

// This file contains the disk image assignments for DCD and SmartPort modes, and may contain default floppy images for other modes in the future
// The file is a simple text file called ESFloppy.cfg in the following format:
/*
ESFloppy Config                                      - Must be on the first line of the file, otherwise the file is ignored
// This is a comment                                 - Any line starting with // is ignored as a comment
dcd1=path/to/disk/to/load/into/dcd/drive/1.image
dcd2=...
dcd3=...
dcd4=...
sp1=path/to/disk/to/load/into/smartport/drive/1.image
sp2=...
sp3=...
sp4=...
*/
// Any of the disk assignment lines can be omitted, in which case the corresponding drive will just be empty
// And these lines can be in any order (except for the first line which must be at the top)

extern ConfigSettings configSettings; // The struct that holds all of the system settings that are saved to NVS and loaded on boot

// Creates a new empty config file on the SD card with the default header and comment lines
void createEmptyConfig() {
    // First open the new file
    FatFile rootDir;
    rootDir.open("/");
    File32 configFile;
    configFile.open(&rootDir, "ESFloppy.cfg", O_CREAT | O_TRUNC | O_RDWR);
    // Write the header line to it so that we know it's a valid file in the future
    configFile.println("ESFloppy Config");
    // Also put some comment lines telling the user how to use the file
    configFile.println("// This is the config file for ESFloppy. You'll probably never edit it manually, but here's how it works.");
    configFile.println("// The first line must be \"ESFloppy Config\" or the file will be thrown away and a new one will be written.");
    configFile.println("// Lines starting with \"//\" are comments and are ignored.");
    configFile.println("// All the other lines in the file are disk image assignments for several different types of drives that ESFloppy can emulate.");
    configFile.println("// This allows ESFloppy to remember which disk images to load into the drives when it starts up.");
    configFile.println("// The supported drive types are DCD (Hard Disk 20), SmartPort HD, SmartPort FD, Disk ][, and Disk ///.");
    configFile.println("// DCD drives are specified by \"dcd\", SmartPort hard drives are \"sphd\", SmartPort floppy drives are \"spfd\", Disk ][ drives are \"dtwo\", and Disk /// drives are \"dthree\".");
    configFile.println("// To insert an image into a drive, add a line in the format \"dcdN=path/to/disk/image\" or \"dtwoN=path/to/disk/image\", where N is the drive number.");
    configFile.println("// Any of the disk assignment lines can be omitted, in which case the corresponding drive will just be empty.");
    configFile.println("// And these lines can be in any order after the header.");
    configFile.println("// An example config line that loads the file \"meow/myDisk.image\" into SmartPort FD drive 1 would be:");
    configFile.println("// spfd1=meow/myDisk.image");
    configFile.close(); // And then close it
}

// Validates that the specified image path is a valid disk image file and returns a status code for pathStatus accordingly
// 0 means all is well, 1 means the path isn't set, 2 means it's set but the file doesn't exist, 3 means the file exists but is a duplicate of another image already loaded, and 4 means the file exists but is not contiguous
// The 4 code (not contiguous) is no longer used since we now support fragmented files
void validateImagePath(char imagePaths[4][1024], uint32_t pathStatuses[4], uint32_t pathToValidate) {
    // Start by assuming that the path is actually valid and set the status to 0
    pathStatuses[pathToValidate] = 0;
    // If the path is empty, then mark it as not set
    if (imagePaths[pathToValidate][0] == '\0') {
        pathStatuses[pathToValidate] = 1;
    } else {
        // If the path isn't empty, then check to see if the file actually exists on the SD card
        FatFile rootDir;
        rootDir.open("/");
        File32 testFile;
        // Begin by normalizing the path to make sure that it always has one leading slash and no trailing slash
        if (imagePaths[pathToValidate][0] != '/') {
            // If the first character isn't a slash, then add one to the front of the path
            char normalizedPath[1024];
            snprintf(normalizedPath, sizeof(normalizedPath), "/%s", imagePaths[pathToValidate]);
            strcpy(imagePaths[pathToValidate], normalizedPath);
        }
        // Then remove any trailing slash from the path
        if (imagePaths[pathToValidate][strlen(imagePaths[pathToValidate]) - 1] == '/') {
            imagePaths[pathToValidate][strlen(imagePaths[pathToValidate]) - 1] = '\0';
        }
        // Now check to see if the file exists and is not a directory
        if (!testFile.open(&rootDir, imagePaths[pathToValidate], O_RDONLY) || testFile.isDirectory()) {
            // If we can't open the file or it's a directory, then mark it as not found
            pathStatuses[pathToValidate] = 2;
        } else {
            // And finally, check to see if it's a duplicate of another image already loaded; if so mark it as such
            // We can do this by simply comparing the path to the paths of the other drive slots
            // This works a bit differently between the Disk /// modes and all of the other modes; start with Disk ///
            if (configSettings.emulMode == ModeIntDisk3) {
                // There's no need to check for duplicates in internal Disk /// mode since there's only one drive
            } else if (configSettings.emulMode == ModeExtDisk3) {
                // But in external Disk /// mode, we only check the other external drives for duplicates, NOT the internal drive at index 0
                for (uint32_t i = 1; i < 4; i++) {
                    if (strcasecmp(imagePaths[pathToValidate], imagePaths[i]) == 0 && i != pathToValidate) {
                        pathStatuses[pathToValidate] = 3;
                        break;
                    }
                }
            } else {
                // For all other modes, just check all four slots for duplicates
                for (uint32_t i = 0; i < 4; i++) {
                    if (strcasecmp(imagePaths[pathToValidate], imagePaths[i]) == 0 && i != pathToValidate) {
                        pathStatuses[pathToValidate] = 3;
                        break;
                    }
                }
            }
            testFile.close(); // We're finally done with testFile, so close it now
        }
    }
}

// Opens the config file on the SD card and returns a struct containing the parsed config settings
// If the file doesn't exist or is invalid, then a new file is created and default empty settings are returned
void readConfigFile(DiskConfig* config) {
    // First, initialize all of the config paths to empty strings and the statuses to 1 (path not set)
    for (uint32_t i = 0; i < 4; i++) {
        config->dcdImagePaths[i][0] = '\0';
        config->spHdImagePaths[i][0] = '\0';
        config->spFdImagePaths[i][0] = '\0';
        config->disk2ImagePaths[i][0] = '\0';
        config->disk3ImagePaths[i][0] = '\0';
        config->dcdPathStatus[i] = 1;
        config->spHdPathStatus[i] = 1;
        config->spFdPathStatus[i] = 1;
        config->disk2PathStatus[i] = 1;
        config->disk3PathStatus[i] = 1;
    }
    // Now try to open the config file on the SD card; start by seeing if we can even open the root directory
    FatFile rootDir;
    if (!rootDir.open("/")) {
        // If we can't open the root directory, then just return the default empty config
        return;
    }
    // If that succeeds, then try to open the config file itself
    File32 configFile;
    if (!configFile.open(&rootDir, "ESFloppy.cfg", O_RDONLY)) {
        // If we can't open it, then create a new config file
        createEmptyConfig();
        rootDir.close();
        return;
    } else {
        // If we opened it successfully, then read the first line and make sure that it's the header line
        char headerLine[256];
        if (configFile.fgets(headerLine, sizeof(headerLine)) <= 0) {
            // If there wasn't a first line to read at all, then create a new config file and return the default empty config
            configFile.close();
            createEmptyConfig();
            rootDir.close();
            return;
        }
        // The fgets function includes the newline character in the string, so strip that off if it's there
        uint32_t lineLength = strlen(headerLine);
        if (lineLength > 0 && headerLine[lineLength - 1] == '\n') {
            headerLine[lineLength - 1] = '\0';
        }
        if (strcmp(headerLine, "ESFloppy Config") != 0) {
            // If not, then create a new default config file again and return the empty config
            configFile.close();
            createEmptyConfig();
            rootDir.close();
            return;
        } else {
            // If everything looks good though, then read the rest of the lines in the file and parse them into the config struct
            while (true) {
                char lineBuffer[1030];
                if (configFile.fgets(lineBuffer, sizeof(lineBuffer)) <= 0) {
                    break; // If we can't read any more lines, then we're done
                }
                // Strip the newline off again
                lineLength = strlen(lineBuffer);
                if (lineLength > 0 && lineBuffer[lineLength - 1] == '\n') {
                    lineBuffer[lineLength - 1] = '\0';
                }
                // If the line starts with "//", then it's a comment and we can ignore it
                if (strncmp(lineBuffer, "//", 2) == 0) {
                    continue;
                }
                // Otherwise, we need to parse the line and see if it's a valid disk assignment
                // Remember that the line should be in the format "dcdN=path/to/disk/image" or "spfdN=path/to/disk/image" and so on
                if (strncmp(lineBuffer, "dcd", 3) == 0 && lineBuffer[3] >= '1' && lineBuffer[3] <= '4' && lineBuffer[4] == '=') {
                    // If it's a DCD assignment, then copy the path into the appropriate slot in the config struct
                    strncpy(config->dcdImagePaths[lineBuffer[3] - '1'], lineBuffer + 5, sizeof(config->dcdImagePaths[0]) - 1);
                    // Add a null terminator at the end just in case the path was too long and got truncated
                    config->dcdImagePaths[lineBuffer[3] - '1'][sizeof(config->dcdImagePaths[0]) - 1] = '\0';
                    // Now do a few checks to see if the path is actually valid; this will set the path status accordingly
                    // Only do the checks if the line type matches the current emulation mode; no need to waste time checking unnecessary paths
                    if (configSettings.emulMode == ModeDCD) {
                        validateImagePath(config->dcdImagePaths, config->dcdPathStatus, lineBuffer[3] - '1');
                    }
                } else if (strncmp(lineBuffer, "sphd", 4) == 0 && lineBuffer[4] >= '1' && lineBuffer[4] <= '4' && lineBuffer[5] == '=') {
                    // And do the same for SmartPort hard drives too
                    strncpy(config->spHdImagePaths[lineBuffer[4] - '1'], lineBuffer + 6, sizeof(config->spHdImagePaths[0]) - 1);
                    config->spHdImagePaths[lineBuffer[4] - '1'][sizeof(config->spHdImagePaths[0]) - 1] = '\0';
                    if (configSettings.emulMode == ModeSmartPortHD) {
                        validateImagePath(config->spHdImagePaths, config->spHdPathStatus, lineBuffer[4] - '1');
                    }
                } else if (strncmp(lineBuffer, "spfd", 4) == 0 && lineBuffer[4] >= '1' && lineBuffer[4] <= '4' && lineBuffer[5] == '=') {
                    // Now SmartPort floppy drives
                    strncpy(config->spFdImagePaths[lineBuffer[4] - '1'], lineBuffer + 6, sizeof(config->spFdImagePaths[0]) - 1);
                    config->spFdImagePaths[lineBuffer[4] - '1'][sizeof(config->spFdImagePaths[0]) - 1] = '\0';
                    if (configSettings.emulMode == ModeSmartPortFD) {
                        validateImagePath(config->spFdImagePaths, config->spFdPathStatus, lineBuffer[4] - '1');
                    }
                } else if (strncmp(lineBuffer, "dtwo", 4) == 0 && lineBuffer[4] >= '1' && lineBuffer[4] <= '2' && lineBuffer[5] == '=') {
                    // Disk ][ drives
                    strncpy(config->disk2ImagePaths[lineBuffer[4] - '1'], lineBuffer + 6, sizeof(config->disk2ImagePaths[0]) - 1);
                    config->disk2ImagePaths[lineBuffer[4] - '1'][sizeof(config->disk2ImagePaths[0]) - 1] = '\0';
                    if (configSettings.emulMode == ModeSingleDiskII || configSettings.emulMode == ModeDualDiskII) {
                        validateImagePath(config->disk2ImagePaths, config->disk2PathStatus, lineBuffer[4] - '1');
                    }
                } else if (strncmp(lineBuffer, "dthree", 6) == 0 && lineBuffer[6] >= '1' && lineBuffer[6] <= '4' && lineBuffer[7] == '=') {
                    // And finally Disk /// drives
                    strncpy(config->disk3ImagePaths[lineBuffer[6] - '1'], lineBuffer + 8, sizeof(config->disk3ImagePaths[0]) - 1);
                    config->disk3ImagePaths[lineBuffer[6] - '1'][sizeof(config->disk3ImagePaths[0]) - 1] = '\0';
                    if (configSettings.emulMode == ModeIntDisk3 || configSettings.emulMode == ModeExtDisk3) {
                        validateImagePath(config->disk3ImagePaths, config->disk3PathStatus, lineBuffer[6] - '1');
                    }
                }
            }

            // Once we're done reading the file, close it and the root directory and return the parsed config struct
            configFile.close();
            rootDir.close();
        }
    }
}

// Writes the given DiskConfig struct to the config file on the SD card
void writeConfigFile(DiskConfig* config) {
    // First, open the config file and do all of the same checks that we do in readConfigFile to make sure it's valid
    FatFile rootDir;
    if (!rootDir.open("/")) {
        return;
    }
    File32 configFile;
    if (!configFile.open(&rootDir, "ESFloppy.cfg", O_RDWR)) {
        createEmptyConfig();
    } else {
        configFile.close();
    }

    // Once we end up here, we should have a config file that exists, although it may not be valid because the header might be wrong
    // So let's check that next, same as we do in readConfigFile, and create a new one if it's not valid
    configFile.open(&rootDir, "ESFloppy.cfg", O_RDWR);
    char headerLine[256];
    // If there isn't even a first line to read, then that's another case where we want to create a new file
    if (configFile.fgets(headerLine, sizeof(headerLine)) <= 0) {
        configFile.close();
        createEmptyConfig();
        configFile.open(&rootDir, "ESFloppy.cfg", O_RDWR);
        if (configFile.fgets(headerLine, sizeof(headerLine)) <= 0) {
            // If it somehow still fails to read the first line, then just give up
            configFile.close();
            rootDir.close();
            return;
        }
    }
    // Strip the newline off again
    uint32_t lineLength = strlen(headerLine);
    if (lineLength > 0 && headerLine[lineLength - 1] == '\n') {
        headerLine[lineLength - 1] = '\0';
    }
    configFile.close();
    if (strcmp(headerLine, "ESFloppy Config") != 0) {
        createEmptyConfig();
    }

    // Now we have a known-good config file, so open it again and write the new config to it
    // Keep in mind that we do NOT want to directly overwrite the existing file because we want to keep the user's comments and structure
    // So we need to read the existing file line by line and write it to a new temp file, replacing any lines that are disk assignments with the new ones
    // And of course we need to add any new disk assignments that weren't already in the file to the end of the file
    configFile.open(&rootDir, "ESFloppy.cfg", O_RDWR);
    // Here's that temp file
    File32 tempFile;
    // If we fail to open it, just return so that we don't clobber the original file later on
    if (!tempFile.open(&rootDir, "ESFloppy.temp", O_CREAT | O_TRUNC | O_RDWR)) {
        // Don't forget to close the config file too
        configFile.close();
        return;
    }
    // These bools will trach whether we've already written each of the disk assignments to the temp file or not
    bool dcdWritten[4] = {false, false, false, false};
    bool spHdWritten[4] = {false, false, false, false};
    bool spFdWritten[4] = {false, false, false, false};
    bool disk2Written[4] = {false, false, true, true}; // There are only two Disk II drives, so the last two are always considered written
    bool disk3Written[4] = {false, false, false, false};
    // Now read lines from the original file and write them to the temp one
    // We know the file always starts with ESFloppy Config, so just write that one manually
    tempFile.println("ESFloppy Config");
    while (true) {
        char lineBuffer[1030];
        if (configFile.fgets(lineBuffer, sizeof(lineBuffer)) <= 0) {
            break; // If we can't read any more lines, then we're done with the original file
        }
        // Strip the newline off
        uint32_t lineLength = strlen(lineBuffer);
        if (lineLength > 0 && lineBuffer[lineLength - 1] == '\n') {
            lineBuffer[lineLength - 1] = '\0';
        }
        if (strncmp(lineBuffer, "//", 2) == 0) {
            // If the line is a comment, then just write it to the temp file as-is
            tempFile.println(lineBuffer);
        } else if (strncmp(lineBuffer, "dcd", 3) == 0 && lineBuffer[3] >= '1' && lineBuffer[3] <= '4' && lineBuffer[4] == '=') {
            // If it's a DCD assignment, then write the new one to the temp file instead of the old one
            tempFile.printf("dcd%c=%s\n", lineBuffer[3], config->dcdImagePaths[lineBuffer[3] - '1']);
            dcdWritten[lineBuffer[3] - '1'] = true; // And mark that we've written this assignment already
        } else if (strncmp(lineBuffer, "sphd", 4) == 0 && lineBuffer[4] >= '1' && lineBuffer[4] <= '4' && lineBuffer[5] == '=') {
            // And do the same for all the other assignments too
            tempFile.printf("sphd%c=%s\n", lineBuffer[4], config->spHdImagePaths[lineBuffer[4] - '1']);
            spHdWritten[lineBuffer[4] - '1'] = true;
        } else if (strncmp(lineBuffer, "spfd", 4) == 0 && lineBuffer[4] >= '1' && lineBuffer[4] <= '4' && lineBuffer[5] == '=') {
            // And do the same for all the other assignments too
            tempFile.printf("spfd%c=%s\n", lineBuffer[4], config->spFdImagePaths[lineBuffer[4] - '1']);
            spFdWritten[lineBuffer[4] - '1'] = true;
        } else if (strncmp(lineBuffer, "dtwo", 4) == 0 && lineBuffer[4] >= '1' && lineBuffer[4] <= '2' && lineBuffer[5] == '=') {
            // And do the same for all the other assignments too
            tempFile.printf("dtwo%c=%s\n", lineBuffer[4], config->disk2ImagePaths[lineBuffer[4] - '1']);
            disk2Written[lineBuffer[4] - '1'] = true;
        } else if (strncmp(lineBuffer, "dthree", 6) == 0 && lineBuffer[6] >= '1' && lineBuffer[6] <= '4' && lineBuffer[7] == '=') {
            // And do the same for all the other assignments too
            tempFile.printf("dthree%c=%s\n", lineBuffer[6], config->disk3ImagePaths[lineBuffer[6] - '1']);
            disk3Written[lineBuffer[6] - '1'] = true;
        }
    }

    // When we end up here, there may be some disk assignments that weren't already in the file, so we need to add those to the end
    for (uint32_t i = 0; i < 4; i++) {
        // If the xWritten bools are false for a given drive, then append its assignment to the end
        if (!dcdWritten[i]) {
            tempFile.printf("dcd%c=%s\n", (int)('1' + i), config->dcdImagePaths[i]);
        }
        if (!spHdWritten[i]) {
            tempFile.printf("sphd%c=%s\n", (int)('1' + i), config->spHdImagePaths[i]);
        }
        if (!spFdWritten[i]) {
            tempFile.printf("spfd%c=%s\n", (int)('1' + i), config->spFdImagePaths[i]);
        }
        if (!disk2Written[i]) {
            tempFile.printf("dtwo%c=%s\n", (int)('1' + i), config->disk2ImagePaths[i]);
        }
        if (!disk3Written[i]) {
            tempFile.printf("dthree%c=%s\n", (int)('1' + i), config->disk3ImagePaths[i]);
        }
    }

    // And now we're done, so close and delete the original file
    configFile.close();
    rootDir.remove("ESFloppy.cfg");
    tempFile.rename("ESFloppy.cfg"); // Rename the temp file to ESFloppy.cfg
    tempFile.close(); // And close it too
}
    