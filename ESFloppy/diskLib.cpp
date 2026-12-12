#include <Arduino.h>
#include "esp_rom_crc.h"
#include "fsFrag.h"
#include "GCRLib.h"
#include "hfsMfsWrapper.h"
#include "SdFat.h"
#include "types.h"

// Contains all the disk image handling routines for ESFloppy

// These LUTs are used to convert between physical and logical sector orderings for Apple II and /// DOS and ProDOS images
const uint32_t dosPhysicalToLogical[16] = {0, 7, 14, 6, 13, 5, 12, 4, 11, 3, 10, 2, 9, 1, 8, 15};
const uint32_t prodosPhysicalToLogical[16] = {0, 8, 1, 9, 2, 10, 3, 11, 4, 12, 5, 13, 6, 14, 7, 15};
// The 5-and-3 mapping is 1:1, but I figured I'd do a LUT for it anyway just for the sake of consistency
const uint32_t dosPhysicalToLogical5and3[13] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};

// These two buffers will be used to hold raw data and tags straight from the image on the SD card
// Once it's in the buffers, then we can format it into our DecodedSonyTwiggySector structs (or whatever)
// It's way quicker to read all the data from the card at once into a buffer than to do multiple small reads
uint8_t rawDataBuffer[23552]; // We reuse this one in hfsMfsWrapper too
uint8_t rawTagBuffer[2048];

// The last track we read into the buffers; used to avoid unnecessary reads in writeSonyTwiggyTrack()
// Note that we don't have one per drive because the buffers are shared between both drives
static uint32_t lastReadTrack = 0xFFFFFFFF;
// The last drive that we read a track for; used in conjunction with lastReadTrack in multi-drive systems
// You can't just rely on lastReadTrack alone because it could be the same track number but on a different drive
// Twiggy drive 0 is the upper drive and 1 is the lower drive; for Sony drives this will always be 1
static uint32_t lastReadDrive = 0x01;

extern SdCard* card; // A pointer to the SdFat card object from ESFloppy_Main.cpp, so we can use it in this file

extern ConfigSettings configSettings; // The configSettings struct that holds the emulator's settings from NVS

// Calculates and returns the data checksum for a DC42 image
__attribute__((optimize("Ofast"))) uint32_t calcDataChecksum(File32* disk, DiskImageMetadata* metadata) {
    // calcDataChecksum clobbers the rawDataBuffer, so set lastReadTrack to an invalid value so that writeSonyTwiggyTrack() will read the data sectors again
    lastReadTrack = 0xFFFFFFFF;
    lastReadDrive = metadata->driveIndex; // lastReadDrive just gets set to whatever the current drive is
    // The checksum algorithm is pretty darn simple: start with a 32-bit accumulator at 0
    // Then add each 16-bit BIG ENDIAN!!!! word of the data to the accumulator
    // And then rotate the accumulator right by 1 bit
    uint32_t dataChecksum = 0;
    // Now loop over all the sector data in 12288-byte chunks
    for (uint32_t offset = 0; offset < metadata->header.dataSize; offset += 12288) {
        // Figure out how many bytes we should actually read
        // It might be less than 12288 if we're on the last iteration and the data size isn't a multiple of 12288
        uint32_t bytesToRead = min((uint32_t)12288, metadata->header.dataSize - offset);
        // Now compute the offset into the image at which we should start reading, accounting for the 84-byte DC42 header
        uint32_t readOffset = sizeof(DC42Header) + offset;
        // Also calculate the data skew, which is the offset into the sector at which the data actually starts
        // This is once again necessary because of the header, which prevents the data from being aligned to a sector boundary
        // Data skew will always be 84, but we calculate it here for good practice since it HAS to be calculated for the tags
        uint32_t dataSkew = readOffset & 511;
        // Use that info to figure out how many sectors we need to read; it may be one more than you'd expect if the data doesn't start on a sector boundary
        uint32_t sectorCount = (dataSkew + bytesToRead + 511) >> 9;
        // And read in all the data, taking into account the header situation
        readFragmentedSectors(disk, metadata, readOffset >> 9, rawDataBuffer, sectorCount);
        // We've got the data, so now compute the checksum over it
        for (uint32_t i = 0; i < bytesToRead; i += 2) {
            // Combine two bytes into a big-endian word, taking the skew into account
            uint32_t word = (rawDataBuffer[dataSkew + i] << 8) | rawDataBuffer[dataSkew + i + 1];
            dataChecksum += word; // Add the word to the checksum
            dataChecksum = (dataChecksum >> 1) | (dataChecksum << 31); // Rotate the checksum right by 1 bit
        }
    }
    return dataChecksum; // Finally, return the computed checksum
}

// Calculates and returns the tag checksum for a DC42 image
__attribute__((optimize("Ofast"))) uint32_t calcTagChecksum(File32* disk, DiskImageMetadata* metadata) {
    // calcTagChecksum clobbers the rawTagBuffer, so set lastReadTrack to an invalid value so that writeSonyTwiggyTrack() will read the tag sectors again
    lastReadTrack = 0xFFFFFFFF;
    lastReadDrive = metadata->driveIndex; // Set lastReadDrive too to mark this down for the appropriate drive
    // The tag checksum is the same, just we iterate over the tag data instead of the regular data
    // And apparently there was a bug in the original DC42 implementation where the first 12 tag bytes were skipped in the checksum
    // For the sake of compatibility, that convention has been preserved ever since, and so we'll do it here too
    uint32_t tagChecksum = 0;
    // First, make sure the image actually has tags; if not, we just leave the tag checksum as 0
    if (metadata->tagsPresent) {
        // Note that we're starting the offset at 12 to skip the first 12 tag bytes
        for (uint32_t offset = 12; offset < metadata->header.tagSize; offset += 12288) {
            // This is the same idea as for the data checksum; start by figuring out our read offset
            uint32_t readOffset = sizeof(DC42Header) + metadata->header.dataSize + offset;
            // And how many bytes to read
            uint32_t bytesToRead = min((uint32_t)12288, metadata->header.tagSize - offset);
            // Compute the tag skew and sector count just like with the data
            // Except the tag skew will actually vary since tags aren't exactly 512 bytes long
            uint32_t tagSkew = readOffset & 511;
            uint32_t sectorCount = (tagSkew + bytesToRead + 511) >> 9;
            // And finally read the tags
            readFragmentedSectors(disk, metadata, readOffset >> 9, rawDataBuffer, sectorCount);
            // And compute the checksum over the tag data
            for (uint32_t i = 0; i < bytesToRead; i += 2) {
                uint32_t word = (rawDataBuffer[tagSkew + i] << 8) | rawDataBuffer[tagSkew + i + 1]; // Combine two bytes into a big-endian word
                tagChecksum += word; // Add the word to the checksum
                tagChecksum = (tagChecksum >> 1) | (tagChecksum << 31); // Rotate the checksum right by 1 bit
            }
        }
    }
    return tagChecksum; // Return our checksum
}

// This function checks the extension of the given filename and returns true if it matches the expectedExtension, and false otherwise
// It's a case-insensitive comparison
bool checkExtension(const char* filename, const char* expectedExtension) {
    // First, get the length of the filename and the expected extension
    size_t filenameLength = strlen(filename);
    size_t extensionLength = strlen(expectedExtension);
    // If the filename is shorter than the expected extension, then there's no way it can match, so return false
    if (filenameLength < extensionLength) {
        return false;
    }
    // Otherwise, compare the end of the filename to the expected extension, ignoring case
    for (uint32_t i = 0; i < extensionLength; i++) {
        char filenameChar = tolower(filename[filenameLength - extensionLength + i]);
        char expectedChar = tolower(expectedExtension[i]);
        if (filenameChar != expectedChar) {
            return false; // If any character doesn't match, return false
        }
    }
    return true; // If we got through the whole loop without returning false, then it matches, so return true
}

// This function opens a disk image file and determines its type
// It returns the result of the open operation, which can be success or one of several error codes
OpenResult openImage(char* filename, File32* disk, DiskImageMetadata* metadata) {
    // openImage clobbers the rawDataBuffer, so set lastReadTrack to an invalid value so that writeSonyTwiggyTrack() will read the data sectors again
    lastReadTrack = 0xFFFFFFFF;
    lastReadDrive = metadata->driveIndex; // And set lastReadDrive to the current drive
    metadata->diskInserted = false; // Mark the disk as not inserted until we successfully open it
    metadata->partitionStart = 0; // Reset the partition start to 0 until we figure it out (if applicable)
    metadata->readOnly = false; // Set the image to read/write until we determine otherwise
    // Reset the disk2TrackBitCounts array to its default bit counts
    for (uint32_t i = 0; i < 160; i++) {
        metadata->disk2TrackBitCounts[i] = DISK_II_TRACK_CELLS; // Which is just DISK_II_TRACK_CELLS for all 160 quarter-tracks
    }
    // And sure that the volume number defaults to 254; only a 2MG can override it, and not even all 2MG images do
    metadata->volumeNumber = 254;
    if(!disk->open(filename, O_RDWR)){ // Try opening the specified disk image file
        Serial.printf("Failed to open image file %s!\n", filename);
        disk->close();
        return ResultFailedOpen;
    }

    // If we succeeded in opening the file, then read in all of its fragments and store them in the fragTable of the metadata struct
    if (!readFileFragments(disk, metadata)) {
        // If the fragment read failed, then the image is either too fragmented or empty, so return an error accordingly
        // The FAT chain could be corrupted too, but we don't really have a separate error code for that and it's unlikely to happen, so we'll lump it in with the other two
        if (disk->fileSize() == 0) {
            Serial.println("Image file is empty!");
            disk->close();
            return ResultInvalidImageSize;
        }
        Serial.println("Image file is too fragmented!");
        disk->close();
        return ResultTooFragmented;
    }
 
    // Now get the file size and set imageSize in the metadata struct
    metadata->imageSize = disk->fileSize();
    // Assume the partition size is the full imageSize until we determine otherwise; this is true for the vast majority of images
    metadata->partitionSize = metadata->imageSize;
    // If we succeed in opening the file and getting its size, then first handle the case where it's a DCD/SmartPort image because that's really easy
    // There's a more complex case for 2MG SmartPort images, but this is the raw case, which is easy
    bool is2MG = checkExtension(filename, ".2mg") || checkExtension(filename, ".2img");
    // Just check to see if we're in one of those modes, and if so, then ensure that the file size is a multiple of 512 bytes
    if (configSettings.emulMode == ModeDCD || (!is2MG && (configSettings.emulMode == ModeSmartPortHD || configSettings.emulMode == ModeSmartPortFD))) {
        if ((disk->fileSize() % 512 != 0) || (disk->fileSize() == 0)) {
            // If the size isn't a multiple of 512 or the filesize is 0, then reject the image
            Serial.println("DCD/SmartPort image file size isn't a multiple of 512 bytes or is empty!");
            disk->close();
            return ResultInvalidImageSize;
        }
        // Now is where things start to diverge for DCD versus SmartPort
        // For SmartPort, just blindly set the image type to RAW
        if (configSettings.emulMode == ModeSmartPortHD || configSettings.emulMode == ModeSmartPortFD) {
            metadata->imageType = RAW;
        } else {
            // But for DCD, the image could be RAW orAPM (Apple Partition Map)
            // Read in the first 512 bytes (block 0) of the imag, which corresponds to the APM Driver Descriptor Record block
            readFragmentedSectors(disk, metadata, 0, rawDataBuffer, 1);
            // The first two bytes are the signature, which should be 0x4552 for a valid APM image
            if ((rawDataBuffer[0] == 0x45) && (rawDataBuffer[1] == 0x52)) {
                // If the signature is valid, then check the block size, which is in bytes 2-3 in big-endian format
                // Apparently certain real-world images have bad/corrupt block sizes, so we just assume that it's always 512 bytes
                // This seems to be what real software does too; the only reason I'm reading it in is just in case we need it in the future
                uint16_t blockSize = (rawDataBuffer[2] << 8) | rawDataBuffer[3];
                // Now that we know it appears to be an APM image, start reading in the actual partition map, which starts at block 1 and continues for as many blocks as there are partitions
                uint32_t partitionCount = 64; // The max number of partitions is 64, so start with that
                bool foundPartition = false; // This will be set to true if we find a valid partition in the image
                for (uint32_t partition = 0; partition < partitionCount; partition++) {
                    readFragmentedSectors(disk, metadata, partition + 1, rawDataBuffer, 1);
                    // Begin by checking the partition entry's signature, which should be 0x504D ("PM") for a valid entry
                    if ((rawDataBuffer[0] == 0x50) && (rawDataBuffer[1] == 0x4D)) {
                        // If the signature is valid, then get the number of partitions, which is in bytes 4-7 in big-endian
                        // partitionCount is our loop limit, so overwriting it here makes sure that we don't read more than the actual number of partitions on the disk
                        partitionCount = (rawDataBuffer[4] << 24) | (rawDataBuffer[5] << 16) | (rawDataBuffer[6] << 8) | rawDataBuffer[7];
                        // As an additional safety check, make sure that the partition count isn't so much that it overflows the image
                        // If it is, then the partition map is corrupt, so return an error
                        // The >= instead of > is because we also have the Driver Descriptor Record in block 0
                        if (partitionCount >= (metadata->imageSize >> 9)) {
                            Serial.println("Corrupt APM partition map!");
                            disk->close();
                            return ResultBadPartitionMap;
                        }
                        // Now that we know the partition entry is valid, check the partition type, which is a string in bytes 48-79
                        // We expect Apple_HFS (case-insensitive) for a valid HFS partition
                        static char partitionType[32];
                        strncpy(partitionType, (char*)&rawDataBuffer[48], 32);
                        partitionType[31] = '\0'; // Null-terminate it just in case
                        // Convert the partition type to lowercase
                        for (char* i = partitionType; *i; i++) {
                            *i = tolower(*i);
                        }
                        // Check if it's "apple_hfs"
                        if (strcmp(partitionType, "apple_hfs") == 0) {
                            // If it is, then we're one step closer to determining that this is a valid HFS partition, but we still need to validate the partition's size
                            // To validate its size, get the partition's start block and block count
                            uint32_t partitionStartBlock = (rawDataBuffer[8] << 24) | (rawDataBuffer[9] << 16) | (rawDataBuffer[10] << 8) | rawDataBuffer[11];
                            uint32_t partitionBlockCount = (rawDataBuffer[12] << 24) | (rawDataBuffer[13] << 16) | (rawDataBuffer[14] << 8) | rawDataBuffer[15];
                            uint32_t totalImageBlocks = metadata->imageSize >> 9;
                            // Now check to make sure that the start block of the partition is within the image, the partition is more than 0 blocks long, and that its end block is also in the image
                            if ((partitionStartBlock >= totalImageBlocks) || (partitionBlockCount == 0) || (partitionBlockCount > totalImageBlocks - partitionStartBlock)) {
                                // If any of these checks fail, then the partition is invalid, so skip it and continue to the next partition in our loop
                                continue;
                            }
                            // If we made it here, then the partition is actually valid, so we can set the image type to APM
                            metadata->imageType = APM;
                            // Also save the partition's start block and size in the metadata struct so we can do bounds checking on reads/writes later
                            // And store the partition's volume name there too, which is in bytes 0x10-0x2F of the partition entry
                            metadata->partitionStart = partitionStartBlock << 9;
                            metadata->partitionSize = partitionBlockCount << 9;
                            strncpy(metadata->partitionName, (char*)&rawDataBuffer[0x10], 32);
                            metadata->partitionName[32] = '\0'; // Null-terminate the name just to be safe
                            foundPartition = true; // Say that we found a partition
                            break; // And break out of the for loop to head on down to the logic that sets the driveType
                        }
                        // If it's not apple_hfs, then it's an unsupported partition type
                        // Don't reject the image just yet though; this could be a driver partition or something
                        // So just let the for loop execute again on the next partition and hope that it's HFS
                    } else {
                        // If the partition entry signature isn't valid, then one of two things could be the case
                        // If this is the very first partition entry, then it probably means that the APM signature was a false positive and this is actually a RAW image
                        if (partition == 0) {
                            // So go ahead with the assumption that it's RAW
                            metadata->imageType = RAW;
                            foundPartition = true; // Say that we found a "partition" even though it's not technically a partition
                            break; // And break out of the for loop
                        } else {
                            // But if it's any entry other than the first, then the map is corrupt, so return an error
                            Serial.println("Corrupt APM partition map!");
                            disk->close();
                            return ResultBadPartitionMap;
                        }
                    }
                }
                // If we end up here, then we finished scanning for partitions, so check to see if we found one
                if (!foundPartition) {
                    // If not, then return an error
                    Serial.println("No valid HFS partition found in APM image!");
                    disk->close();
                    return ResultNoHFSPartition;
                }
            } else {
                // If the APM signature isn't valid, then it's probably a RAW image
                metadata->imageType = RAW;
            }
        }
        // Now that all of that nonsense is done, set the drive type to whatever's appropriate
        if (configSettings.emulMode == ModeDCD) {
            metadata->driveType = DriveDCD;
        } else if (configSettings.emulMode == ModeSmartPortHD) {
            metadata->driveType = DriveSmartPortHD;
        } else if (configSettings.emulMode == ModeSmartPortFD) {
            metadata->driveType = DriveSmartPortFD;
        }
        // And one extra check: if the image is a CD-ROM image, then we need to mark it as read-only
        if (checkExtension(filename, ".iso") || checkExtension(filename, ".cdr") || checkExtension(filename, ".toast")) {
            metadata->readOnly = true;
        }
        metadata->tagsPresent = false; // Block images don't have tags, so mark tagsPresent as false, although it doesn't really matter
        metadata->diskInserted = true; // And mark the disk as inserted since we successfully opened it
        Serial.printf("Opened DCD/SmartPort disk image of size %d bytes!\n", (int)disk->fileSize());
        // Last but not least, return success
        return ResultSuccess;
    }
    
    // Now check to see if we're in Disk II, ///, or either of the SmartPort emulation modes
    // There's a single image format that's common between all of these that we need to handle
    if (configSettings.emulMode == ModeSingleDiskII || configSettings.emulMode == ModeDualDiskII || configSettings.emulMode == ModeIntDisk3 || configSettings.emulMode == ModeExtDisk3 || configSettings.emulMode == ModeSmartPortHD || configSettings.emulMode == ModeSmartPortFD) {
        // And that single format is the 2MG format; check the file extension to see if that's what we have
        if (checkExtension(filename, ".2mg") || checkExtension(filename, ".2img")) {
            // 2MG images have a 64-byte header that we need to read to validate the image's integrity and set its metadata
            // So start by making sure that the image is at least 64 bytes long; if not, then it's invalid
            if (metadata->imageSize < 64) {
                Serial.println("2MG image is too small (less than 64 bytes)!");
                disk->close();
                return ResultInvalidImageSize;
            }
            // If it's large enough, go ahead and read those first 64 bytes into the rawDataBuffer
            if (!(readFragmentedSectors(disk, metadata, 0, rawDataBuffer, 1))) {
                // If the read failed for some reason, then return with a failure
                Serial.println("Failed to read 2MG image header!");
                disk->close();
                return ResultFailedOpen;
            }

            // Now that we have the header, we can parse it to figure out everything we need
            // Create a TwoMGHeader struct pointer to the rawDataBuffer so that we can easily access the fields
            TwoMGHeader* header = (TwoMGHeader*)&rawDataBuffer[0];
            // Start by validating the signature, which should be "2IMG"
            if (memcmp(header->signature, "2IMG", 4) != 0) {
                Serial.println("Invalid 2MG image signature!");
                disk->close();
                return ResultInvalidDiskEncoding;
            }
            // Next, check the header size, which should be 64, but is occasionally 52 on certain images
            // Anything else should be rejected as invalid
            if (header->headerSize != 64 && header->headerSize != 52) {
                Serial.printf("Invalid 2MG image header size of %d bytes!\n", header->headerSize);
                disk->close();
                return ResultInvalidDiskEncoding;
            }
            // Then check the version, which should be 1 or less
            if (header->version > 1) {
                Serial.printf("Unsupported 2MG image version %d!\n", header->version);
                disk->close();
                return ResultInvalidDiskEncoding;
            }
            // Now check the image format, which should be 0 for DO, 1 for PO, or 2 for NIB; anything else is invalid
            // NIB and DO are invalid for the SmartPort modes, so check that first
            if ((configSettings.emulMode == ModeSmartPortHD || configSettings.emulMode == ModeSmartPortFD) && (header->imageFormat == 2 || header->imageFormat == 0)) {
                Serial.println("NIB and DO formats are not supported for SmartPort images!");
                disk->close();
                return ResultInvalidDiskFormat;
            }
            if (header->imageFormat > 2) {
                Serial.printf("Unsupported 2MG image format %d!\n", header->imageFormat);
                disk->close();
                return ResultInvalidDiskEncoding;
            }
            // And now validate the offset and length of the image data; start by ensuring that the data offset is at least headerSize
            if (header->dataOffset < header->headerSize) {
                Serial.printf("Invalid 2MG image data offset of %d bytes!\n", header->dataOffset);
                disk->close();
                return ResultInvalidDiskEncoding;
            }
            // Next, figure out where to get our data length from; it can come from either dataLength or from proDosBlocks in the header
            // We normally want to get it from dataLength, but if that's zero and the format happens to be 1 (PO), we can get it from proDosBlocks instead
            uint32_t dataLength = header->dataLength;
            if (header->dataLength == 0 && header->imageFormat == 1) {
                dataLength = header->proDosBlocks << 9; // Multiply by 512 since proDosBlocks is (obviously) in blocks not bytes
                // If the dataLength is STILL zero, then the image is invalid
                if (dataLength == 0) {
                    Serial.println("Invalid 2MG image data length of 0 bytes!");
                    disk->close();
                    return ResultInvalidDiskEncoding;
                }
            } else if (header->dataLength == 0 && header->imageFormat != 1) {
                // If the dataLength is zero but the format isn't PO, then we can't trust proDosBlocks, so reject the image
                Serial.printf("Invalid 2MG image data length of %d bytes!\n", header->dataLength);
                disk->close();
                return ResultInvalidDiskEncoding;
            }

            // Then check that the data length (plus the data offset) doesn't exceed the image size
            if (header->dataOffset > metadata->imageSize || dataLength > metadata->imageSize - header->dataOffset) {
                Serial.printf("Invalid 2MG image data length of %d bytes!\n", dataLength);
                disk->close();
                return ResultInvalidDiskEncoding;
            }
            // We also need to ensure that the length of the data is an acceptable length
            // DO and PO images should be either DISK_II_5AND3_SIZE or DISK_II_6AND2_SIZE in Disk II or /// mode
            bool isFloppyMode = (configSettings.emulMode == ModeSingleDiskII || configSettings.emulMode == ModeDualDiskII || configSettings.emulMode == ModeIntDisk3 || configSettings.emulMode == ModeExtDisk3);
            if (header->imageFormat == 0 || header->imageFormat == 1) {
                if (isFloppyMode && dataLength != DISK_II_5AND3_SIZE && dataLength != DISK_II_6AND2_SIZE) {
                    Serial.printf("Invalid 2MG image data length of %d bytes for DO/PO image!\n", dataLength);
                    disk->close();
                    return ResultInvalidImageSize;
                }
                // One other restriction too: PO images MUST be DISK_II_6AND2_SIZE; only DO can be both 6AND2 and 5AND3
                if (isFloppyMode && header->imageFormat == 1 && dataLength != DISK_II_6AND2_SIZE) {
                    Serial.printf("Invalid 2MG image data length of %d bytes for PO image!\n", dataLength);
                    disk->close();
                    return ResultInvalidImageSize;
                }
                // And one more restriction too: 5-and-3 images can't be used in Disk /// mode
                if (configSettings.emulMode == ModeIntDisk3 || configSettings.emulMode == ModeExtDisk3) {
                    if (dataLength == DISK_II_5AND3_SIZE) {
                        Serial.printf("5-and-3 images can't be used in Disk /// mode!\n");
                        disk->close();
                        return ResultInvalidDiskEncoding;
                    }
                }
                // In SmartPort HD mode, the only restriction is that the data length must be a multiple of 512 bytes
                if (configSettings.emulMode == ModeSmartPortHD && dataLength % 512 != 0) {
                    Serial.printf("Invalid 2MG image data length of %d bytes for SmartPort HD image!\n", dataLength);
                    disk->close();
                    return ResultInvalidImageSize;
                }
                // In SmartPort FD mode, the data must be exactly DATA_SIZE_800K bytes
                if (configSettings.emulMode == ModeSmartPortFD && dataLength != DATA_SIZE_800K) {
                    Serial.printf("Invalid 2MG image data length of %d bytes for SmartPort FD image!\n", dataLength);
                    disk->close();
                    return ResultInvalidImageSize;
                }
            } else if (header->imageFormat == 2) {
                // NIB images can be any length (some have more than 35 tracks), but they should be a multiple of the NIB_TRACK_SIZE_BYTES byte track size
                if (dataLength % NIB_TRACK_SIZE_BYTES != 0) {
                    Serial.printf("Invalid 2MG image data length of %d bytes for NIB image!\n", dataLength);
                    disk->close();
                    return ResultInvalidImageSize;
                }
                // And they also can't have more than (an absurdly huge) 160 tracks
                // That's the max number of tracks that we can fit in our disk2TrackBitCounts array
                if (dataLength / NIB_TRACK_SIZE_BYTES > 160) {
                    Serial.printf("2MG NIB image has too many tracks (%d)!\n", (int)(header->dataLength / NIB_TRACK_SIZE_BYTES));
                    disk->close();
                    return ResultInvalidImageSize;
                }
            }

            // If all of those checks pass, then we appear to have a good 2MG image, so we can set our metadata fields accordingly
            // The image type is based on the imageFormat field in the header
            if (header->imageFormat == 0) {
                // 0 means DOS-order; it could be either 5-and-3 or 6-and-2 depending on the dataLength
                metadata->imageType = (dataLength == DISK_II_5AND3_SIZE) ? RAW_5and3 : RAW_DO;
            } else if (header->imageFormat == 1) {
                // 1 means ProDOS-order
                metadata->imageType = RAW_PO;
            } else if (header->imageFormat == 2) {
                // And 2 means it's NIB-style data
                metadata->imageType = NIB;
            }

            // The drive type is dependent on the emulation mode; it could be a Disk II, SmartPort HD, or SmartPort FD drive
            if (configSettings.emulMode == ModeSingleDiskII || configSettings.emulMode == ModeDualDiskII || configSettings.emulMode == ModeIntDisk3 || configSettings.emulMode == ModeExtDisk3) {
                metadata->driveType = DriveDiskII;
            } else if (configSettings.emulMode == ModeSmartPortHD) {
                metadata->driveType = DriveSmartPortHD;
            } else if (configSettings.emulMode == ModeSmartPortFD) {
                metadata->driveType = DriveSmartPortFD;
            }
            metadata->tagsPresent = false; // Regardless, there aren't tags present
            // The partitionStart offset in our metadata needs to be set to whatever the dataOffset is
            metadata->partitionStart = header->dataOffset;
            // And the partitionSize needs to be set to the dataLength; we don't care about the actual file size here
            metadata->partitionSize = dataLength;
            // Our readOnly bit is based on bit 31 of the flags field
            metadata->readOnly = (header->flags & (1 << 31));
            // The volume number is stored in the low 8 bits of the flags field, and is only valid if bit 8 is set
            if (header->flags & (1 << 8)) {
                metadata->volumeNumber = header->flags & 0xFF;
            } else {
                // If the volume field isn't valid, then set it to the default of 254
                metadata->volumeNumber = 254;
            }

            // If the 2MG has NIB-type data, there's some extra work we have to do here; we need to go through and figure out how many bits are in each track
            // The rationale for this is explained in the dedicated NIB branch down below, so go read that if you're curious
            if (metadata->imageType == NIB) {
                for (uint32_t i = 0; i < metadata->partitionSize / NIB_TRACK_SIZE_BYTES; i++) {
                    // First, read the NIB track into the rawDataBuffer
                    readFragmentedBytes(disk, metadata, metadata->partitionStart + (i * NIB_TRACK_SIZE_BYTES), rawDataBuffer, NIB_TRACK_SIZE_BYTES);
                    // And then call expandNIBTrack on it; we don't need to actually use the expanded data, so just store it in the rawDataBuffer right after the track itself
                    metadata->disk2TrackBitCounts[i] = expandNIBTrack(rawDataBuffer, &rawDataBuffer[NIB_TRACK_SIZE_BYTES], metadata);
                }
            }

            // And now that all of this is done, the 2MG image will appear to the rest of the code as if it's just a regular RAW or NIB image
            // There's no extra work that any of the other code needs to do
            Serial.printf("Opened 2MG disk image of size %d bytes!\n", (int)metadata->imageSize);
            // Be sure that all of the other metadata fields are set before we leave
            __sync_synchronize();
            metadata->diskInserted = true; // Mark the disk as inserted since we successfully opened it
            return ResultSuccess;
        }
    }

    // Next up, check if we're in Disk II or /// mode
    if (configSettings.emulMode == ModeSingleDiskII || configSettings.emulMode == ModeDualDiskII || configSettings.emulMode == ModeIntDisk3 || configSettings.emulMode == ModeExtDisk3) {
        // In Disk II or /// mode, we can have a raw image (which is easy to work with), a 2MG image (which we already dealt with), a NIB image (which is harder to work with), or a WOZ image (which is REALLY hard to work with)
        
        // Now let's handle the WOZ case first
        if (checkExtension(filename, ".woz")) {
            // In a WOZ image, all of the metadata we need is going to be in the first 1536 bytes (3 blocks) of the image
            // So start by making sure that the image is at least 1536 bytes long; if not, then it's invalid
            if (metadata->imageSize < 1536) {
                Serial.println("WOZ image is too small (less than 1536 bytes)!");
                disk->close();
                return ResultInvalidImageSize;
            }
            // If the image is large enough, go ahead and read those first 1536 bytes into the rawDataBuffer
            if (!(readFragmentedSectors(disk, metadata, 0, rawDataBuffer, 3))) {
                // If the read failed for some reason, then we definitely want to catch it
                // If we didn't catch it here, then the code below might run on old stale data, zero out a "CRC" field that's meaningless, and then write that junk data back out to the image
                Serial.println("Failed to read WOZ image header!");
                disk->close();
                return ResultFailedOpen;
            }
            // Now that we have the metadata, we can parse it to figure out everything we need to know about the image
            // Start by ensuring that it's even a valid WOZ image to begin with
            // The first 4 bytes should be "WOZ1", "WOZ2", or "WOZ3" depending on the version
            if (memcmp(rawDataBuffer, "WOZ1", 4) != 0 && memcmp(rawDataBuffer, "WOZ2", 4) != 0 && memcmp(rawDataBuffer, "WOZ3", 4) != 0) {
                Serial.println("Invalid WOZ image signature!");
                disk->close();
                return ResultWozBadHeader;
            }
            // That's not the end of the header though; the next 4 bytes are FF 0A 0D 0A and we need to make sure they're correct
            if (rawDataBuffer[4] != 0xFF || rawDataBuffer[5] != 0x0A || rawDataBuffer[6] != 0x0D || rawDataBuffer[7] != 0x0A) {
                Serial.println("Invalid WOZ image header!");
                disk->close();
                return ResultWozBadHeader;
            }
            // And guess what, there's YET another check: the next 4 bytes are the header CRC, which we need to validate
            // So iterate over the whole image and compute the CRC, and then compare it to what the header says it should be
            // Actually just kidding, we're not going to compute the CRC after all
            // It turns out that certain other emulators neglect to update it when they modify an image, so there's literally no point in validating it
            /*
            uint32_t expectedCRC = 0;
            memcpy(&expectedCRC, &rawDataBuffer[8], 4);
            uint32_t computedCRC = 0;
            // We already have the first 3 blocks in the buffer, so we can compute the CRC over them without reading them again
            // The CRC starts at byte 12 of the image, so skip the header and the CRC itself
            computedCRC = esp_rom_crc32_le(computedCRC, &rawDataBuffer[12], 1536 - 12);
            // Now do the other blocks in the image, which we'll read into rawTagBuffer so that we don't clobber the rawDataBuffer
            for (uint32_t i = 3; i < metadata->imageSize >> 9; i++) {
                readFragmentedSectors(disk, metadata, i, rawTagBuffer, 1);
                computedCRC = esp_rom_crc32_le(computedCRC, rawTagBuffer, 512);
            }
            // That should've accounted for all the sectors except maybe not the very last one, which may not be a full 512 bytes
            // So if the image size isn't a multiple of 512, then read in one more sector and compute the CRC over just the valid bytes in it
            if (metadata->imageSize & 511) {
                readFragmentedSectors(disk, metadata, metadata->imageSize >> 9, rawTagBuffer, 1);
                computedCRC = esp_rom_crc32_le(computedCRC, rawTagBuffer, metadata->imageSize & 511);
            }
            // Now that we have the computed CRC, compare it to the expected CRC
            // If they don't match, then reject the image
            // But also include a special case for expectedCRC being 0; if the CRC isn't set, then we're supposed to just ignore it and accept the image regardless
            if (computedCRC != expectedCRC && expectedCRC != 0) {
                Serial.printf("WOZ image CRC mismatch! Expected 0x%08X, got 0x%08X!\n", expectedCRC, computedCRC);
                disk->close();
                return ResultWozBadCRC;
            }
            */

            // If we made it here, then the WOZ image is at least valid enough to continue parsing, so let's go ahead and look at the info block
            // We'll cast the rawDataBuffer to a WozInfoBlock struct pointer so that we can easily access the fields
            WozInfoBlock* infoBlock = (WozInfoBlock*)&rawDataBuffer[12];
            // Start by making sure that the info block is actually valid; the first 4 bytes should be "INFO"
            // And the next 4 bytes are the info block size, which sould be 60
            if (memcmp(infoBlock->blockID, "INFO", 4) != 0 || infoBlock->blockSize != 60) {
                Serial.println("Invalid WOZ info block!");
                disk->close();
                // Just return an "invalid image encoding" error here since we don't want to make individual error codes for every possible scenario
                return ResultInvalidDiskEncoding;
            }
            // Then check the disk type field to make sure it's 1 (5.25"); anything else is an invalid disk encoding for our purposes
            if (infoBlock->diskType != 1) {
                Serial.printf("Unsupported WOZ disk type %d!\n", infoBlock->diskType);
                disk->close();
                return ResultWozWrongDiskType;
            }
            // Now check the Largest Track field to make sure the largest track fits within our Disk II and /// track buffer
            // Remember that this field counts in 512-byte sectors, so multiply it by 512 to get the actual size in bytes
            // Only check this for WOZ2 and later; WOZ1 doesn't have this field
            if (infoBlock->version >= 2 && infoBlock->largestTrack * 512 > DISK_II_TRACK_BUFFER_SIZE) {
                Serial.printf("WOZ image has a track larger than %d bytes!\n", DISK_II_TRACK_BUFFER_SIZE);
                disk->close();
                return ResultWozTrackTooLarge;
            }
            // And one last check: make sure there aren't any FLUX tracks in the image, since we don't support them
            // These only exist in WOZ3 and later images, so we only need to check for them if the version is at least 3
            if (infoBlock->version >= 3 && infoBlock->fluxBlock != 0) {
                Serial.println("WOZ3 images with FLUX tracks aren't supported!");
                disk->close();
                return ResultWozFluxNotSupported;
            }

            // That was the last check in the INFO block, but guess what? There's even MORE to check in the TMAP/TRKS blocks...
            // The TMAP block is the same in all WOZ images, but the TRKS block is more complex in WOZ2+ than in WOZ1
            // Start by making a WozTrackTable pointer to the TMAP block, which is at offset 80 in the rawDataBuffer
            WozTrackTable* trackTable = (WozTrackTable*)&rawDataBuffer[80];
            // The first 4 bytes should be "TMAP" and the next 4 should be the size of the TMAP block, which should be 160
            if (memcmp(trackTable->tmapBlockID, "TMAP", 4) != 0 || trackTable->tmapBlockSize != 160) {
                Serial.println("Invalid WOZ TMAP header!");
                disk->close();
                return ResultInvalidDiskEncoding;
            }
            // Now check the TRKS block ID, which should be "TRKS"
            // We can't validate its size because it can vary depending on the actual image data
            if (memcmp(trackTable->trksBlockID, "TRKS", 4) != 0) {
                Serial.println("Invalid WOZ TRKS header!");
                disk->close();
                return ResultInvalidDiskEncoding;
            }
            // If those are both good, then we need to walk the TMAP and make sure all its entries are valid
            // The TMAP is an array of 160 bytes, each representing a quarter-track on the disk
            // Each entry is either 0xFF, which means that quarter-track isn't formatted, or an index into the TRKS block, which tells us where to find the track in the image data
            for (uint32_t i = 0; i < 160; i++) {
                uint8_t tmapEntry = trackTable->tmap[i];
                // If the entry is greater than 159, then it's invalid because the TRKS block can only have 160 entries
                if (tmapEntry > 159) {
                    if (tmapEntry == 0xFF) {
                        // Make a special exception for 0xFF though, since that's perfectly valid and means that the quarter-track isn't formatted
                        continue; // So just continue to the next TMAP entry
                    }
                    Serial.printf("Invalid WOZ TMAP entry %d at index %d!\n", tmapEntry, i);
                    disk->close();
                    return ResultInvalidDiskEncoding;
                }
                // If the entry is good, then follow it into the TRKS block and make sure that the track data is valid
                // Only do this if it's WOZ2 or later though; the WOZ1 TRKS block doesn't really have any data we can validate
                if (infoBlock->version < 2) {
                    continue; // So just continue to the next TMAP entry
                }
                // On WOZ2+, the TRKS block contains one entry per mapped quarter-track in the TMAP
                WozTrackEntry* trackEntry = &trackTable->trks[tmapEntry];
                // Each TRKS entry contains the start block of the track data in the image and the number of blocks that the data occupies
                // It also tells you the size of the track data in bits, since the last block of the track data may not be a full 512 bytes
                // So we need to validate all of them, starting by ensuring that the start block is within the image
                // Also be sure that it's at least 3, since the first 3 blocks of the image are reserved for the INFO, TMAP, and TRKS blocks
                if (trackEntry->startBlock >= (metadata->imageSize >> 9) || trackEntry->startBlock < 3) {
                    Serial.printf("Invalid WOZ TRKS start block %d for TMAP entry %lu!\n", trackEntry->startBlock, i);
                    disk->close();
                    return ResultInvalidDiskEncoding;
                }
                // If that checks out, then make sure the number of blocks is greater than 0 and that the end block is also within the image
                if (trackEntry->blockCount == 0 || trackEntry->startBlock + trackEntry->blockCount > (metadata->imageSize >> 9)) {
                    Serial.printf("Invalid WOZ TRKS block count of %d for TMAP entry %lu!\n", trackEntry->blockCount, i);
                    disk->close();
                    return ResultInvalidDiskEncoding;
                }
                // Ensure that the blockCount fits within our Disk II track buffer as well
                if (trackEntry->blockCount * 512 > DISK_II_TRACK_BUFFER_SIZE) {
                    Serial.printf("WOZ TRKS track data for TMAP entry %lu is too large (%d bytes)!\n", i, trackEntry->blockCount * 512);
                    disk->close();
                    return ResultWozTrackTooLarge;
                }
                // And finally, make sure the track size in bits is nonzero and less than or equal to the number of bits in the blockCount
                // Also make sure it's not more than 65535, since the bitCount in our metadata is a uint16_t and we don't want to overflow it
                if (trackEntry->bitCount == 0 || trackEntry->bitCount > (trackEntry->blockCount * 512 * 8) || trackEntry->bitCount > 65535) {
                    Serial.printf("Invalid WOZ TRKS track size of %lu bits for TMAP entry %lu!\n", trackEntry->bitCount, i);
                    disk->close();
                    return ResultInvalidDiskEncoding;
                }
                // If none of those checks failed, then we should be fine, so we can continue to the next TMAP entry
            }

            // With that, we're FINALLY done with validating the WOZ image, so we can start setting the diskImageMetadata fields based on everything else in this block
            metadata->readOnly = infoBlock->writeProtected; // Start with the readOnly field, which is obviously based on writeProtected in the WOZ image
            metadata->wozVersion = infoBlock->version; // Then the version field, which is 1, 2, or 3
            // Then the optimal bit timing, which is used to adjust the bit cell in increments of 125ns
            // If it's 0, then we'll set it to the default 4us value of 32, or otherwise pass it through as-is
            metadata->wozOptimalBitTiming = infoBlock->optimalBitTiming == 0 ? 32 : infoBlock->optimalBitTiming;
            metadata->wozSynchronized = infoBlock->synchronized; // Then the synchronized field, which is 1 if the disk was imaged with cross-track synchronization
            metadata->wozCleaned = infoBlock->cleaned; // Then the cleaned field, which is 1 if the image was cleaned of weak/fake bits and had them replaced with 0's after imaging
            metadata->wozBootSectorFormat = infoBlock->bootSectorFormat; // Then the boot sector format, which is 0 unknown, 1 for 16-sector, 2 for 13-sector, and 3 for both

            // Also copy the disk's TMAP into the metadata struct so that we can use it later in the actual disk emulation code
            memcpy(metadata->wozTmap, trackTable->tmap, 160);
            // We need to copy the bitCount for each track into the disk2TrackBitCounts array in the metadata as well
            // This requires walking the TMAP again and following each entry into the TRKS block to get the bitCount for the corresponding track
            // The bitCount is stored differently in the WOZ1 TRKS block than it is in the WOZ2+ TRKS block though, so we need to handle both
            for (uint32_t i = 0; i < 160; i++) {
                uint8_t tmapEntry = metadata->wozTmap[i];
                if (tmapEntry == 0xFF) {
                    // If the TMAP entry is 0xFF, then the quarter-track isn't formatted
                    // So just keep the bitCount at its default value of DISK_II_TRACK_CELLS
                } else {
                    // Otherwise, follow the TMAP entry into the TRKS block to get the bitCount for the corresponding track
                    // This is the part that differs between WOZ1 and WOZ2+
                    if (metadata->wozVersion >= 2) {
                        // WOZ2 is easy because the bitCount is stored right in the TRKS entry, which we already read in as part of those first 3 sectors
                        WozTrackEntry* trackEntry = &trackTable->trks[tmapEntry];
                        metadata->disk2TrackBitCounts[i] = trackEntry->bitCount;
                    } else {
                        // But WOZ1 is a bit less easy because each TRKS entry comes at the end of that track's 6656-byte track block
                        // The start address of the track block is 256 + tmapEntry * 6656, so we just need to skip the 6646 bytes of data and read the last 10
                        uint32_t trackBlockStart = 256 + tmapEntry * 6656;
                        // We also need to do a bounds check here to make sure that the track block start (and end) are within the TRKS chunk of the image
                        // There are a few images out there where the TMAP points to a track block that's either outside the file or past the end of the TRKS chunk
                        if (tmapEntry >= trackTable->trksBlockSize / 6656 || trackBlockStart + 6656 > metadata->imageSize) {
                            // If this is the case, then let's pretend like the track is unformatted and set it to 0xFF in our RAM-based TMAP
                            metadata->wozTmap[i] = 0xFF;
                            continue;
                        }
                        // If the bounds check passed, then read in just the two bytes of the track block that correspond to the bitCount
                        uint16_t bitCount = 0;
                        readFragmentedBytes(disk, metadata, trackBlockStart + 6648, (uint8_t*)&bitCount, 2);
                        // Before we set the bitCount, make sure it's valid; it should be greater than 0 and less than or equal to 6646 * 8
                        if (bitCount == 0 || bitCount > 6646 * 8) {
                            // If that check fails, then we have a serious problem with the image, so reject it
                            Serial.printf("Invalid WOZ1 track size of %u bits for TMAP entry %lu!\n", bitCount, i);
                            disk->close();
                            return ResultInvalidDiskEncoding;
                        }
                        metadata->disk2TrackBitCounts[i] = bitCount;
                    }
                }
            }

            // At this point, we can set our last few bits of standard metadata and get out of here
            metadata->imageType = WOZ;
            metadata->driveType = DriveDiskII; // WOZ images are always Disk II (or ///) images
            metadata->tagsPresent = false; // No tags on any Apple II stuff
            // This is a bit of a weird thing to do, but we need to set the CRC to 0 here
            // The reason is because any writes to the image from here onwards will invalidate it, and we can't recalculate it every time we do a write
            // We can only recalculate it when the image is closed, but what if the user turns off the emulator without closing the image first?
            // Well then the CRC will be wrong and the image will be rejected from here on out, which is NOT good
            // But if we just set it to 0 here, then the image will be accepted no matter what since 0 skips the check, and then we'll give it a real CRC when we close it
            // Only do this if the image is writable though; if it's read-only, then we don't want to modify it at all
            if (!metadata->readOnly) {
                memcpy(&rawDataBuffer[8], "\0\0\0\0", 4);
                // Don't forget to write that back to the image so that it's actually saved
                writeFragmentedSectors(disk, metadata, 0, rawDataBuffer, 1);
            }
            // And finally, mark the disk as inserted since we successfully opened it
            // Be sure that all of the other metadata fields are set before this, because the diskInserted field is used in the SDTask to determine that they are
            __sync_synchronize();
            metadata->diskInserted = true;
            Serial.printf("Opened WOZ disk image of size %d bytes!\n", (int)disk->fileSize());
            return ResultSuccess;
        } else if (checkExtension(filename, ".nib")) {
            // If it's not WOZ, check if it's a NIB image
            // NIB images are just raw data nibbles straight from the disk with no header, so there's not much to validate here
            // Just make sure that the image size is a multiple of NIB_TRACK_SIZE_BYTES bytes (the length of a single NIB track)
            if (metadata->imageSize % NIB_TRACK_SIZE_BYTES != 0) {
                Serial.printf("Invalid NIB image size of %d bytes!\n", (int)metadata->imageSize);
                disk->close();
                return ResultInvalidImageSize;
            }
            // And also make sure that the image doesn't have more than (an absurdly huge) 160 tracks
            // That's the max number of tracks that we can fit in our disk2TrackBitCounts array
            if (metadata->imageSize / NIB_TRACK_SIZE_BYTES > 160) {
                Serial.printf("NIB image has too many tracks (%d)!\n", (int)(metadata->imageSize / NIB_TRACK_SIZE_BYTES));
                disk->close();
                return ResultInvalidImageSize;
            }

            // If the size is valid, then set the image type to NIB
            metadata->imageType = NIB;
            metadata->driveType = DriveDiskII; // NIB images are always Disk II (or ///) images
            metadata->tagsPresent = false; // And there are never any tags on Apple II stuff

            // And now we need to go through and figure out the proper disk2TrackBitCounts value for each track
            // Even though each track is NIB_TRACK_SIZE_BYTES bytes long, its actual bit count varies based on two factors
            // First, the NIB data stores self-sync as 8-bit 0xFF's instead of 9-bit or 10-bit self-sync values, so we have to expand the bit count to account for that
            // And second, any bytes in the NIB data that don't have the high bit set should be discarded, also affecting the actual bit count
            // This is all explained in more detail in GCRLib.cpp in expandNIBTrack if you want more details
            // Speaking of expandNIBTrack, it does this self-sync and high-bit stuff for us and returns the actual bit count
            // So call it on each track in the image to populate the disk2TrackBitCounts array in the metadata
            for (uint32_t i = 0; i < metadata->imageSize / NIB_TRACK_SIZE_BYTES; i++) {
                // First, read the NIB track into the rawDataBuffer
                readFragmentedBytes(disk, metadata, i * NIB_TRACK_SIZE_BYTES, rawDataBuffer, NIB_TRACK_SIZE_BYTES);
                // And then call expandNIBTrack on it; we don't need to actually use the expanded data, so just store it in the rawDataBuffer right after the track itself
                metadata->disk2TrackBitCounts[i] = expandNIBTrack(rawDataBuffer, &rawDataBuffer[NIB_TRACK_SIZE_BYTES], metadata);
            }
            // And finally, mark the disk as inserted since we successfully opened it
            __sync_synchronize();
            metadata->diskInserted = true;
            Serial.printf("Opened NIB disk image of size %d bytes!\n", (int)disk->fileSize());
            return ResultSuccess;
        } else {
            // Otherwise, it's got to be a raw image
            // There are two different raw image formats: ProDOS order and DOS order
            // Anything with a .PO extension is ProDOS order, and anything else (.DO, .DSK, or otherwise) is assumed to be DOS order
            // The rules for PO and DO are pretty rock-solid, but DSK can occasionally be in ProDOS order, regardless of what I just said
            // It's so rare though that we'll ignore it and assume DOS order
            // Keep in mind that the extension is case-insensitive, so we need to convert it to lowercase before checking it
            static char tempExtension[256]; // A temporary buffer to hold the extension in lowercase
            char* extension = strrchr(filename, '.'); // Get a pointer to the last period in the filename (the start of the extension)
            if (extension != NULL) {
                strncpy(tempExtension, extension, sizeof(tempExtension) - 1); // If there's an extension, copy itinto our temporary buffer
                tempExtension[sizeof(tempExtension) - 1] = '\0'; // Null-terminate it just in case, although you'd be crazy to have a 256-character extension
                // And now convert it to lowercase
                for (char* i = tempExtension; *i; i++) {
                    *i = tolower(*i);
                }
                // Check if it's .po or not; if it is, then set the image type to RAW_PO
                if (strcmp(tempExtension, ".po") == 0) {
                    metadata->imageType = RAW_PO;
                } else {
                    // Otherwise, it's DOS order
                    metadata->imageType = RAW_DO;
                }
            } else {
                // If there's somehow no extension, default to DOS order
                metadata->imageType = RAW_DO;
            }
            metadata->tagsPresent = false; // Clear tagsPresent since we aren't a Sony or Twiggy
            // There's one more nuance before we finish though: we need to make sure that the image size is valid
            // For a 16-sector 6-and-2 PO or DO image, the size should be 143,360 bytes
            // For a 13-sector 5-and-3 image (always DO), the size should be 116,480 bytes
            // The Apple /// doesn't support 5-and-3 images, so if we're in Disk /// mode, then we need to reject them
            if (metadata->imageSize == DISK_II_6AND2_SIZE) {
                // If it's 143,360 bytes, then we're good regardless of which mode we're in
                metadata->driveType = DriveDiskII;
            } else if (metadata->imageSize == DISK_II_5AND3_SIZE) {
                // If it's 116,480 bytes, then we need to make sure we're in Disk II mode
                if (configSettings.emulMode == ModeIntDisk3 || configSettings.emulMode == ModeExtDisk3) {
                    Serial.println("5-and-3 images aren't valid in Disk /// mode!");
                    disk->close();
                    return ResultInvalidDiskEncoding;
                }
                // If we're not in Disk /// mode, then we're good
                metadata->driveType = DriveDiskII;
                metadata->imageType = RAW_5and3; // Set the image type to 5-and-3 instead of just regular RAW_DO
            } else {
                // Otherwise, it's an invalid size for either Disk II or ///, so reject it
                Serial.printf("Invalid Disk II or /// image size of %d bytes!\n", (int)metadata->imageSize);
                disk->close();
                return ResultInvalidImageSize;
            }
            // Don't forget to also set the wozOptimalBitTiming field to 32 since we default to a 4us bit cell
            metadata->wozOptimalBitTiming = 32;
            // Be sure that all of the other metadata fields are set before this, because the diskInserted field is used in the SDTask to determine that they are
            __sync_synchronize();
            metadata->diskInserted = true; // If all that checks out, then mark the disk as inserted and return success
            Serial.printf("Opened raw Disk II or /// image of size %d bytes!", (int)disk->fileSize());
            return ResultSuccess;
        }
    }

    // Otherwise, it's going to be Sony/Twiggy; start by checking if it's a Stuffit/BinHex/MacBinary archive
    // This is only valid for Sony, not Twiggy, so only do this check if we're in Sony mode
    if ((configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeSonyMac) && (checkExtension(filename, ".sit") || checkExtension(filename, ".hqx") || checkExtension(filename, ".bin"))) {
        // If it is, then we need to encapsulate it within an HFS or MFS wrapper image
        // Start by checking its size; if it's bigger than MAX_ARCHIVE_SIZE_800K, then it's too big to fit in an 800K image, so reject it
        if (disk->fileSize() > MAX_ARCHIVE_SIZE_800K) {
            Serial.printf("Archive file %s is too big to fit in an 800K image!\n", filename);
            disk->close();
            return ResultInvalidImageSize;
        }
        // Now that we know it's a valid archive, set the imageType to SIT
        metadata->imageType = ARCHIVE;
        // Next, check to see if it fits in a 400K image
        if (metadata->imageSize <= MAX_ARCHIVE_SIZE_400K) {
            // If so, then driveType is SIT_400
            metadata->driveType = Drive400;
        } else {
            // And if not, then we need to put it in an 800K image, so driveType is Drive800
            metadata->driveType = Drive800;
        }
        // Now that everything is set up, initialize the HFS/MFS wrapper library
        initHFSMFSWrapper(metadata, filename);
        // Mark the disk as inserted, read-only, and tag-free
        metadata->diskInserted = true;
        metadata->readOnly = true;
        metadata->tagsPresent = false;
        Serial.printf("Opened Stuffit/BinHex/MacBinary archive %s of size %d bytes!", filename, (int)metadata->imageSize);
        // And return success
        return ResultSuccess;
    }

    // Next, check to see if it's a DC42 image
    if(disk->fileSize() >= sizeof(DC42Header)) { // Make sure the file is big enough to contain a DC42 header
        // Now that I think about it, I'm not even sure why I do that check at all; the file has to be a minimum of 512 bytes because that's the SD card sector size...
        // Whatever, might as well leave it there because I don't feel like deleting it

        // We need to read the DC42 header from the image into our metadata struct, but we can't read it directly
        // This is because we're using raw SD reads/writes for speed instead of going through the FS, and you have to read a whole sector at a time when going raw
        // So we'll need to copy a sector into a buffer and then copy the header from that buffer into our metadata struct
        // Just use the rawDataBuffer since we don't need it for anything else at this point
        readFragmentedSectors(disk, metadata, 0, rawDataBuffer, 1); // Read the first sector of the image into the buffer
        memcpy(&metadata->header, rawDataBuffer, sizeof(DC42Header)); // And copy the header from the buffer into our struct

        // A problem: the fields in the header are big-endian, but the ESP32 is little-endian
        // So we need to swap the byte order of the multi-byte fields
        metadata->header.dataSize = __builtin_bswap32(metadata->header.dataSize);
        metadata->header.tagSize = __builtin_bswap32(metadata->header.tagSize);
        metadata->header.dataChecksum = __builtin_bswap32(metadata->header.dataChecksum);
        metadata->header.tagChecksum = __builtin_bswap32(metadata->header.tagChecksum);
        metadata->header.dc42Magic = __builtin_bswap16(metadata->header.dc42Magic);

        if(metadata->header.dc42Magic == 0x0100) { // If the magic number is 0x0100, then it's a DC42 image
            metadata->imageType = DC42; // Set imageType to DC42
            // And print out a ton of info about the image just for fun
            Serial.println("Opened DC42 disk image!");
            Serial.print("Volume Name: ");
            for(int i = 0; i < metadata->header.nameLength; i++){
                Serial.print(metadata->header.volumeName[i]);
            }
            Serial.println();
            Serial.printf("Data Size: %d\n", (int)metadata->header.dataSize);
            Serial.printf("Tag Size: %d\n", (int)metadata->header.tagSize);
            Serial.printf("Data Checksum: %08x\n", metadata->header.dataChecksum);
            Serial.printf("Tag Checksum: %08x\n", metadata->header.tagChecksum);
            Serial.printf("Disk Encoding: %d\n", (int)metadata->header.diskEncoding);
            Serial.printf("Disk Format: %02x\n", metadata->header.diskFormat);
            // Now see if it's a 400K or 800K image based on the disk encoding and data size
            if (metadata->header.diskEncoding == DC42_400K_ENCODING && metadata->header.dataSize == DATA_SIZE_400K) {
                metadata->driveType = Drive400; // If it's 400K, then set the drive type to 400K
                Serial.println("Drive Type: 400K");
                // And then check to see if the tag size is valid for a 400K image; it should be either 0 or TAG_SIZE_400K bytes
                if (metadata->header.tagSize == TAG_SIZE_400K) {
                    metadata->tagsPresent = true;
                    Serial.println("Tags are present in this image.");
                }
                else if (metadata->header.tagSize == 0) {
                    metadata->tagsPresent = false;
                    Serial.println("No tags are present in this image.");
                }
                // If it's neither of those, then it's an invalid tag size and we need to reject the image
                else {
                    Serial.printf("ERROR: Invalid tag size for 400K DC42 image; tag size is %d bytes!\n", (int)metadata->header.tagSize);
                    disk->close();
                    return ResultInvalidTagSize;
                }
            }
            // Now repeat that whole process for 800K images
            else if (metadata->header.diskEncoding == DC42_800K_ENCODING && metadata->header.dataSize == DATA_SIZE_800K) {
                metadata->driveType = Drive800;
                Serial.println("Drive Type: 800K");
                if (metadata->header.tagSize == TAG_SIZE_800K) {
                    metadata->tagsPresent = true;
                    Serial.println("Tags are present in this image.");
                }
                else if (metadata->header.tagSize == 0) {
                    metadata->tagsPresent = false;
                    Serial.println("No tags are present in this image.");
                }
                else {
                    Serial.printf("ERROR: Invalid tag size for 800K DC42 image; tag size is %d bytes!\n", (int)metadata->header.tagSize);
                    disk->close();
                    return ResultInvalidTagSize;
                }
            }
            // And finally one more time for Twiggy images
            else if (metadata->header.diskEncoding == DC42_TWIGGY_ENCODING && metadata->header.dataSize == DATA_SIZE_TWIGGY) {
                metadata->driveType = DriveTwiggy;
                Serial.println("Drive Type: Twiggy");
                // One addition for the Twiggy: check the diskFormat field to make sure that it's 0, 1, or 2
                // These correspond to Apple II or Apple ///, Lisa, and Mac, respectively, and anything else is invalid
                if (metadata->header.diskFormat > 2) {
                    Serial.printf("ERROR: Invalid disk format of %02x for Twiggy DC42 image!\n", metadata->header.diskFormat);
                    disk->close();
                    return ResultInvalidDiskFormat;
                }
                if (metadata->header.tagSize == TAG_SIZE_TWIGGY) {
                    metadata->tagsPresent = true;
                    Serial.println("Tags are present in this image.");
                }
                // Unlike previous cases where no tags is a valid option, it's not valid for Twiggies in 99% of cases
                // So flag it as such, but still let the user proceed if they want too
                else if (metadata->header.tagSize == 0) {
                    metadata->tagsPresent = false;
                    Serial.println("WARNING: No tags are present in this image. THIS IS ACTUALLY A PROBLEM FOR TWIGGY DISKS!");
                }
                else {
                    Serial.printf("ERROR: Invalid tag size for Twiggy DC42 image; tag size is %d bytes!\n", (int)metadata->header.tagSize);
                    disk->close();
                    return ResultInvalidTagSize;
                }
            }
            else {
                Serial.printf("ERROR: Invalid disk encoding or data size for DC42 image; encoding is %02x and data size is %d bytes!\n", metadata->header.diskEncoding, (int)metadata->header.dataSize);
                disk->close();
                return ResultInvalidDiskEncoding;
            }
        }
        else { // The image doesn't have the correct magic number; not a DC42
            // Check if it's a DART image by looking at the first two bytes; if the first byte is 1, 2, or 3 and the second byte is 16, 17, or 18 (decimal), then it's a DART image
            // We don't support DART images because they use compression, so we have to reject them
            if ((metadata->header.nameLength == 1 || metadata->header.nameLength == 2 || metadata->header.nameLength == 3) && (metadata->header.volumeName[0] == 16 || metadata->header.volumeName[0] == 17 || metadata->header.volumeName[0] == 18)) {
                Serial.println("ERROR: DART disk images are not supported!");
                disk->close();
                return ResultDARTNotSupported;
            }
            // Otherwise, it's probably just a raw image
            // Before we assume that though, let's make sure it's a valid size for a 400K, 800K, or Twiggy disk image (although I've never heard of a raw Twiggy image before)
            if (disk->fileSize() == DATA_SIZE_400K) {
                metadata->driveType = Drive400; // Set driveType to 400K
                Serial.println("Opened raw 400K disk image!");
            }
            else if (disk->fileSize() == DATA_SIZE_800K) {
                metadata->driveType = Drive800; // Set driveType to 800K
                Serial.println("Opened raw 800K disk image!");
            } else if (disk->fileSize() == DATA_SIZE_TWIGGY) {
                metadata->driveType = DriveTwiggy; // Set driveType to Twiggy
                // Print a warning here too, given that raw Twiggy images probably aren't actually a thing
                Serial.println("Opened raw Twiggy disk image! WARNING: I've never even heard of a raw Twiggy image before, so what is this???");
            }
            else {
                // If it's none of the above, then it's an invalid image size and we'll have to reject it
                Serial.printf("ERROR: Image size isn't a valid floppy disk size; it's %d bytes!!!\n", (int)disk->fileSize());
                disk->close();
                return ResultInvalidImageSize; // So return false
            }
            // If we get here, it's a valid raw image
            metadata->imageType = RAW; // So set imageType to RAW to indicate raw
            // Set the format byte to whatever is proper for this image type: 0x22 for 800K, 0x02 for 400K, and 0x01 for Twiggy
            // Notice that we're reusing the diskFormat field from the DC42 header struct here even though this isn't a DC42 image; might as well since it's free
            metadata->header.diskFormat = (metadata->driveType == Drive800) ? 0x22 : ((metadata->driveType == Drive400) ? 0x02 : 0x01);
            metadata->tagsPresent = false; // And set tagsPresent to false since raw images can't have tags
        }
    }
    else { // The image is so small that it isn't even big enough to contain a DC42 header; it's definitely invalid
        Serial.printf("ERROR: Image size isn't a valid floppy disk size; it's only %d bytes!!!\n", (int)disk->fileSize());
        disk->close();
        return ResultInvalidImageSize; // So return false
    }
    metadata->diskInserted = true; // Mark the disk as inserted
    return ResultSuccess; // And return true on success
}

// Reads an entire Sony/Twiggy track (both sides if 800K or Twiggy disk) from the disk image into a DecodedSonyTwiggySector array
__attribute__((optimize("Ofast"))) void readSonyTwiggyTrack(uint8_t track, File32* disk, DecodedSonyTwiggySector sectors[2][22], DiskImageMetadata* metadata) {
    // First up, check to be sure that the track number is within bounds and return if not
    if (metadata->driveType == Drive400 || metadata->driveType == Drive800) {
        // For a Sony drive, the track must be 0-79
        if (track > 79) {
            return;
        }
    } else {
        // For a Twiggy drive, the track (carriage position) must be 0-45
        if (track > 45) {
            return;
        }
    }
    // Now, figure out if it's a single-sided or double-sided disk
    // Twiggies and 800K's are double-sided, 400K's are single-sided
    uint32_t sides = (metadata->driveType == Drive800 || metadata->driveType == DriveTwiggy) ? 2 : 1;

    // Use our LUT to find the number of sectors in the current track
    // sectorsInTrack is an array with 2 elements since Twiggy has a different number of sectors per track on each side thanks to the offset heads
    uint32_t sectorsPerTrack[2];
    if (metadata->driveType == DriveTwiggy) {
        // If the drive is a Twiggy, then use the Twiggy LUT to get the number of sectors for each side
        // track represents a carriage position which IS the track for the lower head, but is (45 - the track) for the upper head
        sectorsPerTrack[0] = sectorsPerTrackTwiggy[45 - track];
        sectorsPerTrack[1] = sectorsPerTrackTwiggy[track];
    } else {
        // Sony is easier; just use the same number of sectors for both sides
        sectorsPerTrack[0] = sectorsPerTrackSony[track];
        sectorsPerTrack[1] = sectorsPerTrackSony[track];
    }
    // Now count up the total number of sectors on the disk up to this track for offset calculations later
    // As with sectorsPerTrack, this is a 2-element array to allow for Twiggy weirdness
    uint32_t totalSectorsBeforeTrack[2] = {0, 0};
    // We have to do this differently on Sony vs Twiggy
    // On Sony images, data is stored in track-major, so side 0 track 0, side 1 track 0, side 0 track 1, side 1 track 1, and so on
    // So count up all the sectors on all the previous tracks for BOTH sides to get to the right offset
    if (metadata->driveType == Drive400 || metadata->driveType == Drive800) {
        for (uint32_t i = 0; i < sides; i++) {
            for (uint32_t j = 0; j < track; j++) {
                totalSectorsBeforeTrack[0] += sectorsPerTrackSony[j];
                totalSectorsBeforeTrack[1] += sectorsPerTrackSony[j];
            }
        }
    }

    // Twiggy is in side-major order though, so side 0 track 0, side 0 track 1, ... side 0 track 45, side 1 track 0, and so on
    // So here we count up all the sectors before ours on side 0 to get side 0's offset
    // And then we count up all the sectors before ours on side 1 PLUS all of side 0 to get side 1's offset
    else if (metadata->driveType == DriveTwiggy) {
        // Here's side 0
        for (uint32_t j = 0; j < 45 - track; j++) {
            totalSectorsBeforeTrack[0] += sectorsPerTrackTwiggy[j];
        }
        // And here's side 1
        for (uint32_t j = 0; j < track; j++) {
            totalSectorsBeforeTrack[1] += sectorsPerTrackTwiggy[j];
        }
        // Don't forget to add all of side 0's sectors to side 1's total too, since side 1 comes after side 0 in the image
        // DATA_SIZE_TWIGGY >> 10 is the same as DATA_SIZE_TWIGGY / 2 / 512
        totalSectorsBeforeTrack[1] += DATA_SIZE_TWIGGY >> 10;
    }

    // Now that we have that info, check to see if the image is an archive image; if it is, then we can bypass everything below and just get the hfsMfsWrapper to do all the work
    if (metadata->imageType == ARCHIVE) {
        // Just call getHFSMFSSectorsForTrack to read the track from the archive into our sectors array
        getHFSMFSSectorsForTrack(track, sectors, disk, metadata);
        // And then just return since we're done
        // Really easy, right?
        return;
    }

    // Now compute the offset to the start of the track's data and tags in the disk image
    // For raw images, the data offset is just the total sectors before this track times 512
    // And there's no tag data at all
    uint32_t readOffset = 0;
    // Once again, we need two skews for the two different sides of the track on a Twiggy
    uint32_t dataSkew[2] = {0, 0};
    uint32_t tagSkew[2] = {0, 0};
    // We also need the base addresses of the data and tag areas in our buffer for each side
    uint32_t sideDataBase[2] = {0, 0};
    uint32_t sideTagBase[2] = {0, 0};

    // Now set up the data/tag base values based on our image and drive type
    if (metadata->driveType == DriveTwiggy) {
        // On a Twiggy, the data and tag base addresses for side 0 are 0
        // But on side 1, they're 23 and 2 sectors into the buffer, respectively
        // This is because these are the max numbers of sectors that we could possibly read in, when accounting for the potential extra one sector that we might have to read
        sideDataBase[1] = 23 * 512; // 23 sectors * 512 bytes/sector
        sideTagBase[1] = 2 * 512; // 2 sectors * 512 bytes/sector
    } else {
        // For Sony, things make a little more sense
        // We're reading everything sequentially instead of 2 different reads, so no need to make room for the extra sector when doing the offset
        sideDataBase[1] = sectorsPerTrack[0] * 512; // The data for side 1 starts right after the data for side 0
        sideTagBase[1] = sectorsPerTrack[0] * 12; // And the tags for side 1 start right after the tags for side 0
    }

    bool readSuccess = true; // A flag to indicate if any of the reads we're about to do failed

    if (metadata->imageType == RAW) {
        // Raw reads are really easy on Sony images; just read in the data for both sides of the track
        if (metadata->driveType == Drive400 || metadata->driveType == Drive800) {
            // We can read it in all at once since the data for both sides of the track is contiguous
            if (!readFragmentedSectors(disk, metadata, totalSectorsBeforeTrack[0], rawDataBuffer + sideDataBase[0], sectorsPerTrack[0] * sides)) {
                readSuccess = false;
            }
        } else {
            // But Twiggy raw reads have to be done one side at a time thanks to the data being non-contiguous in the image
            // First, side 0 (the upper/rear head)
            if (!readFragmentedSectors(disk, metadata, totalSectorsBeforeTrack[0], rawDataBuffer + sideDataBase[0], sectorsPerTrack[0])) {
                readSuccess = false;
            }
            // And then side 1 (the lower/front head), making sure to offset it into the buffer to avoid clobbering side 0
            if (!readFragmentedSectors(disk, metadata, totalSectorsBeforeTrack[1], rawDataBuffer + sideDataBase[1], sectorsPerTrack[1])) {
                readSuccess = false;
            }
        }
    }
    // For DC42 images, we have to account for the header as well, and there might be a tag offset too
    else if (metadata->imageType == DC42) {
        // For Sony images, we can read in all of the data for both sides at once just like with raw images
        if (metadata->driveType == Drive400 || metadata->driveType == Drive800) {
            readOffset = sizeof(DC42Header) + (totalSectorsBeforeTrack[0] * 512);
            // Given the 84-byte header, we need to read in an extra sector's worth of data to make sure we get all the data for this track
            // So compute a sectorCount that gets the total number of sectors to read in, including the extra one
            // First compute a skew factor; this will always be 84 for the data, but varies for the tags, so might as well compute it for both
            dataSkew[0] = readOffset & 511;
            uint32_t sectorCount = (dataSkew[0] + (sectorsPerTrack[0] * sides * 512) + 511) >> 9;
            // And read in all the data, taking into account the header situation
            if (!readFragmentedSectors(disk, metadata, readOffset >> 9, rawDataBuffer + sideDataBase[0], sectorCount)) {
                readSuccess = false;
            }
            // Check if there are tags present
            if (metadata->tagsPresent) {
                // And if so, compute the offset to the start of the tags, using the proper data size for the drive type
                readOffset = sizeof(DC42Header) + metadata->header.dataSize + (totalSectorsBeforeTrack[0] * 12);
                // Don't forget about the skew too; this is where it may not be 84 because tags are only 12 bytes each and so it'll differ for each track
                tagSkew[0] = readOffset & 511;
                // Do the same thing as before where we add an extra sector if necessary to make sure we get all the tag data for this track
                sectorCount = (tagSkew[0] + (sectorsPerTrack[0] * sides * 12) + 511) >> 9;
                // And read in all the tags
                if (!readFragmentedSectors(disk, metadata, readOffset >> 9, rawTagBuffer + sideTagBase[0], sectorCount)) {
                    readSuccess = false;
                }
            }
            dataSkew[1] = dataSkew[0]; // This is Sony, so make sure the skews for both sides are the same
            tagSkew[1] = tagSkew[0];
        } else {
            // But for Twiggy, we have to split both the data AND tag reads into two separate reads each, one for each side
            // Start with side 0 (the upper/rear head)
            readOffset = sizeof(DC42Header) + (totalSectorsBeforeTrack[0] * 512);
            dataSkew[0] = readOffset & 511;
            uint32_t sectorCount = (dataSkew[0] + (sectorsPerTrack[0] * 512) + 511) >> 9;
            if (!readFragmentedSectors(disk, metadata, readOffset >> 9, rawDataBuffer + sideDataBase[0], sectorCount)) {
                readSuccess = false;
            }
            if (metadata->tagsPresent) {
                readOffset = sizeof(DC42Header) + metadata->header.dataSize + (totalSectorsBeforeTrack[0] * 12);
                tagSkew[0] = readOffset & 511;
                sectorCount = (tagSkew[0] + (sectorsPerTrack[0] * 12) + 511) >> 9;
                if (!readFragmentedSectors(disk, metadata, readOffset >> 9, rawTagBuffer + sideTagBase[0], sectorCount)) {
                    readSuccess = false;
                }
            }
            // And now do side 1 (the lower/front head)
            readOffset = sizeof(DC42Header) + (totalSectorsBeforeTrack[1] * 512);
            dataSkew[1] = readOffset & 511;
            sectorCount = (dataSkew[1] + (sectorsPerTrack[1] * 512) + 511) >> 9;
            if (!readFragmentedSectors(disk, metadata, readOffset >> 9, rawDataBuffer + sideDataBase[1], sectorCount)) {
                readSuccess = false;
            }
            if (metadata->tagsPresent) {
                readOffset = sizeof(DC42Header) + metadata->header.dataSize + (totalSectorsBeforeTrack[1] * 12);
                tagSkew[1] = readOffset & 511;
                sectorCount = (tagSkew[1] + (sectorsPerTrack[1] * 12) + 511) >> 9;
                if (!readFragmentedSectors(disk, metadata, readOffset >> 9, rawTagBuffer + sideTagBase[1], sectorCount)) {
                    readSuccess = false;
                }
            }
        }
    }
    // Now we need to take all of that raw data and format it into our DecodedSonyTwiggySector structs for use by the rest of the emulator
    // The nice thing now is that, regardless of whether it was a raw or DC42 or Sony or Twiggy image, the data is now all structured the same way in the buffer
    // With side 0's data first, followed immediately by side 1's data
    // So iterate over all the sectors and sides
    for (uint32_t side = 0; side < sides; side++) {
        for (uint32_t sector = 0; sector < sectorsPerTrack[side]; sector++) {
            // Handle raw and DC42 images differently
            if (metadata->imageType == RAW) {
                // The first 12 bytes of each sector are the tag, which raw images don't have, so we just zero them out
                for (int i = 0; i < 12; i++) {
                    sectors[side][sector].data[i] = 0; // Zero out the tag bytes
                }
                // Now copy the 512 bytes of data from our raw data buffer into the sector's data array starting at position 12
                // The offset into the raw data buffer is computed based on the side, and current sector number from the for loop
                uint32_t bufferOffset = sideDataBase[side] + dataSkew[side] + (sector * 512);
                // Use memcpy instead of a loop for speed
                memcpy(&sectors[side][sector].data[12], &rawDataBuffer[bufferOffset], 512);
                // Now set the other fields of our DecodedSonyTwiggySector struct
                // The track field varies depending on whether it's a Twiggy or a Sony
                if (metadata->driveType == Drive400 || metadata->driveType == Drive800) {
                    sectors[side][sector].track = track; // For Sony, the track is just the current track
                } else {
                    // For Twiggy, side 0's track is (45 - current track), side 1's track is just the current track
                    sectors[side][sector].track = (side == 0) ? (45 - track) : track;
                }
                sectors[side][sector].side = side;
                sectors[side][sector].sector = sector;
                // Unlike with DC42 images, the format byte isn't stored anywhere in the raw image, but we took a guess at it when we opened the image
                // So just use whatever our (educated and almost certainly correct) guess was
                sectors[side][sector].format = metadata->header.diskFormat;
                
            }
            else if (metadata->imageType == DC42) {
                // If it's a DC42, then start by copying over the 512 data bytes just like for raw images, but account for the 84-byte header too
                uint32_t bufferOffset = sideDataBase[side] + dataSkew[side] + (sector * 512);
                // Use memcpy instead of a loop for speed
                memcpy(&sectors[side][sector].data[12], &rawDataBuffer[bufferOffset], 512);
                // Now handle the tags if they're present
                if (metadata->tagsPresent) {
                    // If they are, then we need to read the 12-byte tag for this sector
                    // So compute the offset into the raw tag buffer; once again, remember the header skew
                    bufferOffset = sideTagBase[side] + tagSkew[side] + (sector * 12);
                    // And copy the 12 bytes from the raw tag buffer into the start of the sector's data array
                    memcpy(&sectors[side][sector].data[0], &rawTagBuffer[bufferOffset], 12);
                }
                else {
                    // If there aren't any tags, just zero out the first 12 bytes of the sector's data array like for the raw image
                    for (int i = 0; i < 12; i++) {
                        sectors[side][sector].data[i] = 0;
                    }
                }
                // Now set the other fields of our DecodedSonyTwiggySector struct
                // The track field varies depending on whether it's a Twiggy or a Sony
                if (metadata->driveType == Drive400 || metadata->driveType == Drive800) {
                    sectors[side][sector].track = track; // For Sony, the track is just the current track
                } else {
                    // For Twiggy, side 0's track is (45 - current track), side 1's track is just the current track
                    sectors[side][sector].track = (side == 0) ? (45 - track) : track;
                }
                sectors[side][sector].side = side;
                sectors[side][sector].sector = sector;
                // Unlike with raw images, we have the format byte stored in the DC42 header, so no need to do any guesswork there
                // Just pull it straight over
                sectors[side][sector].format = metadata->header.diskFormat;
            }
        }
    }
    // Remember the last track (or carriage position in the case of a Twiggy) we read so that writeSonyTwiggyTrack() can avoid unnecessary reads
    // Or set it to 0xFFFFFFFF if a read error occurred during any of the above code
    lastReadTrack = readSuccess ? track : 0xFFFFFFFF;
    lastReadDrive = metadata->driveIndex; // And remember that it was read for this particular drive
}


// Writes an entire Sony/Twiggy track (both sides if 800K or Twiggy disk) from a DecodedSonyTwiggySector array back into the disk image
__attribute__((optimize("Ofast"))) void writeSonyTwiggyTrack(uint8_t track, File32* disk, DecodedSonyTwiggySector sectors[2][22], DiskImageMetadata* metadata) {
    // This is going to be pretty darn similar to readTrack, but in reverse
    // First up, check to be sure that the track number is within bounds and return if not
    if (metadata->driveType == Drive400 || metadata->driveType == Drive800) {
        // For a Sony drive, the track must be 0-79
        if (track > 79) {
            return;
        }
    } else {
        // For a Twiggy drive, the track (carriage position) must be 0-45
        if (track > 45) {
            return;
        }
    }

    // Next, check to see if the imageType is ARCHIVE; if it is, then just go ahead and return since archive images are read-only
    if (metadata->imageType == ARCHIVE) {
        return;
    }

    // Now, figure out if it's a single-sided or double-sided disk
    uint32_t sides = (metadata->driveType == Drive800 || metadata->driveType == DriveTwiggy) ? 2 : 1;

    // Use our LUT to find the number of sectors in the current track
    // sectorsPerTrack is an array with 2 elements since Twiggy has a different number of sectors per track on each side thanks to the offset heads
    uint32_t sectorsPerTrack[2];
    if (metadata->driveType == DriveTwiggy) {
        // If the drive is a Twiggy, then use the Twiggy LUT to get the number of sectors for each side
        // track represents a carriage position which IS the track for the lower head, but is (45 - the track) for the upper head
        sectorsPerTrack[0] = sectorsPerTrackTwiggy[45 - track];
        sectorsPerTrack[1] = sectorsPerTrackTwiggy[track];
    } else {
        // Sony is easier; just use the same number of sectors for both sides
        sectorsPerTrack[0] = sectorsPerTrackSony[track];
        sectorsPerTrack[1] = sectorsPerTrackSony[track];
    }
    // Now count up the total number of sectors on the disk up to this track for offset calculations later
    // As with sectorsPerTrack, this is a 2-element array to allow for Twiggy weirdness
    uint32_t totalSectorsBeforeTrack[2] = {0, 0};
    // We have to do this differently on Sony vs Twiggy
    // On Sony images, data is stored in track-major, so side 0 track 0, side 1 track 0, side 0 track 1, side 1 track 1, and so on
    // So count up all the sectors on all the previous tracks for BOTH sides to get to the right offset
    if (metadata->driveType == Drive400 || metadata->driveType == Drive800) {
        for (uint32_t i = 0; i < sides; i++) {
            for (uint32_t j = 0; j < track; j++) {
                totalSectorsBeforeTrack[0] += sectorsPerTrackSony[j];
                totalSectorsBeforeTrack[1] += sectorsPerTrackSony[j];
            }
        }
    }
    // Twiggy is in side-major order though, so side 0 track 0, side 0 track 1, ... side 0 track 45, side 1 track 0, and so on
    // So here we count up all the sectors before ours on side 0 to get side 0's offset
    // And then we count up all the sectors before ours on side 1 PLUS all of side 0 to get side 1's offset
    else if (metadata->driveType == DriveTwiggy) {
        // Here's side 0
        for (uint32_t j = 0; j < 45 - track; j++) {
            totalSectorsBeforeTrack[0] += sectorsPerTrackTwiggy[j];
        }
        // And here's side 1
        for (uint32_t j = 0; j < track; j++) {
            totalSectorsBeforeTrack[1] += sectorsPerTrackTwiggy[j];
        }
        // Don't forget to add all of side 0's sectors to side 1's total too, since side 1 comes after side 0 in the image
        // DATA_SIZE_TWIGGY >> 10 is the same as DATA_SIZE_TWIGGY / 2 / 512
        totalSectorsBeforeTrack[1] += DATA_SIZE_TWIGGY >> 10;
    }

    // Now compute the offset to the start of the track's data and tags in the disk image
    // For raw images, the data offset is just the total sectors before this track times 512
    // And there's no tag data at all
    // Once again, we need two skews for the two different sides of the track on a Twiggy
    uint32_t dataSkew[2] = {0, 0}; // Offset into the first sector at which this track's data actually starts
    uint32_t tagSkew[2] = {0, 0};
    // We also need the base addresses of the data and tag areas in our buffer for each side
    uint32_t sideDataBase[2] = {0, 0};
    uint32_t sideTagBase[2] = {0, 0};
    // We also need the absolute SD card sector numbers of the start of the data and tag areas for each side
    uint32_t dataSectorNumber[2] = {0, 0};
    uint32_t tagSectorNumber[2] = {0, 0};
    // As well as the number of SD card sectors that the data and tag areas span for each side
    uint32_t dataSectorCount[2] = {0, 0};
    uint32_t tagSectorCount[2] = {0, 0};
    // And finally, a byte offset into the disk image at which to start writing each side of this track's data
    uint32_t writeOffset[2] = {0, 0};

    // Now set up the data/tag base values based on our image and drive type
    if (metadata->driveType == DriveTwiggy) {
        // On a Twiggy, the data and tag base addresses for side 0 are 0
        // But on side 1, they're 23 and 2 sectors into the buffer, respectively
        // This is because these are the max numbers of sectors that we could possibly read in, when accounting for the potential extra one sector that we might have to read
        sideDataBase[1] = 23 * 512; // 23 sectors * 512 bytes/sector
        sideTagBase[1] = 2 * 512; // 2 sectors * 512 bytes/sector
    } else {
        // For Sony, things make a little more sense
        // We're reading everything sequentially instead of 2 different reads, so no need to make room for the extra sector when doing the offset
        sideDataBase[1] = sectorsPerTrack[0] * 512; // The data for side 1 starts right after the data for side 0
        sideTagBase[1] = sectorsPerTrack[0] * 12; // And the tags for side 1 start right after the tags for side 0
    }

    bool readSuccess = true; // A flag to indicate if any of the reads we're about to do failed

    if (metadata->imageType == RAW) {
        // Raw images have no header, so the track's data starts exactly on a sector boundary and spans a whole number of sectors
        // That means no skew, and no read-modify-write needed either since we overwrite every byte of every sector we touch
        // There are two different cases here though: Sony and Twiggy
        if (metadata->driveType == Drive400 || metadata->driveType == Drive800) {
            // For Sony, we can just write the whole track's data in one go since it's contiguous in the image
            writeOffset[0] = (totalSectorsBeforeTrack[0] * 512);
            dataSectorNumber[0] = totalSectorsBeforeTrack[0];
            dataSectorCount[0] = sectorsPerTrack[0] * sides;
            // And make it the same for both sides of the disk
            writeOffset[1] = writeOffset[0];
            dataSectorNumber[1] = dataSectorNumber[0];
            dataSectorCount[1] = dataSectorCount[0];
        } else {
            // But for Twiggy, we have to write each side separately since the data for each side of a track is non-contiguous
            // Start with side 0 (the upper/rear head)
            writeOffset[0] = (totalSectorsBeforeTrack[0] * 512);
            dataSectorNumber[0] = totalSectorsBeforeTrack[0];
            dataSectorCount[0] = sectorsPerTrack[0];
            // And then side 1 (the lower/front head)
            writeOffset[1] = (totalSectorsBeforeTrack[1] * 512);
            dataSectorNumber[1] = totalSectorsBeforeTrack[1];
            dataSectorCount[1] = sectorsPerTrack[1];
        }
    }
    else if (metadata->imageType == DC42) {
        // For DC42 images, the 84-byte header misaligns everything, so we have to compute a skew and read an extra sector, just like in readTrack
        // There are separate Sony and Twiggy cases here too; let's start with Sony
        if (metadata->driveType == Drive400 || metadata->driveType == Drive800) {
            writeOffset[0] = sizeof(DC42Header) + (totalSectorsBeforeTrack[0] * 512);
            dataSkew[0] = writeOffset[0] & 511;
            dataSectorNumber[0] = writeOffset[0] >> 9;
            dataSectorCount[0] = (dataSkew[0] + (sectorsPerTrack[0] * sides * 512) + 511) >> 9;
            // The problem with raw writes is that we can only write whole sectors at a time, but the track's data doesn't start on a sector boundary
            // This is thanks to the dc42 header in the case of the data, and the header combined with the tags only being 12 bytes each in the case of the tags
            // What this means is that we can't just overwrite a whole SD card sector with our new data because that would clobber the data from other tracks that's partially in that sector
            // So read those sectors in first, and then the copy loop below only overwrites the parts that belong to this track

            // The good news though is that this read isn't really necessary most of the time, since we always read in the current track before writing it back out
            // Which means that the rawDataBuffer already contains the correct data for the sectors that aren't being overwritten
            // This assumption holds as long as readTrack is always called before writeTrack, which it is in the current implementation
            // So we'll just put a check around this readFragmentedSectors call to make sure that the track that was read is the same track that's being written
            // And that the drive that was read is the same drive that's being written
            // The former is currently always the case, and the latter is likely to be the case as well, so we'll skip BOTH of these readFragmentedSectors calls and save heaps of time
            if (lastReadTrack != track || lastReadDrive != metadata->driveIndex) {
                if (!readFragmentedSectors(disk, metadata, dataSectorNumber[0], rawDataBuffer + sideDataBase[0], dataSectorCount[0])) {
                    readSuccess = false;
                }
            }
            // Now do exactly the same thing for the tags if the image has them
            if (metadata->tagsPresent) {
                writeOffset[0] = sizeof(DC42Header) + metadata->header.dataSize + (totalSectorsBeforeTrack[0] * 12);
                tagSkew[0] = writeOffset[0] & 511;
                tagSectorNumber[0] = writeOffset[0] >> 9;
                tagSectorCount[0] = (tagSkew[0] + (sectorsPerTrack[0] * sides * 12) + 511) >> 9;
                // Same as above, we only need to read the tags if the last read track is not the same as the current track
                // Or if the last read drive isn't the same as this drive
                if (lastReadTrack != track || lastReadDrive != metadata->driveIndex) {
                    if (!readFragmentedSectors(disk, metadata, tagSectorNumber[0], rawTagBuffer + sideTagBase[0], tagSectorCount[0])) {
                        readSuccess = false;
                    }
                }
            }
            // Just to be safe, make sure all our offsets and skews for side 1 are the same as side 0 since this is a Sony image
            writeOffset[1] = writeOffset[0];
            dataSkew[1] = dataSkew[0];
            tagSkew[1] = tagSkew[0];
            tagSectorCount[1] = tagSectorCount[0];
            dataSectorNumber[1] = dataSectorNumber[0];
            dataSectorCount[1] = dataSectorCount[0];
        } else {
            // Now onto the Twiggy case; it's basically all of that over again except we have to do it twice, once for each side
            // Start here with side 0 (the upper/rear head)
            writeOffset[0] = sizeof(DC42Header) + (totalSectorsBeforeTrack[0] * 512);
            dataSkew[0] = writeOffset[0] & 511;
            dataSectorNumber[0] = writeOffset[0] >> 9;
            dataSectorCount[0] = (dataSkew[0] + (sectorsPerTrack[0] * 512) + 511) >> 9;
            if (lastReadTrack != track || lastReadDrive != metadata->driveIndex) {
                if (!readFragmentedSectors(disk, metadata, dataSectorNumber[0], rawDataBuffer + sideDataBase[0], dataSectorCount[0])) {
                    readSuccess = false;
                }
            }
            if (metadata->tagsPresent) {
                writeOffset[0] = sizeof(DC42Header) + metadata->header.dataSize + (totalSectorsBeforeTrack[0] * 12);
                tagSkew[0] = writeOffset[0] & 511;
                tagSectorNumber[0] = writeOffset[0] >> 9;
                tagSectorCount[0] = (tagSkew[0] + (sectorsPerTrack[0] * 12) + 511) >> 9;
                if (lastReadTrack != track || lastReadDrive != metadata->driveIndex) {
                    if (!readFragmentedSectors(disk, metadata, tagSectorNumber[0], rawTagBuffer + sideTagBase[0], tagSectorCount[0])) {
                        readSuccess = false;
                    }
                }
            }
            // And now do side 1 (the lower/front head)
            writeOffset[1] = sizeof(DC42Header) + (totalSectorsBeforeTrack[1] * 512);
            dataSkew[1] = writeOffset[1] & 511;
            dataSectorNumber[1] = writeOffset[1] >> 9;
            dataSectorCount[1] = (dataSkew[1] + (sectorsPerTrack[1] * 512) + 511) >> 9;
            if (lastReadTrack != track || lastReadDrive != metadata->driveIndex) {
                if (!readFragmentedSectors(disk, metadata, dataSectorNumber[1], rawDataBuffer + sideDataBase[1], dataSectorCount[1])) {
                    readSuccess = false;
                }
            }
            if (metadata->tagsPresent) {
                writeOffset[1] = sizeof(DC42Header) + metadata->header.dataSize + (totalSectorsBeforeTrack[1] * 12);
                tagSkew[1] = writeOffset[1] & 511;
                tagSectorNumber[1] = writeOffset[1] >> 9;
                tagSectorCount[1] = (tagSkew[1] + (sectorsPerTrack[1] * 12) + 511) >> 9;
                if (lastReadTrack != track || lastReadDrive != metadata->driveIndex) {
                    if (!readFragmentedSectors(disk, metadata, tagSectorNumber[1], rawTagBuffer + sideTagBase[1], tagSectorCount[1])) {
                        readSuccess = false;
                    }
                }
            }
        }
    }

    // Now that the buffers hold the surrounding sectors, we can grab all the sector data and overlay it into the rawDataBuffer
    // And put the tags in the rawTagBuffer if applicable
    for (uint32_t side = 0; side < sides; side++) {
        for (uint32_t sector = 0; sector < sectorsPerTrack[side]; sector++) {
            // First, let's update the diskFormat byte in the DC42 header info to match the format byte of this sector
            // This assumes that all sectors on the disk have the same format byte, but that's a very reasonable assumption
            // Most likely, it'll be the same format byte we read when we opened the image, but there's a chance the host formatted the disk differently while in use
            // This is a bit inefficient since we're doing it for every sector, but there are only 44 sectors max per track in the Twiggy worst case
            // And really less than that because that assumes that both sides have 22 sectors, which is impossible given the offset heads
            // It's a bit more nuanced than just blindly writing the format byte from every sector though
            // Because what if the user has an 800K disk and they formatted it to be single-sided? Then the format byte for side 0 will be 0x02, but side 1 will be 0x22 left over from the 800K format
            // So the 0x22 from side 1 will overwrite the 0x02 from side 0, and the disk will be marked as double-sided when it's actually single-sided
            // We also need to make sure that a 400K disk can't be accidentally formatted as 800K, so force the format byte to be 0x02 for 400K disks so that even if it gets formatted as 800K, the host disregards the extra side
            // We don't want to do that for 800K though because it's perfectly valid to format an 800K disk as 400K, which is where the "don't read the format byte from side 1" thing comes from
            // Also note that we only do this for DC42 images; we always want a raw image's format byte to track its filesize, since if they ever diverge, we have no way of remembering what the original one was
            if (side == 0 && metadata->imageType == DC42) {
                // Do exactly what I just said; only copy format bytes from side 0, and on 400K, force it to be 0x02
                metadata->header.diskFormat = (metadata->driveType == Drive400) ? (sectors[0][sector].format & ~0x20) : sectors[side][sector].format;
            }
            // Now copy the sector data into the raw data buffer
            // Again, handle raw and DC42 images differently
            if (metadata->imageType == RAW) {
                // Compute the offset the same way as in readTrack
                uint32_t bufferOffset = sideDataBase[side] + dataSkew[side] + (sector * 512);
                // And copy the 512 bytes of data from the sector's data array starting at position 12 into our raw data buffer
                memcpy(&rawDataBuffer[bufferOffset], &sectors[side][sector].data[12], 512);
                // For raw images, we don't have any tags to write, so we can skip that part
            }
            // If it's not raw, it must be DC42
            else if (metadata->imageType == DC42) {
                // Start by finding the data offset just like before
                uint32_t bufferOffset = sideDataBase[side] + dataSkew[side] + (sector * 512);
                // And copy over the 512 bytes of sector data
                memcpy(&rawDataBuffer[bufferOffset], &sectors[side][sector].data[12], 512);
                // Now handle the tags if the image supports them
                if (metadata->tagsPresent) {
                    // If the DC42 image supports tags, compute the offset to the tag the same way as in readTrack
                    bufferOffset = sideTagBase[side] + tagSkew[side] + (sector * 12);
                    // And copy the 12-byte tag from the start of the sector's data array into our raw tag buffer
                    memcpy(&rawTagBuffer[bufferOffset], &sectors[side][sector].data[0], 12);
                    // And we're done; no need to handle the "no tags" case since we don't have to write anything then
                }
            }
        }
    }

    // One more thing, when we're in Twiggy mode, carriage position 0 side 0 and carriage position 0 side 1 actually share part of the same SD sector
    // So this means that upper head track 45 and lower head track 0 share the same sector, and we have to be careful not to clobber one with the other
    // As-is right now, side 0 gets written first and then side 1, so the data for side 0 that's in the shared sector will be overwritten
    // The solution here is to detect this and merge the data together before the write
    if (metadata->driveType == DriveTwiggy) {
        // Only do this for Twiggy of course
        if (dataSectorNumber[0] + dataSectorCount[0] > dataSectorNumber[1]) {
            // If we end up here, then the data for side 0 and side 1 overlap
            // So merge them with memcpy
            memcpy(&rawDataBuffer[sideDataBase[1]], &rawDataBuffer[sideDataBase[0] + (dataSectorCount[0] - 1) * 512], dataSkew[1]);
            // And then decrement dataSectorCount[0] so that only side 1 writes the sector
            dataSectorCount[0]--;
        }
        // Do the same thing for the tags too
        if (metadata->tagsPresent && tagSectorNumber[0] + tagSectorCount[0] > tagSectorNumber[1]) {
            memcpy(&rawTagBuffer[sideTagBase[1]], &rawTagBuffer[sideTagBase[0] + (tagSectorCount[0] - 1) * 512], tagSkew[1]);
            tagSectorCount[0]--;
        }
        // Another thing I discovered later on is that carriage position 45 side 1 shares a sector with the start of the tag data
        // So we need to do something similar to the above for that case too
        // Only do it if the image has tags though
        if (metadata->tagsPresent && (dataSectorNumber[1] + dataSectorCount[1] > tagSectorNumber[0])) {
            // tagSkew[0] contains how many bytes of the shared sector are used by the data area
            // So copy that much data from the end of the side 1 data buffer into the tag buffer
            memcpy(&rawTagBuffer[sideTagBase[0]], &rawDataBuffer[sideDataBase[1] + (dataSectorCount[1] - 1) * 512], tagSkew[0]);
            // And then decrement dataSectorCount[1] so that only the tag write writes the sector
            dataSectorCount[1]--;
        }
    }

    // Now that we've got all the data and tags in our raw buffers, we can write them back to the disk image
    // All of the offset math was done earlier, so all we need to do now is just send out the data
    // For a Sony, this will be just one write each for the data and tags, but for a Twiggy, it'll be two each
    // Before we do this though, we need to make sure that the reads from up above succeeded
    if (!readSuccess) {
        // If not, then set lastReadTrack to 0xFFFFFFFF and return without writing
        lastReadTrack = 0xFFFFFFFF;
        return;
    }
    // Otherwise, proceed with the write, starting with the Sony case
    if (metadata->driveType == Drive400 || metadata->driveType == Drive800) {
        // Write out the data for both sides
        writeFragmentedSectors(disk, metadata, dataSectorNumber[0], rawDataBuffer + sideDataBase[0], dataSectorCount[0]);
        // And write the tags too if this image has them
        if (tagSectorCount[0] > 0) {
            writeFragmentedSectors(disk, metadata, tagSectorNumber[0], rawTagBuffer + sideTagBase[0], tagSectorCount[0]);
        }
    } else {
        // And now the Twiggy case, starting with data side 0
        writeFragmentedSectors(disk, metadata, dataSectorNumber[0], rawDataBuffer + sideDataBase[0], dataSectorCount[0]);
        // And data side 1
        writeFragmentedSectors(disk, metadata, dataSectorNumber[1], rawDataBuffer + sideDataBase[1], dataSectorCount[1]);
        // Now do the tags if applicable, starting with side 0
        if (tagSectorCount[0] > 0) {
            writeFragmentedSectors(disk, metadata, tagSectorNumber[0], rawTagBuffer + sideTagBase[0], tagSectorCount[0]);
        }
        // And side 1
        if (tagSectorCount[1] > 0) {
            writeFragmentedSectors(disk, metadata, tagSectorNumber[1], rawTagBuffer + sideTagBase[1], tagSectorCount[1]);
        }
    }

    // Finally, now that we're done, update lastReadTrack to reflect the fact that we just read a bunch of stuff from the image
    lastReadTrack = track;
}

// Reads an entire Disk II track from the disk image into a flat uint8_t array; works for 6-and-2 and 5-and-3 raw encoding as well as WOZ
// Returns true if the read succeeds, or false if the track is out of bounds
// This function unwravels all the ProDOS/DOS order nonsense and returns the data in physical sector order
// Note that we don't split things up by sector here like with Sony/Twiggy since I'm trying a different approach for Disk II emulation to see what's easier
__attribute__((optimize("Ofast"))) bool readDiskIITrack(uint8_t track, File32* disk, uint8_t* trackBuffer, DiskImageMetadata* metadata) {
    // This is going to be a lot simpler than the Sony/Twiggy readTrack function since we don't have to worry about sides or tags or anything like that
    // Start by figuring out if this is a 5-and-3, 6-and-2, NIB, or WOZ disk image based on the image type
    if (metadata->imageType == RAW_PO || metadata->imageType == RAW_DO) {
        // If it's a 6-and-2 image, then things are really easy because everything's a multiple of 512 bytes and we can just read the data directly
        // But start by making sure that the requested track is within bounds
        // A standard disk has 35 tracks, but I want to possibly support nonstandard disks in the future, so make the track number check dynamic based on the image size
        if (track >= (metadata->partitionSize / (16 * 256))) {
            return false;
        }
        // Read the whole track into a temp buffer; just reuse rawDataBuffer since it's not used for anything else on this path
        // Make sure to add partitionStart as an offset to the read so that we read from the right place in the image if it has a header
        readFragmentedBytes(disk, metadata, metadata->partitionStart + (track * 16 * 256), rawDataBuffer, 16 * 256);
        // Now rearrange the data into physical sector order and copy it into the trackBuffer
        // The way we do this differs between ProDOS and DOS order, so check which one we're dealing with
        if (metadata->imageType == RAW_PO) {
            // If it's ProDOS order, then iterate through the 16 physical sectors and use the prodosPhysicalToLogical LUT to find the logical sector number for each physical sector
            for (uint32_t i = 0; i < 16; i++) {
                uint32_t logicalSector = prodosPhysicalToLogical[i];
                memcpy(&trackBuffer[i * 256], &rawDataBuffer[logicalSector * 256], 256);
            }
        } else {
            // Same deal with DOS order, just with the dosPhysicalToLogical LUT instead
            for (uint32_t i = 0; i < 16; i++) {
                uint32_t logicalSector = dosPhysicalToLogical[i];
                memcpy(&trackBuffer[i * 256], &rawDataBuffer[logicalSector * 256], 256);
            }
        }
    } else if (metadata->imageType == RAW_5and3) {
        // 5-and-3 works the same way as 6-and-2, but with 13 sectors instead of 16 and a different LUT
        // Do the same dynamic bounds check as above, but with 13 sectors instead of 16
        if (track >= (metadata->partitionSize / (13 * 256))) {
            return false;
        }
        // And then read all the sectors in, accounting for the partitionStart offset as we did above
        readFragmentedBytes(disk, metadata, metadata->partitionStart + (track * 13 * 256), rawDataBuffer, 13 * 256);
        // And then rearrange the data into physical order just like we did with 6-and-2, but using a different LUT
        // The 5-and-3 mapping is actually 1:1, so the LUT doesn't do anything, but I wanted a LUT for consistency with the other 2 mappings
        for (uint32_t i = 0; i < 13; i++) {
            uint32_t logicalSector = dosPhysicalToLogical5and3[i];
            memcpy(&trackBuffer[i * 256], &rawDataBuffer[logicalSector * 256], 256);
        }
    } else if (metadata->imageType == NIB) {
        // NIB is pretty simple; start with a bounds check to make sure the track is within the image
        if (track * NIB_TRACK_SIZE_BYTES >= metadata->partitionSize) {
            return false;
        }
        // If that checks out, then read the whole track into the rawDataBuffer
        if (!readFragmentedBytes(disk, metadata, metadata->partitionStart + (track * NIB_TRACK_SIZE_BYTES), rawDataBuffer, NIB_TRACK_SIZE_BYTES)) {
            return false;
        }
        // Now we need to expand the NIB data into actual track data; go read expandNIBTrack in GCRLib.cpp for an explanation of why this is needed
        expandNIBTrack(rawDataBuffer, trackBuffer, metadata); // This sticks the expanded data straight into the trackBuffer, so we're done now
        return true;
    } else if (metadata->imageType == WOZ) {
        // For WOZ, things are actually simpler than you may think since we deal in raw data all the way through
        // When calling this function in WOZ mode, track actually contains a quarter-track number, and trackBuffer is actually a raw flux buffer, not a sector buffer
        // So all we need to do is find the flux data for the requested quarter-track and copy it into the trackBuffer
        // Start by checking that the requested quarter-track is within bounds; WOZ supports up to 160 quarter-tracks
        if (track >= 160) {
            // If we're out of bounds, then fill the track buffer with all 0's so that the interface core fills it with weak bits
            memset(trackBuffer, 0, DISK_II_TRACK_CELLS >> 3);
            return true;
        }
        // If we're in bounds, then we have real data to send, so figure out what it is
        // We have to use the WOZ TMAP and TRKS structures for this
        // The TMAP is already in RAM, so first check it to figure out which TRKS entry it corresponds to
        uint8_t trksIndex = metadata->wozTmap[track];
        // If the trksIndex is 0xFF, then this quarter-track is unformatted, so fill the trackBuffer with zeros (weak bits) and return
        if (trksIndex == 0xFF) {
            memset(trackBuffer, 0, DISK_II_TRACK_CELLS >> 3);
            return true;
        }
        // Otherwise, we have a valid TRKS entry, so use it to find where the flux data for this quarter-track is in the WOZ image
        // This differs between WOZ1 and WOZ2+ given how different the TRKS structures are; let's start with WOZ2+
        if (metadata->wozVersion >= 2) {
            // This means that we need to read the sector containing this TRKS entry into RAM first; it's in sector (256 + 8 * trksIndex) >> 9
            if (!readFragmentedSectors(disk, metadata, (256 + 8 * trksIndex) >> 9, rawDataBuffer, 1)) {
                return false;
            }
            // Now we can get a pointer to the TRKS entry in the rawDataBuffer; the particular one we want is at offset (256 + 8 * trksIndex) & 511
            WozTrackEntry* trksEntry = (WozTrackEntry*)&rawDataBuffer[(256 + 8 * trksIndex) & 511];
            // The flux data is stored at trksEntry->startBlock and its length is trksEntry->blockCount, so read that straight into the trackBuffer
            if (!readFragmentedSectors(disk, metadata, trksEntry->startBlock, trackBuffer, trksEntry->blockCount)) {
                return false;
            }
            // And I think that's all we need to do
        } else {
            // WOZ1 is a bit easier because the TRKS entry IS the flux data
            // Here, each TRKS entry is 6656 bytes long, so this quarter-track's TRKS entry is at 256 + (6656 * trksIndex)
            // Notice that we stick it into the trackBuffer directly, even with the metadata that comes on the end
            // That ends up being fine because, as long as we set the wrap point correctly, the interface core will completely ignore those
            if (!readFragmentedBytes(disk, metadata, 256 + (6656 * trksIndex), trackBuffer, 6656)) {
                return false;
            }
        }
    } else {
        // If it's not any of those image types, then we don't know how to read it, so return false
        return false;
    }
    return true;
}

// Writes an entire disk II track from a flat uint8_t array back into the disk image; works for both 6-and-2 and 5-and-3 encoding
// Pass the function the data in physical sector order; it'll do the ProDOS/DOS order conversion automatically
__attribute__((optimize("Ofast"))) void writeDiskIITrack(uint8_t track, File32* disk, uint8_t* trackBuffer, DiskImageMetadata* metadata) {
    // Start by checking the readOnly flag in the metadata; if the disk is write-protected, then we don't want to do anything
    if (metadata->readOnly) {
        return;
    }
    // If we do in fact have write permissions, then this is just readDiskIITrack in reverse, so start by checking the image type, beginning with the raw variants
    if (metadata->imageType == RAW_PO || metadata->imageType == RAW_DO) {
        // As with reading, 6-and-2 is easier since everything's aligned to the SD card's 512-byte sectors
        // Do the bounds check first
        if (track >= (metadata->partitionSize / (16 * 256))) {
            return;
        }
        // And then take the data from the trackBuffer and rearrange it into a temp buffer in logical order
        // Which of course depends on whether it's a ProDOS or DOS order image
        if (metadata->imageType == RAW_PO) {
            // First do ProDOS order
            for (uint32_t i = 0; i < 16; i++) {
                // Iterate through all the sectors and copy each physical sector to its corresponding logical sector in the temp buffer (rawDataBuffer)
                uint32_t logicalSector = prodosPhysicalToLogical[i];
                memcpy(&rawDataBuffer[logicalSector * 256], &trackBuffer[i * 256], 256);
            }
        } else {
            // And now do DOS order; it's identical except we use the other LUT
            for (uint32_t i = 0; i < 16; i++) {
                uint32_t logicalSector = dosPhysicalToLogical[i];
                memcpy(&rawDataBuffer[logicalSector * 256], &trackBuffer[i * 256], 256);
            }
        }
        // Once we're done with the sector mapping, write the rawDataBuffer out to the SD card
        // Account for the partitionStart offset in case the image has a header
        writeFragmentedBytes(disk, metadata, metadata->partitionStart + (track * 16 * 256), rawDataBuffer, 16 * 256);
    } else if (metadata->imageType == RAW_5and3) {
        // For 5-and-3 images, start by doing the bounds check
        if (track >= (metadata->partitionSize / (13 * 256))) {
            return;
        }
        // Now we can copy the data from the trackBuffer into the rawDataBuffer in logical order
        for (uint32_t i = 0; i < 13; i++) {
            uint32_t logicalSector = dosPhysicalToLogical5and3[i];
            memcpy(&rawDataBuffer[logicalSector * 256], &trackBuffer[i * 256], 256);
        }
        // And finally, write the rawDataBuffer back to the SD card, accounting for the partitionStart offset once again
        writeFragmentedBytes(disk, metadata, metadata->partitionStart + (track * 13 * 256), rawDataBuffer, 13 * 256);
    } else if (metadata->imageType == NIB) {
        // For NIB, we need to begin with the same bounds check as in readDiskIITrack
        if (track * NIB_TRACK_SIZE_BYTES >= metadata->partitionSize) {
            return;
        }
        // If that's all good to go, then take the track data from the trackBuffer and compress it into a NIB track in the rawDataBuffer
        // Read the comments in compressNIBTrack in GCRLib.cpp for an explanation of why this is needed
        uint32_t nibTrackSize = compressNIBTrack(rawDataBuffer, trackBuffer, metadata->disk2TrackBitCounts[track]);
        // A NIB track is always NIB_TRACK_SIZE_BYTES long, but compressNIBTrack's return value may be less than that if there isn't that much flux data in the track
        // So we should pad the rest of the space with 0's to make sure there isn't any stale data left over in the buffer that gets written back to the track in the image
        memset(&rawDataBuffer[nibTrackSize], 0, NIB_TRACK_SIZE_BYTES - nibTrackSize);
        // Now that the data is in the proper format in rawDataBuffer, write it out to the SD card
        if (!writeFragmentedBytes(disk, metadata, metadata->partitionStart + (track * NIB_TRACK_SIZE_BYTES), rawDataBuffer, NIB_TRACK_SIZE_BYTES)) {
            return;
        }
        // And one more thing before we get out of here: we need to update the track size in disk2TrackBitCounts
        // Given that the track has been rewritten, there's a solid chance that the number of bits in the trach has changed
        // Luckily, this is easy; just call expandNIBTrack, discard the expanded data, and store the return value in disk2TrackBitCounts
        metadata->disk2TrackBitCounts[track] = expandNIBTrack(rawDataBuffer, rawDataBuffer + NIB_TRACK_SIZE_BYTES, metadata);
    } else if (metadata->imageType == WOZ) {
        // And now it's time for WOZ
        // As with reads, in WOZ mode, track actually contains a quarter-track number, and trackBuffer is actually a raw flux buffer, not a sector buffer
        // Start by checking that the requested quarter-track is within bounds
        if (track >= 160) {
            // Here, if we're out of bounds, there's nothing to do, so return; it's not like a read where we fill the buffer with weak bits
            return;
        }
        // If we're in bounds, then we have an actual write to do
        // Once again, index into the TMAP with the quarter-track number to get the TRKS entry for this quarter-track
        // Start with the TMAP in RAM
        uint8_t trksIndex = metadata->wozTmap[track];
        // If the trksIndex is 0xFF, then this quarter-track is unformatted, and there's nowhere to write the data
        // If we were a full-fledged WOZ editor running with no time constraints, we'd update the TMAP and TRKS to add a new track entry
        // This would require expanding the filesize, moving any WRIT/META blocks that come after the track data, and updating the TRKS block size
        // But we don't have the time/resources for that, so instead we just refuse the write and return
        // This might sound bad, but no other emulator supports this either, not even Floppy Emu
        // In fact, our WOZ emulation already supports more than most other WOZ-compatible emulators do, so I don't feel too bad about this
        // And most images have all the tracks mapped in the TMAP anyway, so this is a really rare case
        if (trksIndex == 0xFF) {
            return;
        }

        // Otherwise, we have a valid TRKS entry, so use it to find where the flux data for this quarter-track is in the WOZ image
        // This differs between WOZ1 and WOZ2+ given how different the TRKS structures are; let's start with WOZ2+
        if (metadata->wozVersion >= 2) {
            // This means that we need to read the sector containing this TRKS entry into RAM first; it's in sector (256 + 8 * trksIndex) >> 9
            if (!readFragmentedSectors(disk, metadata, (256 + 8 * trksIndex) >> 9, rawDataBuffer, 1)) {
                // If our read of the TRKS entry fails, then return so that we don't interpret whatever garbage is in the data buffer as a valid TRKS entry
                return;
            }
            // Now we can get a pointer to the TRKS entry in the rawDataBuffer; the particular one we want is at offset (256 + 8 * trksIndex) & 511
            WozTrackEntry* trksEntry = (WozTrackEntry*)&rawDataBuffer[(256 + 8 * trksIndex) & 511];
            // The flux data is stored at trksEntry->startBlock and its length is trksEntry->blockCount, so write that much of of data from the trackBuffer back to the image
            writeFragmentedSectors(disk, metadata, trksEntry->startBlock, trackBuffer, trksEntry->blockCount);
        } else {
            // WOZ1 is a bit easier because the TRKS entry IS the flux data
            // Here, each TRKS entry is 6656 bytes long, so this quarter-track's TRKS entry is at 256 + (6656 * trksIndex)
            // Notice that we only overwrite the first 6646 bytes of the TRKS entry, leaving the last 10 bytes (the metadata) intact
            writeFragmentedBytes(disk, metadata, 256 + (6656 * trksIndex), trackBuffer, 6646);
        }
    }
}

// Reads a 512-byte LBA sector from the disk image into a buffer, used for DCD (HD20) and SmartPort emulation
// Returns true if the read was successful, false if it's out of bounds
__attribute__((optimize("Ofast"))) bool readLBA(uint32_t lba, File32* disk, uint8_t* buffer, DiskImageMetadata* metadata) {
    // This is insanely simple compared to the other functions since we don't have to worry about tracks, sides, or sectors at all
    // There's also no DC42 header, and we don't need to worry about tags, so we just do a direct read
    // Start by checking to be sure that the LBA is within the bounds of the disk image
    if (lba >= (metadata->partitionSize >> 9)) {
        // And return false if we're out of bounds
        return false;
    }

    // If that check passes, read the sector into the buffer and return true
    // Make sure to add the partitionStart as an offset so that we read from the correct partition instead of the start of the image in APM/2MG mode
    return readFragmentedBytes(disk, metadata, metadata->partitionStart + (lba << 9), buffer, 512);
}

// Writes a 512-byte LBA sector from a buffer back into the disk image; also for DCD/SmartPort
// Returns true if the write was successful, false if it's out of bounds
__attribute__((optimize("Ofast"))) bool writeLBA(uint32_t lba, File32* disk, uint8_t* buffer, DiskImageMetadata* metadata) {
    // The write is pretty much the same as readLBA; start with the bounds check
    if (lba >= (metadata->partitionSize >> 9)) {
        return false;
    }

    // One other check for writes though: if the image is read-only, then we need to reject the write and return false
    if (metadata->readOnly) {
        return false;
    }

    // And then do the write
    return writeFragmentedBytes(disk, metadata, metadata->partitionStart + (lba << 9), buffer, 512);
}

// Closes the disk image file, making sure to update the DC42 header if needed/applicable
void closeImage(File32* disk, DiskImageMetadata* metadata) {
    // First and foremost, make sure that the disk image we want to close is actually open to begin with
    if (!disk->isOpen()) {
        return; // If not, then just return without doing anything
    }
    // closeImage clobbers the rawDataBuffer, so set lastReadTrack to an invalid value so that writeSonyTwiggyTrack() will read the data sectors again
    lastReadTrack = 0xFFFFFFFF;
    lastReadDrive = metadata->driveIndex; // And set lastReadDrive to the current drive
    // If it's a DC42 image, we need to update the header before closing
    // Only do this if we're in Sony or Twiggy mode though; it's impossible to have a DC42 DCD, SmartPort, or Apple II image
    if (metadata->imageType == DC42 && (configSettings.emulMode == ModeSonyMac || configSettings.emulMode == ModeSonyLisa || configSettings.emulMode == ModeTwiggy)) {
        // All we need to do here is update the data and tag checksums in the DC42 header
        uint32_t dataChecksum = calcDataChecksum(disk, metadata);
        uint32_t tagChecksum = calcTagChecksum(disk, metadata);
        
        // Now that we've computed both checksums, update the DC42 header struct
        metadata->header.dataChecksum = dataChecksum;
        metadata->header.tagChecksum = tagChecksum;

        // Swap the byte order of the header back to big-endian for writing to the file
        metadata->header.dataSize = __builtin_bswap32(metadata->header.dataSize);
        metadata->header.tagSize = __builtin_bswap32(metadata->header.tagSize);
        metadata->header.dataChecksum = __builtin_bswap32(metadata->header.dataChecksum);
        metadata->header.tagChecksum = __builtin_bswap32(metadata->header.tagChecksum);
        metadata->header.dc42Magic = __builtin_bswap16(metadata->header.dc42Magic);

        // Given that we're doing raw writes, we have to write a whole sector at a time, not just the 84 bytes of the header
        // So we need to read in the first sector from the SD card, update the header, and then write it back out
        // Might as well just reuse the rawDataBuffer for this
        if (readFragmentedSectors(disk, metadata, 0, rawDataBuffer, 1)) {
            // Read the first sector, and then only proceed if the read was successful
            // If it wasn't, then we don't want to clobber the first sector with garbage, so just skip the write and leave the DC42 header alone
            memcpy(rawDataBuffer, &metadata->header, sizeof(DC42Header)); // Copy the updated header into the start of the buffer
            writeFragmentedSectors(disk, metadata, 0, rawDataBuffer, 1); // And then write it back out again
        }
    }
    // If it's a WOZ image, we need to update the CRCs in the header before closing
    // Only bother doing this if the image is actually writable; a read-only image doesn't need to have its CRCs updated
    else if (metadata->imageType == WOZ && !metadata->readOnly) {
        // This works just like how we computed the CRCs when we opened the image, except now we're writing them back to the file
        uint32_t newCRC = 0;
        // This flag will be set to false if any of the upcoming sector reads fail
        bool readSuccess = true;
        // Remember that the CRC starts counting after the 12-byte WOZ header, and goes all the way to the end of the file
        // Do that first block separately since it has the 12-byte rule
        if (!readFragmentedSectors(disk, metadata, 0, rawDataBuffer, 1)) {
            readSuccess = false;
        }
        newCRC = esp_rom_crc32_le(newCRC, rawDataBuffer + 12, 512 - 12);
        // Now do the rest of the file in 23K chunks; 23K is the size of the rawDataBuffer, and we might as well use all of it
        uint32_t fullSectorCount = metadata->imageSize >> 9; // This is the total number of 512-byte sectors in the image
        uint32_t currentSector = 1; // Start at sector 1 since we already did sector 0 above
        while (currentSector < fullSectorCount) {
            // The number of sectors we need to read is either 46 (23K) or the number of sectors left in the image, whichever is smaller
            uint32_t sectorsToRead = min((uint32_t)46, fullSectorCount - currentSector);
            // Read them all from the image
            if (!readFragmentedSectors(disk, metadata, currentSector, rawDataBuffer, sectorsToRead)) {
                readSuccess = false;
            }
            newCRC = esp_rom_crc32_le(newCRC, rawDataBuffer, sectorsToRead * 512); // Compute the CRC across them all
            currentSector += sectorsToRead; // And move the current sector index forward by the number of sectors we just read
        }
        // That accounted for all of the FULL sectors, but there may be a final sector that isn't fully used
        if (metadata->imageSize & 511) {
            // If so, then read that final sector
            if (!readFragmentedSectors(disk, metadata, fullSectorCount, rawDataBuffer, 1)) {
                readSuccess = false;
            }
            // And compute the CRC across just the used portion of it
            newCRC = esp_rom_crc32_le(newCRC, rawDataBuffer, metadata->imageSize & 511);
        }
        // And finally, write the CRC back to the header in positions 8-11
        // So obviously we first need to read in the current header
        if (!readFragmentedSectors(disk, metadata, 0, rawDataBuffer, 1)) {
            readSuccess = false;
        }
        memcpy(&rawDataBuffer[8], &newCRC, sizeof(uint32_t));
        // And then write it back out, but only actually do the write if all of the reads from above were successful
        if (readSuccess) {
            writeFragmentedSectors(disk, metadata, 0, rawDataBuffer, 1);
        }
    }
    // And now actually close the image file, mark the disk as ejected, and clear the read-only flag; this is literally all we do here if it's a raw image
    metadata->diskInserted = false;
    metadata->readOnly = false;
    disk->close();
}