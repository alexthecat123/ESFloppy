#include <Arduino.h>
#include "fsFrag.h"
#include "SdFat.h"
#include "types.h"

// Source file for ESFloppy's filesystem fragmentation manager

// This file allows us to read and write files on the SD card using readSectors/writeSectors instead of the FS, while still being able to use fragmented files
// Without this code, readSectors and writeSectors would only work on contiguous files, which is incredibly annoying
// And switching to plain old read and write is way too slow since they go through the FAT on every read/write op, often doubling the operation time
// So how can we fix this? Well, what if we just read the FAT ourselves once when we open the file, and use it to figure out where each fragment starts?
// Then we store the physical starting sector number of each fragment in an array, and then we just offset readSectors/writeSectors by the proper fragment's address
// That's only a few hundred extra clock cycles at runtime (1us or less), which is nothing compared to the ms that the read will end up taking anyway
// And the FAT read at file open time is only a few dozen ms at most, so it's not a big deal either

// The global SD card objects that we use across several files
extern SdCard* card;
extern SdFat32 SDCard;

// This function reads the FAT for a given file and stores the starting sector of each fragment in the fragTable of the given metadata struct
// It returns true if it succeeded, or false if the file is so fragmented that it didn't fit in the table (more than MAX_IMAGE_FRAGMENTS fragments)
bool readFileFragments(File32* file, DiskImageMetadata* metadata) {
    // Start by clearing the fragTable to all zeros so we don't have any leftover data from a previous file
    memset(metadata->fragTable, 0, sizeof(metadata->fragTable));
    // Now we need to figure out what the first cluster of the file is
    // The FAT works in terms of clusters, not sectors, so that's why we need to do this
    // Start by getting the number of sectors per cluster
    uint32_t sectorsPerCluster = SDCard.sectorsPerCluster();
    // And the total number of clusters in the file, rounded up of course
    uint32_t totalClusters = (file->fileSize() + (sectorsPerCluster * 512) - 1) / (sectorsPerCluster * 512);
    // And finally the first cluster of the file
    // If firstSector() returns 0, then the file is empty, so we can just return false immediately since there are no fragments to read
    if (file->firstSector() == 0) {
        return false;
    }
    // Otherwise, firstSector returns the absolute sector number of the first sector of the file, so we need to remove the offset of the data start area from that
    uint32_t firstCluster = ((file->firstSector() - SDCard.dataStartSector()) >> SDCard.sectorsPerClusterShift()) + 2;
    // Now we can iterate through the clusters of the file and store the starting sector of each fragment in the fragTable
    // We know we've found a fragment if the next cluster in the chain isn't 1 greater than the current one
    uint32_t currentCluster = firstCluster;
    uint32_t nextCluster = firstCluster;
    // Before we do any iteration, we know that all files have at least one fragment, so record that fragment in the fragTable right now
    metadata->fragTable[0].startSector = file->firstSector(); // The first fragment starts at the first sector of the file
    metadata->fragTable[0].fileSector = 0; // And it's obviously at file sector 0
    uint32_t currentFragment = 1; // The index of the current fragment in the fragTable; we start at 1 since we just filled 0
    Serial.printf("File has %u clusters, starting at cluster %u, and cluster size is %u sectors.\n", totalClusters, firstCluster, sectorsPerCluster);
    for (uint32_t i = 0; i < totalClusters; i++) {
        // First, get the cluster number of the one after the current one in the chain using dbgFat
        int8_t fatResult = SDCard.dbgFat(currentCluster, &nextCluster);
        // If dbgFat returns a negative value, then something went wrong, so return false
        if (fatResult < 0) {
            return false;
        } else if (fatResult == 0) {
            // If dbgFat returns 0, then we've reached the end of the cluster chain
            // So return true if we made it through all the clusters, or false if we haven't yet reached the end of the file
            Serial.printf("\n\nFile has %u fragments. Final fragTable:\n", currentFragment);
            for(uint32_t i = 0; i < currentFragment; i++) {
                Serial.printf("Fragment %u: Start sector = %u, File sector = %u\n", i, metadata->fragTable[i].startSector, metadata->fragTable[i].fileSector);
            }
            return (i == totalClusters - 1);
        }
        // Otherwise, a positive value means that we succeeded in getting the next cluster, so compare its value to the current one
        if (nextCluster != currentCluster + 1) {
            // If the next cluster isn't 1 greater than the current one, then we found a new fragment
            // If the fragTable is full, then we can't store any more fragments, so return false
            if (currentFragment >= MAX_IMAGE_FRAGMENTS) {
                return false;
            }
            // Otherwise, there's still room, so store the starting SD card sector of this fragment in the fragTable
            metadata->fragTable[currentFragment].startSector = SDCard.dataStartSector() + ((nextCluster - 2) << SDCard.sectorsPerClusterShift());
            // And store the file sector number of this fragment in the table too; this is the fragment of nextCluster not currentCluster, so we use i + 1 instead of i
            metadata->fragTable[currentFragment].fileSector = (i + 1) * sectorsPerCluster;
            // And increment the currentFragment to the next fragment
            currentFragment++;
        }
        // Last but not least, update the currentCluster to the nextCluster for the next iteration
        currentCluster = nextCluster;
    }
    // If we make it here, then we successfully read all the fragments, so return true
    return true;
}

// This function is a wrapper around readSectors that takes into accountt the file's fragmentation
// Otherwise, it works just like readSectors, except that the sector number is relative to the file start, not the SD card start
bool readFragmentedSectors(File32* file, DiskImageMetadata* metadata, uint32_t fileSector, uint8_t* buffer, uint32_t numSectors) {
    // Basically, what we need to do here is find the fragment that contains the requested fileSector, and offset the readSectors call by the starting sector of that fragment
    // But if the requested read spans multiple fragments, then we need to split it into multiple readSectors calls, one for each fragment
    // Start by doing a bounds check to make sure the read is within the file; if it's not, then return false
    if ((numSectors > (file->fileSize() + 511) >> 9) || (fileSector > ((file->fileSize() + 511) >> 9) - numSectors)) {
        return false;
    }

    // Next, figure out how many fragments are in the file; any fragTable entry with a nonzero startSector is a valid fragment
    uint32_t totalFragments = 0;
    for (uint32_t i = 0; i < MAX_IMAGE_FRAGMENTS; i++) {
        if (metadata->fragTable[i].startSector == 0) {
            // If we find a zero startSector, then we've reached the end of the fragments, so break out of the loop
            break;
        }
        // Otherwise, increment totalFragments
        totalFragments++;
    }
    
    // Now find the fragment that contains the requested fileSector
    uint32_t fragmentIndex = 0;
    for (uint32_t i = 1; i < totalFragments; i++) {
        // If the start sector of this fragment is less than or equal to the requested fileSector, then the fileSector has to be in at least this fragment
        if (metadata->fragTable[i].fileSector <= fileSector) {
            fragmentIndex = i;
        } else {
            // Once we find a fragment whose start sector is greater than the requested fileSector, then we know the current fragmentIndex is the fragment it's in
            break; // So break out of the loop
        }
    }

    // Now that we know which fragment the fileSector is in, we need to start reading in sectors, moving to the next fragment if necessary
    uint32_t sectorsToRead = numSectors; // How many sectors we still need to read
    uint32_t sectorsInFile = (file->fileSize() + 511) >> 9; // The total number of sectors in the file, rounded up
    uint32_t bufferPointer = 0; // Our current position in the read buffer
    while (sectorsToRead > 0 && fragmentIndex < totalFragments) {
        // Keep looping here until we've read all the requested sectors
        // Start by figuring out how many sectors we can read from the current fragment
        uint32_t currentFileSector = fileSector + (numSectors - sectorsToRead); // The current sector in the file that we're reading
        // The file sector at which the current fragment ends; it's either the start of the next fragment or the end of the file depending on which fragment this is
        uint32_t fragmentEnd = (fragmentIndex + 1 < totalFragments) ? metadata->fragTable[fragmentIndex + 1].fileSector : sectorsInFile;
        // How many sectors we need to read from the current fragment; it's the minimum of the remaining sectors to read and the number of sectors left in the current fragment
        uint32_t currentFragmentSectors = min(fragmentEnd - currentFileSector, sectorsToRead);
        
        // Now that we know how many sectors we can read from the current fragment, do the readSectors call
        // We want to read starting at the startSector of the current fragment, plus the offset of the requested fileSector within that fragment
        // Make sure to only read currentFragmentSectors sectors, and to offset the read into the buffer by bufferPointer
        if (!card->readSectors(metadata->fragTable[fragmentIndex].startSector + (currentFileSector - metadata->fragTable[fragmentIndex].fileSector), buffer + bufferPointer, currentFragmentSectors)) {
            return false;
        }
        // Updatethe bufferPointer, sectorsToRead, and fragmentIndex for the next iteration
        bufferPointer += currentFragmentSectors * 512;
        sectorsToRead -= currentFragmentSectors;
        fragmentIndex++;
    }
    // Once we end up here, return true if we successfully read all the requested sectors, or false if we ran out of fragments before we did
    return (sectorsToRead == 0);
}

// And here's the same thing for writeSectors
bool writeFragmentedSectors(File32* file, DiskImageMetadata* metadata, uint32_t fileSector, uint8_t* buffer, uint32_t numSectors) {
    // No need to put comments here because it's literally identical to readFragmentedSectors, except that we call writeSectors instead of readSectors
    if ((numSectors > (file->fileSize() + 511) >> 9) || (fileSector > ((file->fileSize() + 511) >> 9) - numSectors)) {
        return false;
    }

    uint32_t totalFragments = 0;
    for (uint32_t i = 0; i < MAX_IMAGE_FRAGMENTS; i++) {
        if (metadata->fragTable[i].startSector == 0) {
            break;
        }
        totalFragments++;
    }
    
    uint32_t fragmentIndex = 0;
    for (uint32_t i = 1; i < totalFragments; i++) {
        if (metadata->fragTable[i].fileSector <= fileSector) {
            fragmentIndex = i;
        } else {
            break;
        }
    }

    uint32_t sectorsToWrite = numSectors;
    uint32_t sectorsInFile = (file->fileSize() + 511) >> 9;
    uint32_t bufferPointer = 0;
    while (sectorsToWrite > 0 && fragmentIndex < totalFragments) {
        uint32_t currentFileSector = fileSector + (numSectors - sectorsToWrite);
        uint32_t fragmentEnd = (fragmentIndex + 1 < totalFragments) ? metadata->fragTable[fragmentIndex + 1].fileSector : sectorsInFile;
        uint32_t currentFragmentSectors = min(fragmentEnd - currentFileSector, sectorsToWrite);
        
        // Here's that one difference; writeSectors instead of readSectors
        if (!card->writeSectors(metadata->fragTable[fragmentIndex].startSector + (currentFileSector - metadata->fragTable[fragmentIndex].fileSector), buffer + bufferPointer, currentFragmentSectors)) {
            return false;
        }
        bufferPointer += currentFragmentSectors * 512;
        sectorsToWrite -= currentFragmentSectors;
        fragmentIndex++;
    }
    return (sectorsToWrite == 0);
}

// Here's a function that wraps around readFragmentedSectors and allows you to read an arbitrary run of bytes from the file, even if it runs across sector boundaries
bool readFragmentedBytes(File32* file, DiskImageMetadata* metadata, uint32_t fileOffset, uint8_t* buffer, uint32_t numBytes) {
    // Start by doing a bounds check to make sure the read is within the file; if it's not, then return false
    if ((numBytes > file->fileSize()) || (fileOffset > file->fileSize() - numBytes)) {
        return false;
    }
    // Also ensure that there are any bytes to read at all; if numBytes is 0, then return true immediately since there's nothing to do
    if (numBytes == 0) {
        return true;
    }
    
    // If the bounds check passes, then we need to figure out which sector the fileOffset is in
    uint32_t startSector = fileOffset >> 9; // Divide by 512 to get the sector number
    // Now figure out how many bytes offset into that sector the fileOffset is
    uint32_t sectorOffset = fileOffset & 511; // Modulo 512 to get the offset within the sector
    // Next, determine how many sectors we need to read to get all the requested bytes; round up to the nearest sector
    uint32_t numSectors = (sectorOffset + numBytes + 511) >> 9;
    // And finally, figure out how many bytes we actually need to pay attention to in the last sector
    uint32_t lastSectorBytes = (sectorOffset + numBytes) & 511;
    // If lastSectorBytes is 0, then we need to read the entire last sector, so set it to 512
    if (lastSectorBytes == 0) {
        lastSectorBytes = 512;
    }

    // And now it's time to actually read the sectors using readFragmentedSectors
    // We can read all of the middle sectors straight into our buffer, but we'll need a temp buffer for the first and last sectors
    uint8_t tempBuffer[512];
    // Before we do any of that nonsense though, let's add a shortcut path here for the case where the access is entirely sector-aligned
    if (sectorOffset == 0 && lastSectorBytes == 512) {
        // If the access is sector-aligned, then we can just read all of the sectors straight into the output buffer
        // Doing this saves a LOT of time since we don't have to do multiple SD card accesses
        return readFragmentedSectors(file, metadata, startSector, buffer, numSectors);
    }

    // Otherwise, we've got to split it up; read the first sector first
    if (!readFragmentedSectors(file, metadata, startSector, tempBuffer, 1)) {
        return false;
    }
    // Copy the requested bytes from the first sector into the output buffer
    // Notice that we take the minimum of 512 - sectorOffset and numBytes; the first sector may contain everything we need if the read is small enough
    memcpy(buffer, tempBuffer + sectorOffset, min(512 - sectorOffset, numBytes));
    // If we only needed to read one sector, then we're done, so return true
    if (numSectors == 1) {
        return true;
    }

    // Otherwise, if there are more than 2 sectors to read, read the middle sectors directly into the output buffer
    if (numSectors > 2) {
        if (!readFragmentedSectors(file, metadata, startSector + 1, buffer + (512 - sectorOffset), numSectors - 2)) {
            return false;
        }
    }

    // And finally, read the last sector into the temp buffer and copy the requested bytes into the output buffer
    if (!readFragmentedSectors(file, metadata, startSector + numSectors - 1, tempBuffer, 1)) {
        return false;
    }
    memcpy(buffer + (512 - sectorOffset) + ((numSectors - 2) * 512), tempBuffer, lastSectorBytes);
    // If we made it here, then we successfully read all the requested bytes, so return true
    return true;
}

// And here's the same thing but writing
bool writeFragmentedBytes(File32* file, DiskImageMetadata* metadata, uint32_t fileOffset, uint8_t* buffer, uint32_t numBytes) {
    // This function is similar to readFragmentedBytes, just with writeFragmentedSectors instead of readFragmentedSectors
    // But there's a bit more nuance because we have to be careful not to overwrite any bytes that aren't ours in the first and last sectors
    // Start with the same bounds check as readFragmentedBytes
    if ((numBytes > file->fileSize()) || (fileOffset > file->fileSize() - numBytes)) {
        return false;
    }
    // And the numBytes == 0 check as well
    if (numBytes == 0) {
        return true;
    }

    // And compute the same sector and offset values as readFragmentedBytes
    uint32_t startSector = fileOffset >> 9; // Divide by 512 to get the sector number
    uint32_t sectorOffset = fileOffset & 511; // Modulo 512 to get the offset within the sector
    uint32_t numSectors = (sectorOffset + numBytes + 511) >> 9;
    uint32_t lastSectorBytes = (sectorOffset + numBytes) & 511;
    if (lastSectorBytes == 0) {
        lastSectorBytes = 512;
    }

    // Now's the part where things get annoying
    // When we have the SD card open in DEDICATED_SPI mode, doing multiple readSectors calls in a row or multiple writeSectors calls in a row doesn't slow things down
    // The thing that slows things down is switching between readSectors and writeSectors, so we want to minimize the number of swaps during all of the code below
    // That's why it might look a bit weird
    // First up, figure out whether the first and last sectors are partial writes or not
    bool firstSectorPartial = sectorOffset != 0 || numBytes < 512; // The first sector is partial if it has a nonzero offset or we have less than 512 bytes to write
    bool lastSectorPartial = numSectors > 1 && lastSectorBytes != 512; // And the last is partial if it's not the same as the first sector and contains less than 512 bytes
    // If neither sector is partial (things are fully sector-aligned), then we can just write out all the data directly
    // No read-modify-writes are necessary here, so there are zero swaps between read and write
    if (!firstSectorPartial && !lastSectorPartial) {
        return writeFragmentedSectors(file, metadata, startSector, buffer, numSectors);
    }

    // Otherwise, things get more painful; start by making a buffer to hold the first sector and another for the last one
    uint8_t firstSector[512];
    uint8_t lastSector[512];
    // If either sector is partial, then read it into its corresponding buffer so we can modify only the bytes we care about
    // This is a two reads in a row at worst, so no swaps between read and write yet
    if (firstSectorPartial) {
        if (!readFragmentedSectors(file, metadata, startSector, firstSector, 1)) {
            return false;
        }
    }
    if (lastSectorPartial) {
        if (!readFragmentedSectors(file, metadata, startSector + numSectors - 1, lastSector, 1)) {
            return false;
        }
    }
    
    // Now we need to modify and write out the first sector if it's partial
    // Note that, from this point onward, all ops are write ops, so this marks the switch from read to write
    // No more switches will happen after this point, so we only suffer the penalty once
    if (firstSectorPartial) {
        // If it is, then memcpy the bytes we want to write into its buffer with the appropriate offset
        memcpy(firstSector + sectorOffset, buffer, min(512 - sectorOffset, numBytes));
        // And write it back out to the SD card
        if (!writeFragmentedSectors(file, metadata, startSector, firstSector, 1)) {
            return false;
        }
    }

    // Next, write out the middle full sectors if there are any
    // Note that, depending on how things work out, the first sector may also be a full sector and the path above may not have executed
    // And same goes for the last sector
    uint32_t firstWholeSector = startSector + (firstSectorPartial ? 1 : 0); // The first whole sector is either the first sector or the one after it
    uint32_t lastWholeSector = startSector + numSectors - (lastSectorPartial ? 1 : 0); // And the last whole sector is either the last sector or the one before it
    if (lastWholeSector > firstWholeSector) {
        // If there are any whole sectors to write, then write them out directly
        if (!writeFragmentedSectors(file, metadata, firstWholeSector, buffer + (firstSectorPartial ? min(512 - sectorOffset, numBytes) : 0), lastWholeSector - firstWholeSector)) {
            return false;
        }
    }

    // And last but not least, handle the last sector if it's partial
    // If it's not partial, then it would've already been written out in the previous step, so we don't need to do anything
    if (lastSectorPartial) {
        // If it is, then memcpy the bytes we want to write into its buffer with the appropriate offset
        memcpy(lastSector, buffer + (numBytes - lastSectorBytes), lastSectorBytes);
        // And write it back out to the SD card
        if (!writeFragmentedSectors(file, metadata, startSector + numSectors - 1, lastSector, 1)) {
            return false;
        }
    }

    // Don't forget to return true
    return true;
}