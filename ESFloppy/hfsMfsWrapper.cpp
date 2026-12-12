#include <Arduino.h>
#include "esp_rom_crc.h"
#include "diskLib.h"
#include "fsFrag.h"
#include "hfsMfsWrapper.h"
#include "SdFat.h"
#include "types.h"

// Source file for ESFloppy's HFS/MFS wrapper code that allows Stuffit archives to be mounted as HFS/MFS disks

// Let's start by defining the structs that represent an HFS filesystem
// These all need to be packed structs so that they match the on-disk layout of a volume
#pragma pack(push, 1)

// This struct represents the Master Directory Block (MDB) of an HFS volume, complete with default values for all the fields
struct MasterDirectoryBlockHFS {
    char drSigWord[2]; // The volume signature word; should be 'BD' for HFS
    uint32_t drCrDate; // The volume creation date/time, in seconds since midnight on January 1, 1904 (as with all other HFS times)
    uint32_t drLsMod; // The volume last-modified date/time
    uint16_t drAtrb; // The volume attributes; bit 7 means locked by hardware, bit 8 means unmounted successfully, bit 9 means bad blocks spared, and bit 15 means locked by software; all others 0
    uint16_t drNmFls; // The number of files in the volume's root directory; we set it to 1 not 0 to reflect our archive file
    uint16_t drVBMSt; // The starting sector of the volume bitmap
    uint16_t drAllocPtr; // The next allocation block to be allocated (the first free block in the volume); 24 is the start when no files are inserted
    uint16_t drNmAlBlks; // The total number of allocation blocks in the volume
    uint32_t drAlBlkSiz; // The size of each allocation block in bytes; must be a multiple of 512
    uint32_t drClpSiz; // The clump size; how much a file should grow by each time it gets expanded
    uint16_t drAlBlSt; // The starting sector of the first allocation block in the volume
    uint32_t drNxtCNID; // The next unused catalog node ID (16 on an empty volume, 17 after we insert our archive)
    uint16_t drFreeBks; // The number of free allocation blocks in the volume; 1570 on an empty volume
    uint8_t drVNLen; // The length of the volume name in bytes
    char drVN[27]; // The volume name, NOT null-terminated; the length is in drVNLen
    uint32_t drVolBkUp; // The date/time of the last volume backup
    uint16_t drVSeqNum; // The volume backup sequence number; I think it's set by the Finder
    uint32_t drWrCnt; // The number of times the volume has been written to; 1 for us since we wrote the archive to it
    uint32_t drXTClpSiz; // The clump size for the extents overflow file
    uint32_t drCTClpSiz; // The clump size for the catalog file
    uint16_t drNmRtDirs; // The number of subdirectories in the volume's root directory
    uint32_t drFilCnt; // The total number of files in the volume; 1 not 0 since we inserted our archive file
    uint32_t drDirCnt; // The total number of directories in the volume, excluding the root
    uint32_t drFndrInfo[8]; // Finder information for the volume; should be all 0s
    uint16_t drVCSize; // The size of the volume cache in bytes
    uint16_t drVBMCSize; // The size of the volume bitmap cache in bytes
    uint16_t drCtlCSize; // The size of the common cache in bytes
    uint32_t drXTFlSize; // The size of the extents overflow file in bytes
    uint16_t drXTExtRec[3][2]; // The first 3 extent records for the extents overflow file in the form of {startBlock, blockCount}
    uint32_t drCTFlSize; // The size of the catalog file in bytes
    uint16_t drCTExtRec[3][2]; // The first 3 extent records for the catalog file in the form of {startBlock, blockCount}
    uint8_t drUnused[350]; // Unused space in the MDB; should be all 0s
};

// This struct represents the Node Descriptor that appears at the start of every node in a B-tree in an HFS volume
struct NodeDescriptorHFS {
    uint32_t ndFLink; // The forward link to the next node of the same type and level, or 0 if this is the last node
    uint32_t ndBLink; // The backward link to the last node, or 0 if this is the first node
    uint8_t ndType; // The type of this node; 0x00 means index, 0x01 means header, 0x02 means map, and 0xFF means leaf
    uint8_t ndNHeight; // The level of this node in the tree; header/map nodes are 0, leaf nodes are 1, and index nodes are 2 or higher
    uint16_t ndNRecs; // The number of records in this node
    uint16_t ndResv2; // Reserved; should be 0
};

// This struct represents the header node of a B-tree in an HFS volume
struct HeaderNodeHFS {
    NodeDescriptorHFS nodeDescriptor; // The node descriptor
    uint16_t bthDepth; // The depth of the tree
    uint32_t bthRoot; // The node number of the root node
    uint32_t bthNRecs; // The number of data records (records in leaf nodes) in the tree
    uint32_t bthFNode; // The node number of the first leaf node
    uint32_t bthLNode; // The node number of the last leaf node
    uint16_t bthNodeSize; // The size of each node in bytes, should always be 512
    uint16_t bthKeyLen; // The max key length in bytes; should be 7 for extents and 37 for the catalog
    uint32_t bthNNodes; // The total number of nodes in the tree
    uint32_t bthFree; // The number of free nodes in the tree
    uint8_t bthResv[76]; // Reserved; should be all 0s
    uint8_t usrDatRcrd[128]; // User data record; reserved for the File Manager and should be all 0s
    uint8_t mapRcrd[256]; // The node allocation bitmap; each bit represents a node in the tree
    uint16_t freeSpcOff; // The offset of the first free byte in this header node
    uint16_t mapRcrdOff; // The offset of the first byte of the map record in this header node
    uint16_t usrDatRcrdOff; // The offset of the first byte of the user data record in this header node
    uint16_t hdrRcrdOff; // The offset of the first byte of the header record in this header node; the header starts at 0x0E not 0x00
};

// This struct is the catalog key that shows up at the start of each record in the catalog B-tree in an HFS volume
struct CatalogKeyHFS {
    uint8_t ckrKeyLen; // The length of the key in bytes, not including this byte, and including the ckrCName pad byte if present
    uint8_t ckrResrv1; // Reserved; should be 0
    uint32_t ckrParID; // The catalog node ID of the parent directory of this record
    uint8_t ckrCNameLen; // The length of the record's name in bytes
    // The record's name, NOT null-terminated;
    // If the name is shorter than 31 bytes, then the remaining bytes are cut off and the record starts immediately afterwards
    // If this would cause the record to start on an odd byte, then a padding 0 is added to the end of the name
    char ckrCName[31];  
};

// A point in 2D space, used for the location of a file's icon in the Finder
struct Point {
    int16_t v; // The vertical coordinate
    int16_t h; // The horizontal coordinate
};

// A rectangle, used for window bounds in the Finder
struct Rect {
    int16_t top; // The top edge of the rectangle
    int16_t left; // The left edge of the rectangle
    int16_t bottom; // The bottom edge of the rectangle
    int16_t right; // The right edge of the rectangle
};

// This struct is the Finder information record that shows up in the catalog record for a file in an HFS or MFS volume
struct FInfo {
    char fdType[4]; // The 4-character file type code
    char fdCreator[4]; // The 4-character file creator code
    uint16_t fdFlags; // A bunch of Finder flags; we'll just set them all to 0
    Point fdLocation; // The location of the file's icon in the window; (0, 0) tells the Finder to pick for us
    uint16_t fdFldr; // The window number that the file's icon is in; 0 means the disk, -2 is the desktop, -3 is trash, and anything else is a Finder folder number
};

// This one is the extended Finder info that shows up alongside FInfo; everything here down is HFS-only
struct FXInfoHFS {
    uint16_t fdIconID; // The file's idon ID; assigned by the Finder, so we'll just set it to 0
    uint16_t fdUnused[3]; // Reserved; should be all 0s
    uint8_t fdScript; // Which script to draw the filename with; 0 means to use the system script
    uint8_t fdXFlags; // Extended Finder flags; we'll just set them all to 0
    uint16_t fdComment; // The ID of the comment shown in the Finder's Get Info window; assigned by the Finder, so we'll set it to 0
    uint32_t fdPutAway; // The catalog node ID of the directory the file came from so that if the user moved it to the desktop, the Finder can put it back from where it came from
};

// Here's another for a directory's Finder info
struct DInfoHFS {
    Rect frRect; // the bounds of the window that the directory's icon is in; setting it to all 0's tells the Finder to pick for us
    uint16_t frFlags; // Finder flags; we'll just set them all to 0
    Point frLocation; // The location of this directory's icon in its parent window; we'll set it to (0, 0)
    uint16_t frView; // The view type (icon, list, etc) of this window; I'm not sure what the actual codes are though
};

// And its extended Finder info
struct DXInfoHFS {
    Point frScroll; // The position of the scroll bars in this directory's window; we'll set it to (0, 0)
    uint32_t frOpenChain; // The catalog node ID of the next directory in the chain of directories that are open
    uint8_t frScript; // The script to draw the directory's name with; 0 means to use the system script
    uint8_t frXFlags; // Extended Finder flags; we'll just set them all to 0
    uint16_t frComment; // The ID of the comment shown in the Finder's Get Info window; assigned by the Finder, so we'll set it to 0
    uint32_t frPutAway; // The catalog node ID of the directory that this directory came from so that if the user moved it to the desktop, the Finder can put it back from where it came from
};

// This struct is the catalog record for a directory in HFS
struct CatalogDirectoryRecordHFS {
    uint8_t cdrType; // The type of this record; should be 0x01 for a directory
    uint8_t cdrResrv2; // Reserved; should be 0
    uint16_t dirFlags; // Flags; keep at 0
    uint16_t dirVal; // The directory's valence; the number of files and directories directly inside it; should be 1 for us since we have the 1 archive
    uint32_t dirDirID; // The catalog node ID of this directory
    uint32_t dirCrDat; // The directory's creation date/time
    uint32_t dirMdDat; // The directory's last-modified date/time
    uint32_t dirBkDat; // The directory's last backup date/time
    DInfoHFS dirUsrInfo; // The directory's Finder information
    DXInfoHFS dirFndrInfo; // The directory's extended Finder information
    uint32_t dirRsrv[4]; // Reserved; should be all 0s
};

// This struct is the catalog record for a thread in HFS; I'm not completely sure what the purpose of this is
struct CatalogThreadRecordHFS {
    uint8_t cdrType; // The type of this record; should be 0x03 for a directory thread or 0x04 for a file thread
    uint8_t cdrResrv2; // Reserved; should be 0
    uint32_t thdResrv[2]; // Reserved; should be all 0s
    uint32_t thdParID; // The catalog node ID of the file/directory that this thread represents; 1 for the root directory
    uint8_t thdCNameLen; // The length of the file/directory name this thread represents in bytes
    char thdCName[31]; // The actual file/directory name; NOT null-terminated, and the full thing is always present unlike the catalog key
};

// This struct is the catalog record for a file in HFS
struct CatalogFileRecordHFS {
    uint8_t cdrType; // The type of this record; should be 0x02 for a file
    uint8_t cdrResrv2; // Reserved; should be 0
    uint8_t filFlags; // Flags; bit 0 means locked, bit 1 means file thread exists, bit 7 means that this record is used (whatever that means)
    uint8_t filTyp; // File type maybe, but should always be 0
    FInfo filUsrWds; // The file's Finder information
    uint32_t filFlNum; // The catalog node ID of this file; 16 is the first avaiable file ID
    uint16_t filStBlk; // The starting allocation block of the file's data fork; the first free allocation block is 24
    uint32_t filLgLen; // The logical length of the file's data fork in bytes
    uint32_t filPyLen; // The physical length of the file's data fork
    uint16_t filRStBlk; // The first allocation block of the file's resource fork
    uint32_t filRLgLen; // The logical length of the file's resource fork
    uint32_t filRPyLen; // The physical length of the file's resource fork
    uint32_t filCrDat; // The file's creation date/time
    uint32_t filMdDat; // The file's last-modified date/time
    uint32_t filBkDat; // The file's last backup date/time
    FXInfoHFS filFndrInfo; // The file's extended Finder information
    uint16_t filClpSiz; // The file's clump size; should always be 0
    uint16_t filExtRec[3][2]; // The first 3 extent records for the file's data fork in the form of {startBlock, blockCount}
    uint16_t filRExtRec[3][2]; // The first 3 extent records for the file's resource fork in the form of {startBlock, blockCount}
    uint32_t filResrv; // Reserved; should be 0
};

// Next, define the structs that represent an MFS filesystem

// The first one is the Master Directory Block
struct MasterDirectoryBlockMFS {
    uint16_t drSigWord; // The volume signature word; should be 0xD2D7
    uint32_t drCrDate; // The volume creation date/time, in sections since midnight on January 1, 1904 just like HFS
    uint32_t drLsBkUp; // The volume last backup date/time (but apparently it's actually the last-modified date/time)
    uint16_t drAtrb; // The volume attributes; bit 7 means locked by hardware and bit 15 means locked by software
    uint16_t drNmFls; // The number of files on the volume
    uint16_t drDirSt; // The starting sector of the directory
    uint16_t drBlLen; // The length of the directory in sectors
    uint16_t drNmAlBlks; // The total number of allocation blocks on the volume
    uint32_t drAlBlkSiz; // The size of each allocation block in bytes
    uint32_t drClpSiz; // The clump size; how much a file should grow by each time it gets expanded
    uint16_t drAlBlSt; // The starting sector of allocation block #2
    uint32_t drNxtFNum; // The next unused file number
    uint16_t drFreeBks; // The number of free allocation blocks on the volume
    uint8_t drVNLen; // The length of the volume name in bytes
    char drVN[27]; // The volume name, NOT null-terminated; the length is in drVNLen
    // The volume block map; this is NOT a bitmap like in HFS, but instead a list of 12-bit entries for each allocation block starting at block 2
    // A 0 means unused, a 1 means it's the last block of a file, and any other value is the next allocation block in that file's chain
    // FFF means that the allocation block holds the directory, which is never true here since the directory is always before the allocation blocks
    // 12 bit entries are packed into 3 bytes for every 2 entries, big endian, so if the entries are 0x123 and 0x456, they're stored as 0x12 0x34 0x56
    uint8_t blkMap[960];
};

// And the second one (yes, there are only two) is the directory entry for a file on an MFS volume
struct DirectoryEntryMFS {
    uint8_t flFlags; // The file's flags; bit 0 means locked and bit 7 means "entry used" and must be set
    uint8_t flTyp; // The file's version number; must be 0
    FInfo flUsrWds; // The file's Finder information; same as HFS
    uint32_t flFlNum; // This file's file number
    uint16_t flStBlk; // The starting allocation block of the file's data fork
    uint32_t flLgLen; // The logical length of the file's data fork in bytes
    uint32_t flPyLen; // The physical length of the file's data fork in bytes
    uint16_t flRStBlk; // The starting allocation block of the file's resource fork
    uint32_t flRLgLen; // The logical length of the file's resource fork
    uint32_t flRPyLen; // The physical length of the file's resource fork
    uint32_t flCrDat; // The file's creation date/time
    uint32_t flMdDat; // The file's last-modified date/time
    uint8_t flNamLen; // The length of the file's name in bytes
    // The file's name, NOT null-terminated; the length is in flNamLen
    // If the name is shorter than 31 bytes, then the remaining bytes are cut off and the next directory entry starts immediately afterwards
    // If this would cause the next entry to start on an odd byte, then a padding 0 is added to the end of the name
    char flNam[31];
};

// The header of a resource file, which we'll need when we create a Desktop file in a second
struct ResourceHeader {
    uint32_t datOffset; // The offset of the resource data area from the start of the file
    uint32_t mapOffset; // The offset of the resource map from the start of the file
    uint32_t datLength; // The length of the resource data area in bytes
    uint32_t mapLength; // The length of the resource map in bytes
};

// A Desktop file that we can stick on the volume to appease the Finder
// The Desktop file is a resource file with a bit of data in it
struct DesktopFile {
    ResourceHeader header; // The resource file header
    uint8_t reserved[0xF0]; // Reserved space
    uint8_t data[0xC4]; // The resource data area itself
};

// We can stop packing now that we're done defining the structs
#pragma pack(pop)

// Now that we've defined all the structs that we need, we've got to create instances of them and populate them with the appropriate values
// Remember that HFS and MFS are big-endian, so we'll need to be using __builtin_bswap16() and __builtin_bswap32() all over the place here
// The Master Directory Block for our HFS volume
static const MasterDirectoryBlockHFS masterDirBlockHFS = {
    .drSigWord = {'B', 'D'}, // The volume signature word; should be 'BD' for HFS
    .drCrDate = __builtin_bswap32(0xE6F1A700), // The volume creation date/time; ; I've set both this and drLsMod to the current time of Oct 11, 2026 at 4:51-ish PM by default
    .drLsMod = __builtin_bswap32(0xE6F1A700), // The volume last-modified date/time
    .drAtrb = __builtin_bswap16(0x0100), // Set the unmounted successfully attribute and clear everything else
    .drNmFls = __builtin_bswap16(2), // There are two files in the root directory (our archive and the Desktop file)
    .drVBMSt = __builtin_bswap16(3), // The volume bitmap starts at sector 3
    .drAllocPtr = __builtin_bswap16(24), // The next allocation block to be allocated; initially this is 24 but we'll change it once we insert our archive
    .drNmAlBlks = __builtin_bswap16(1594), // There are 1594 allocation blocks on the volume
    .drAlBlkSiz = __builtin_bswap32(512), // Each allocation block is 512 bytes
    .drClpSiz = __builtin_bswap32(2048), // The clump size should always be 2048
    .drAlBlSt = __builtin_bswap16(4), // The first allocation block starts at sector 4
    .drNxtCNID = __builtin_bswap32(18), // The next unused catalog node ID is 18 since our archive uses 16 and the Desktop file uses 17
    .drFreeBks = __builtin_bswap16(1570), // There are initially 1570 free allocation blocks, but this will change once we insert our archive
    .drVNLen = 8, // Our volume name is 8 bytes long
    .drVN = "ESFloppy", // The volume name
    .drVolBkUp = __builtin_bswap32(0xE6F1A700), // The date/time of the last volume backup
    .drVSeqNum = 0, // The volume backup sequence number; always set to 0 by us
    .drWrCnt = __builtin_bswap32(1), // The number of times the volume has been written to; 1 for us since we wrote the archive and Desktop file to it
    .drXTClpSiz = __builtin_bswap32(6144), // The extents overflow file's clump size is 6144
    .drCTClpSiz = __builtin_bswap32(6144), // So is the catalog file's
    .drNmRtDirs = 0, // No subdirectories in the root
    .drFilCnt = __builtin_bswap32(2), // There are two files on the volume (our archive and the Desktop file)
    .drDirCnt = 0, // No directories on the volume
    .drFndrInfo = {0}, // Finder information for the volume; should be all 0s
    .drVCSize = 0, // The size of the volume cache should be 0 bytes for some reason
    .drVBMCSize = 0, // Same for the bitmap cache
    .drCtlCSize = 0, // And the common cache
    .drXTFlSize = __builtin_bswap32(6144), // The extents overflow file is 6144 bytes long
    .drXTExtRec = {{0, __builtin_bswap16(12)}, {0, 0}, {0, 0}}, // The extents overflow file starts at allocation block 0 and is 12 blocks long
    .drCTFlSize = __builtin_bswap32(6144), // The catalog file is also 6144 bytes long
    .drCTExtRec = {{__builtin_bswap16(12), __builtin_bswap16(12)}, {0, 0}, {0, 0}}, // The catalog file starts at allocation block 12 and is 12 blocks long
    .drUnused = {0} // Unused space in the MDB; should be all 0's
};
// The header node for the extents overflow B-tree
static const HeaderNodeHFS headerNodeExtentsOverflow = {
    .nodeDescriptor = {
        .ndFLink = 0, // No next node
        .ndBLink = 0, // No previous node
        .ndType = 1, // 1 means header node
        .ndNHeight = 0, // A header node is at level 0
        .ndNRecs = __builtin_bswap16(3), // There are 3 records in this node: the header record, the user data record, and the map record
        .ndResv2 = 0 // Reserved; should be 0
    },
    .bthDepth = 0, // The extents overflow B-tree has no index nodes, so the depth is 0
    .bthRoot = 0, // The root node is the header node itself
    .bthNRecs = 0, // No data records here since we have no overflowing extents
    .bthFNode = 0, // No leaf nodes
    .bthLNode = 0, // No leaf nodes
    .bthNodeSize = __builtin_bswap16(512), // The size of each node in the tree; should always be 512
    .bthKeyLen = __builtin_bswap16(7), // The max key length in bytes; should be 7 for extents
    .bthNNodes = __builtin_bswap32(12), // The number of nodes in the tree; should be 12 (6144 bytes / 512 bytes per node)
    .bthFree = __builtin_bswap32(11), // 11 nodes free since we only use the header node
    .bthResv = {0}, // Reserved; should be all 0s
    .usrDatRcrd = {0}, // User data record; reserved for the File Manager and should be all 0s
    .mapRcrd = {0x80}, // The node allocation bitmap; each bit represents a node in the tree and we're just using the first one
    .freeSpcOff = __builtin_bswap16(0x01F8), // The offset of the first free byte in this header node
    .mapRcrdOff = __builtin_bswap16(0x00F8), // The offset of the first byte of the map record in this header node
    .usrDatRcrdOff = __builtin_bswap16(0x0078), // The offset of the first byte of the user data record in this header node
    .hdrRcrdOff = __builtin_bswap16(0x000E) // The offset of the first byte of the header record itself
};
// The header node for the catalog B-tree
static const HeaderNodeHFS headerNodeCatalog = {
    .nodeDescriptor = {
        .ndFLink = 0, // No next node
        .ndBLink = 0, // No previous node
        .ndType = 1, // 1 means header node
        .ndNHeight = 0, // A header node is at level 0
        .ndNRecs = __builtin_bswap16(3), // There are 3 records in this node: the header record, the user data record, and the map record
        .ndResv2 = 0 // Reserved; should be 0
    },
    .bthDepth = __builtin_bswap16(1), // The extents overflow B-tree has a single index node, so the depth is 1
    .bthRoot = __builtin_bswap32(1), // The root node is the index node
    .bthNRecs = __builtin_bswap32(4), // We have 4 records: the directory record, the thread record, and two file records (would just be 2 on an empty disk)
    .bthFNode = __builtin_bswap32(1), // Our single index node is the first and last leaf node
    .bthLNode = __builtin_bswap32(1),
    .bthNodeSize = __builtin_bswap16(512), // The size of each node in the tree; should always be 512
    .bthKeyLen = __builtin_bswap16(37), // The max key length in bytes; should be 37 for the catalog
    .bthNNodes = __builtin_bswap32(12), // The number of nodes in the tree; should be 12 (6144 bytes / 512 bytes per node)
    .bthFree = __builtin_bswap32(10), // 10 nodes free since we're using the header node and the single leaf node
    .bthResv = {0}, // Reserved; should be all 0s
    .usrDatRcrd = {0}, // User data record; reserved for the File Manager and should be all 0s
    .mapRcrd = {0xC0}, // The node allocation bitmap; each bit represents a node in the tree and we're using the the first 2
    .freeSpcOff = __builtin_bswap16(0x01F8), // The offset of the first free byte in this header node
    .mapRcrdOff = __builtin_bswap16(0x00F8), // The offset of the first byte of the map record in this header node
    .usrDatRcrdOff = __builtin_bswap16(0x0078), // The offset of the first byte of the user data record in this header node
    .hdrRcrdOff = __builtin_bswap16(0x000E) // The offset of the first byte of the header record itself
};
// The node descriptor for the leaf node of the catalog B-tree that holds our file's catalog record
static const NodeDescriptorHFS leafNodeDescriptor = {
    .ndFLink = 0, // No next node
    .ndBLink = 0, // No previous node
    .ndType = 0xFF, // 0xFF means leaf node
    .ndNHeight = 1, // A leaf node is at level 1
    .ndNRecs = __builtin_bswap16(4), // There are 4 records in this node; the directory record, the thread record, and the two file records
    .ndResv2 = 0 // Reserved; should be 0

};
// The catalog key for the directory record for the root directory of our synthesized HFS volume
static const CatalogKeyHFS dirRecordCatKey {
    .ckrKeyLen = 15, // The length of the catalog key, not including this byte
    .ckrResrv1 = 0, // Reserved; should be 0
    .ckrParID = __builtin_bswap32(1), // The catalog node ID of the parent directory of this one
    .ckrCNameLen = 8, // The length of the directory's name in bytes
    .ckrCName = "ESFloppy" // The directory's name itself, NOT null-terminated; the length is in ckrCNameLen
};
// The catalog record for the root directory of our synthesized HFS volume
static const CatalogDirectoryRecordHFS catalogDirRecord {
    .cdrType = 1, // 0x01 means directory record
    .cdrResrv2 = 0, // Reserved; should be 0
    .dirFlags = 0, // No directory flags set
    .dirVal = __builtin_bswap16(2), // The number of files/directories directly inside this directory; 2 since we have our archive file and the Desktop file
    .dirDirID = __builtin_bswap32(2), // The catalog node ID of this directory; 2 is the root directory
    .dirCrDat = __builtin_bswap32(0xE6F1A700), // The directory's creation date/time
    .dirMdDat = __builtin_bswap32(0xE6F1A700), // The directory's last-modified date/time
    .dirBkDat = __builtin_bswap32(0xE6F1A700), // The directory's last backup date/time
    .dirUsrInfo = {0}, // The directory info, which is just all zeros
    .dirFndrInfo = {0}, // The extended directory info is also all zeros
    .dirRsrv = {0} // Reserved; should be all 0s
};
// The catalog key for the thread record for the root directory of our synthesized HFS volume
static const CatalogKeyHFS threadRecordCatKey {
    .ckrKeyLen = 7, // The length of the catalog key, not including this byte
    .ckrResrv1 = 0, // Reserved; should be 0
    .ckrParID = __builtin_bswap32(2), // The catalog node ID of the parent directory of this one
    .ckrCNameLen = 0, // The length of the directory's name in bytes
    .ckrCName = "" // The directory's name itself, NOT null-terminated; the length is in ckrCNameLen
};
// The thread record for the root directory of our synthesized HFS volume
static const CatalogThreadRecordHFS catalogThreadRecord {
    .cdrType = 3, // 0x03 means directory thread record
    .cdrResrv2 = 0, // Reserved; should be 0
    .thdResrv = {0}, // Reserved; should be all 0s
    .thdParID = __builtin_bswap32(1), // The catalog node ID of the parent directory of this one
    .thdCNameLen = 8, // The length of the directory's name in bytes
    .thdCName = "ESFloppy" // The directory's name itself, NOT null-terminated; the length is in thdCNameLen
};
// The catalog key for the file record that represents our archive file
static const CatalogKeyHFS fileRecordCatKey {
    .ckrKeyLen = 0, // The length of the catalog key, not including this byte; this will get filled in once we know our filename
    .ckrResrv1 = 0, // Reserved; should be 0
    .ckrParID = __builtin_bswap32(2), // The catalog node ID of the parent directory of this one
    .ckrCNameLen = 0, // The length of the file's name in bytes; this gets filled in later
    .ckrCName = "" // The file's name itself, NOT null-terminated; the length is in ckrCNameLen; also gets filled in later
};
// The actual file catalog record for the archive
static const CatalogFileRecordHFS catalogFileRecord {
    .cdrType = 2, // 0x02 means file record
    .cdrResrv2 = 0, // Reserved; should be 0
    .filFlags = 0, // No flags set
    .filTyp = 0, // File type; should be 0
    .filUsrWds = {0}, // We'll fill in the Finder info later; it's mostly 0's anyway
    .filFlNum = __builtin_bswap32(16), // The catalog node ID of this file; 16 is the first available file ID
    .filStBlk = __builtin_bswap16(24), // The starting allocation block of the file's data fork
    .filLgLen = 0, // The logical length of the file's data fork; we'll fill it in later
    .filPyLen = 0, // The physical length of the file's data fork; we'll fill it in later
    .filRStBlk = 0, // The starting allocation block of the file's resource fork; we don't have a resource fork, so this is 0
    .filRLgLen = 0, // The logical length of the file's resource fork; also 0
    .filRPyLen = 0, // The physical length of the file's resource fork; also 0
    .filCrDat = __builtin_bswap32(0xE6F1A700), // The file's creation date/time
    .filMdDat = __builtin_bswap32(0xE6F1A700), // The file's last-modified date/time
    .filBkDat = __builtin_bswap32(0xE6F1A700), // The file's last backup date/time
    .filFndrInfo = {0}, // The file's extended Finder information, which is actually just all 0's
    .filClpSiz = 0, // The file's clump size; should always be 0
    .filExtRec = {{__builtin_bswap16(24), 0}, {0, 0}, {0, 0}}, // The first 3 extent records for the file's data fork in the form of {startBlock, blockCount}; we only have one extent which we'll fill in later
    .filRExtRec = {0}, // The first 3 extent records for the file's resource fork in the form of {startBlock, blockCount}
    .filResrv = 0 // Reserved; should be 0
};

// The Master Directory Block for our MFS volume
static const MasterDirectoryBlockMFS masterDirBlockMFS {
    .drSigWord = __builtin_bswap16(0xD2D7), // The volume signature word; should be 0xD2D7
    .drCrDate = __builtin_bswap32(0xE6F1A700), // The volume creation date/time, in seconds since midnight on January 1, 1904
    .drLsBkUp = __builtin_bswap32(0xE6F1A700), // The volume last-modified date/time (despite the name implying last backup)
    .drAtrb = 0, // The volume attributes; just set to 0
    .drNmFls = __builtin_bswap16(2), // The number of files on the volume; 2 since we have our archive file and the Desktop file
    .drDirSt = __builtin_bswap16(4), // The starting sector of the file directory
    .drBlLen = __builtin_bswap16(12), // The length of the file directory in sectors
    .drNmAlBlks = __builtin_bswap16(391), // The total number of allocation blocks on the volume
    .drAlBlkSiz = __builtin_bswap32(1024), // The size of each allocation block in bytes
    .drClpSiz = __builtin_bswap32(8192), // The clump size; how much a file should grow by each time it gets expanded
    .drAlBlSt = __builtin_bswap16(16), // The starting sector of allocation block #2
    .drNxtFNum = __builtin_bswap32(3), // The next unused file number; 3 since we have our archive file as file #1 and the Desktop file as file #2
    .drFreeBks = __builtin_bswap16(391), // The number of free allocation blocks; we'll set this later
    .drVNLen = 8, // The length of the volume name in bytes
    .drVN = "ESFloppy", // The volume name, NOT null-terminated
    .blkMap = {0} // The volume block map; we'll fill this in later
};

// A file directory entry for our archive file on the MFS volume; we'll modify this later for the Desktop file too
static const DirectoryEntryMFS directoryEntryMFS {
    .flFlags = 0x80, // Bit 7 means "entry used" so it must be set
    .flTyp = 0, // The file's version number; must be 0
    .flUsrWds = {0}, // The file's Finder information; same as HFS, we'll fill it in later
    .flFlNum = __builtin_bswap32(1), // This file's file number; 1 since it's the first file on the volume
    .flStBlk = __builtin_bswap16(2), // The starting allocation block of the file's data fork
    .flLgLen = 0, // The logical length of the file's data fork in bytes; we'll fill it in later
    .flPyLen = 0, // The physical length of the file's data fork; we'll fill it in later
    .flRStBlk = 0, // The starting allocation block of the file's resource fork; we don't have a resource fork, so this is 0
    .flRLgLen = 0, // The logical length of the file's resource fork; also 0
    .flRPyLen = 0, // The physical length of the file's resource fork; also 0
    .flCrDat = __builtin_bswap32(0xE6F1A700), // The file's creation date/time
    .flMdDat = __builtin_bswap32(0xE6F1A700), // The file's last-modified date/time
    .flNamLen = 0, // The length of the file's name in bytes; we'll fill it in later
    .flNam = "" // The file's name, NOT null-terminated; the length is in flNamLen; we'll fill it in later
};

// And last but not least, we need to create a Desktop file to put on the volume
static const DesktopFile emptyDesktopFile {
    .header = {
        .datOffset = __builtin_bswap32(0x100), // The data offset is 0x100
        .mapOffset = __builtin_bswap32(0x17E), // The map offset is 0x17E
        .datLength = __builtin_bswap32(0x7E), // The data area is 0x7E bytes long
        .mapLength = __builtin_bswap32(0x46) // And the resource map is 0x46 bytes long
    },
    .reserved = {0}, // Leave the reserved space as all 0's
    // Here's the resource file data, stolen from a real Desktop file that a Mac tried to create on this disk
    // It's just two resources: one of type STR with ID 0 containing the string "Finder 1.0"
    // And another of type FOBJ with ID 0 containing a record that describes the disk window for the Finder
    .data = {
        0x00, 0x00, 0x00, 0x0B, 0x0A, 0x46, 0x69, 0x6E, 0x64, 0x65, 0x72, 0x20, 0x31, 0x2E, 0x30, 0x00, // 0x100
        0x00, 0x00, 0x6B, 0x00, 0x04, 0x00, 0x5C, 0x01, 0xC8, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0xFF, // 0x110
        0xFE, 0x00, 0x02, 0x9C, 0x50, 0x00, 0x6E, 0x40, 0x00, 0x00, 0x02, 0x9B, 0x2C, 0xE6, 0xF1, 0xA7, // 0x120
        0x00, 0xE6, 0xF1, 0xA7, 0x00, 0xFF, 0xFE, 0x00, 0x60, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // 0x130
        0x3E, 0x00, 0x0E, 0x00, 0xFA, 0x01, 0xA2, 0xFF, 0xF8, 0xFF, 0xF0, 0x00, 0x00, 0x00, 0x00, 0x00, // 0x140
        0x01, 0x00, 0x02, 0x9B, 0x2C, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // 0x150
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // 0x160
        0x00, 0x60, 0x00, 0x00, 0x04, 0x08, 0x45, 0x53, 0x46, 0x6C, 0x6F, 0x70, 0x70, 0x79, 0x00, 0x00, // 0x170
        0x01, 0x00, 0x00, 0x00, 0x01, 0x7E, 0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x00, 0x46, 0x00, 0x02, // 0x180
        0x9C, 0x44, 0x00, 0x60, 0x00, 0x00, 0x00, 0x1C, 0x00, 0x46, 0x00, 0x01, 0x53, 0x54, 0x52, 0x20, // 0x190
        0x00, 0x00, 0x00, 0x12, 0x46, 0x4F, 0x42, 0x4A, 0x00, 0x00, 0x00, 0x1E, 0x00, 0x00, 0xFF, 0xFF, // 0x1A0
        0x04, 0x00, 0x00, 0x00, 0x00, 0x02, 0x9B, 0x38, 0x00, 0x00, 0xFF, 0xFF, 0x04, 0x00, 0x00, 0x0F, // 0x1B0
        0x00, 0x02, 0x9B, 0x34                                                                          // 0x1C0                                                                            // 0x1D0
    }
};

static uint32_t drCrDate; // The volume creation date field in the HFS/MFS Master Directory Block
static uint16_t allocBlocksUsedHFS; // The number of allocation blocks used by our archive on an HFS volume
static uint16_t allocBlocksUsedMFS; // The number of allocation blocks used by our archive on an MFS volume
static char shortenedFilename[32]; // The first 31 characters of the archive filename, plus a null terminator
static char typeCode[5]; // The 4-character type code of the archive, plus a null terminator
static char creatorCode[5]; // The 4-character creator code of the archive, plus a null terminator
extern uint8_t rawDataBuffer[23552]; // A buffer from diskLib.cpp to read raw archive data into
extern uint8_t rawTagBuffer[2048]; // A buffer from diskLib.cpp that we'll reuse to build the MFS volume block map
extern SdCard* card; // A pointer to the SdFat card object from ESFloppy_Main.cpp, so we can use it in this file

// Initializes the HFS/MFS wrapper library
void initHFSMFSWrapper(DiskImageMetadata* metadata, const char* filename) {
    // Start by setting the drCrDate to something non-constant
    // Apparently the Finder uses drCrDate along with the volume name to distinguish between volumes
    // So if we hard-code it to a single value, then the Finder will think that all of our HFS/MFS volumes are the same volume and may not refresh them between insertions
    // Instead of randomly generating drCrDate, we need it to be the same on any given volume across assertions, while still differing between volumes
    // So let's use the file path in conjunction with the image size to create a hash of this particular file, and then use that to form our date
    uint32_t fileHash = esp_rom_crc32_le(0, (const uint8_t*)filename, strlen(filename));
    fileHash = esp_rom_crc32_le(fileHash, (const uint8_t*)&(metadata->imageSize), sizeof(metadata->imageSize));
    // Now, instead of using the hash directly (which could result in a date that's anywhere between 1904 and 2040), let's map it to a reasonable range
    // I figure that 1/1/1990 (0xA1C44E00) - 1/1/2026 (0xE57B6980) is pretty reasonable, so let's go with that
    drCrDate = 0xA1C44E00 + (fileHash % (0xE57B6980 - 0xA1C44E00));
    // I also want to calculate a few other things here, just to save us some effort later on, starting with the number of allocation blocks on the disk that our archive will take up
    allocBlocksUsedHFS = (metadata->imageSize + 511) / 512; // Round up to the nearest allocation block
    allocBlocksUsedMFS = (metadata->imageSize + 1023) / 1024; // Round up to the nearest allocation block
    // Then isolate the first 31 characters of the filename and store them here locally so we can use them later when building the catalog records
    // Trim off any leading path info first, so that we only have the filename itself
    const char* lastSlash = strrchr(filename, '/');
    strncpy(shortenedFilename, lastSlash ? lastSlash + 1 : filename, 31);
    shortenedFilename[31] = '\0'; // Make sure to null-terminate it
    // Also figure out the type and creator codes of the archive based on its extension and store them in typeCode and creatorCode
    // These are dependent on the file extension
    if (checkExtension(filename, ".sit")) {
        // A .sit archive has type SIT! and creator SIT!
        strncpy(typeCode, "SIT!", 5);
        strncpy(creatorCode, "SIT!", 5);
    } else if (checkExtension(filename, ".hqx")) {
        // A .hqx (BinHex) archive has type TEXT and creator SIT!
        strncpy(typeCode, "TEXT", 5);
        strncpy(creatorCode, "SIT!", 5);
    } else if (checkExtension(filename, ".bin")) {
        // A .bin (MacBinary) archive has type BINA and creator SIT!
        strncpy(typeCode, "BINA", 5);
        strncpy(creatorCode, "SIT!", 5);
    } else {
        // For anything else, just set the type to TEXT and the creator to ttxt (TeachText)
        strncpy(typeCode, "TEXT", 5);
        strncpy(creatorCode, "ttxt", 5);
    }
    // And now for the most annoying calculation: filling in the MFS volume block map
    // Each block is represented by 12 bits starting at block 2, where 0 means free, 1 means it's the last block of a file, and any other value is the next allocation block in that file's chain
    // FFF means that the allocation block holds the directory, which is impossible on a 400K disk
    // The entries are packed into 3 bytes for every 2 allocation blocks, so for entries 0x123 and 0x456 it would be stored as 0x12 0x34 0x56
    // The map spans 2 sectors and is 960 bytes long, although we won't be using all of it since a 400K disk doesn't need that much
    // We'll build the whole thing here in rawTagBuffer (reusing it from diskLib.cpp), and then copy the appropriate parts into the appropriate sectors down below when needed
    memset(rawTagBuffer, 0, sizeof(rawTagBuffer)); // Start by clearing the whole buffer to 0's
    // Iterate through the 960 bytes of the map, 3 bytes at a time since each set of 3 bytes contains 2 entries
    for (uint32_t i = 0; i < 960; i += 3) {
        // Each byte contains 2 entries, so figure out which allocation blocks this byte represents
        uint32_t firstBlock = 2 + (i / 3) * 2;
        uint32_t secondBlock = firstBlock + 1;
        // Now figure out what the values of those entries should be
        uint16_t firstEntry = 0; // Start by assuming that the entries are free
        uint16_t secondEntry = 0;
        // If the allocation block is used by our archive, then its entry should be the next allocation block
        if (firstBlock < 2 + allocBlocksUsedMFS) {
            firstEntry = firstBlock + 1;
        }
        if (secondBlock < 2 + allocBlocksUsedMFS) {
            secondEntry = secondBlock + 1;
        }
        // If it's the very last one of our archive, then its entry should be 1
        if (firstBlock == 1 + allocBlocksUsedMFS) {
            firstEntry = 1;
        }
        if (secondBlock == 1 + allocBlocksUsedMFS) {
            secondEntry = 1;
        }
        // If it's the first allocation block after the archive, then it's the location of the Desktop file
        // The Desktop file is just a single sector long, so its entry should be a 1 to indicate that it's the last allocation block of the file
        if (firstBlock == 2 + allocBlocksUsedMFS) {
            firstEntry = 1;
        }
        if (secondBlock == 2 + allocBlocksUsedMFS) {
            secondEntry = 1;
        }
        // Now pack the two entries into 3 bytes and store them in the buffer
        rawTagBuffer[i] = (firstEntry >> 4) & 0xFF; // The first byte is the high 8 bits of the first entry
        rawTagBuffer[i + 1] = ((firstEntry & 0xF) << 4) | ((secondEntry >> 8) & 0xF); // The second byte is the low 4 bits of the first entry and the high 4 bits of the second entry
        rawTagBuffer[i + 2] = secondEntry & 0xFF; // The third byte is the low 8 bits of the second entry
    }
}

// This function takes a Sony track number and returns the appropriate sectors in that range in our synthesized HFS/MFS volume
// It returns true on success or false if the track is out of bounds
bool getHFSMFSSectorsForTrack(uint32_t track, DecodedSonyTwiggySector sectors[2][22], File32* imageFile, DiskImageMetadata* metadata) {
    // Start by checking to make sure that the requested track is within the bounds of the image
    if (track > 79) {
        return false;
    }

    // If that check passes, then start by gathering some data about the disk and the sectors we need to return
    bool is800K = metadata->driveType == Drive800; // HFS is only used for 800K disks, MFS is used for 400K disks
    // Iterate through all the tracks up until this point and count how many sectors there are before this track so we know where we are on the disk
    uint32_t sectorsBeforeTrack = 0;
    for (uint32_t i = 0; i < track; i++) {
        // Use the sectorsPerTrack array to get the number of sectors in this track and add it to our count
        // Multiply it by 2 if this is an 800K disk to account for the second side
        sectorsBeforeTrack += (is800K ? 2 : 1) * sectorsPerTrackSony[i];
    }
    // Figure out how many sectors are in this track that we actually need to return; once again, double it for an 800K disk
    uint32_t sectorsInTrack = (is800K ? 2 : 1) * sectorsPerTrackSony[track];

    // Now we can fill in the metadata of our DecodedSonyTwiggySectors
    // We need to fill in the track number, sector number, side number, and format byte for each sector in the track
    // Might as well just iterate through the max of 12 sectors per side since I don't feel like adjusting the bounds depending on the track
    for (uint32_t sector = 0; sector < 12; sector++) {
        for (uint32_t side = 0; side < 2; side++) {
            sectors[side][sector].track = track; // The track number is whatever was passed in
            sectors[side][sector].sector = sector; // The sector number is just the sector loop counter
            sectors[side][sector].side = side; // The side number is the side loop counter
            // The format byte will be 0x02 for a 400K disk or 0x22 for an 800K disk
            sectors[side][sector].format = is800K ? 0x22 : 0x02;
        }
    }

    // Now we can get to the fun part of actually filling in the data for each sector
    // Start by checking if this is a 400K or an 800K disk so that we know whether to use HFS or MFS
    if (is800K) {
        // This is the hard path where we have to use HFS
        // If we end up needing to read real data from the archive, then let's go ahead and do it now in one big read
        // That way, we don't have to waste a ton of time reading one sector at a time later on
        // In an HFS volume, the archive starts at allocation block (sector) 28, so if our sector range includes that or greater, then we need to do a read
        // Make sure to cap the read at the end of the archive though so that we don't read past the end of the file
        uint32_t sectorsToRead = 0;
        uint32_t firstDataSector = 0xFFFFFFFF; // The first sector that needs to contain actual archive data as opposed to synthesized data
        for (uint32_t i = sectorsBeforeTrack; i < sectorsBeforeTrack + sectorsInTrack; i++) {
            if (i >= 28 && i < 28 + allocBlocksUsedHFS) {
                // If this sector is within the range of the archive data, then we need to read it, so increment our sectorsToRead counter
                sectorsToRead++;
                // If this is the first sector that needs to contain actual archive data, then save it so that we can use it as the base address for our read later on
                if (firstDataSector == 0xFFFFFFFF) {
                    firstDataSector = i;
                }
            }
        }
        // If there are any sectors to read, then read them into the rawDataBuffer from diskLib.cpp
        if (sectorsToRead > 0) {
            // Read the blocks from the archive into the rawDataBuffer
            readFragmentedSectors(imageFile, metadata, firstDataSector - 28, rawDataBuffer, sectorsToRead);
        }

        // Now iterate through all of the sectors that we need to fill in and figure out what to do for each one
        for (uint32_t currentSector = sectorsBeforeTrack; currentSector < sectorsBeforeTrack + sectorsInTrack; currentSector++) {            
            // Figure out which side and sector number this is within the track
            uint32_t sectorInTrack = currentSector - sectorsBeforeTrack;
            uint32_t side = sectorInTrack / sectorsPerTrackSony[track];
            uint32_t sector = sectorInTrack % sectorsPerTrackSony[track];

            // Clear the sector's data to 0 first so that anything we don't explicitly fill in will be 0 (including the tags)
            // All writes below this point will be offset by 12 into the data field since the first 12 bytes are the tags
            memset(sectors[side][sector].data, 0, sizeof(sectors[side][sector].data));

            // Now we can fill in the appropriate data for this sector
            if (currentSector == 0 || currentSector == 1) {
                // Sectors 0 and 1 are the boot blocks, which we can just leave at 0
            } else
            if (currentSector == 2 || currentSector == 1598) {
                // Sectors 2 and 1598 are the Master Directory Block, which we can fill in with our synthesized data
                memcpy(sectors[side][sector].data + 12, &masterDirBlockHFS, sizeof(masterDirBlockHFS));
                // There's a little bit of extra work that we need to do here though; some of the fields in the MDB need to be updated
                // First, we ned to change drCrDate to the random value that we generated in initHFSMFSWrapper()
                ((MasterDirectoryBlockHFS*)(sectors[side][sector].data + 12))->drCrDate = __builtin_bswap32(drCrDate);
                // Next, we need to update drAllocPtr to point to the next free allocation block, which depends on the size of the archive
                // The archive starts at allocation block 24, so the next free one is 24 + the number of allocation blocks used by the archive + 1 for the Desktop file
                ((MasterDirectoryBlockHFS*)(sectors[side][sector].data + 12))->drAllocPtr = __builtin_bswap16(24 + allocBlocksUsedHFS + 1);
                // And finally, update drFreeBks to the number of free allocation blocks, which is the total number of allocation blocks (1594) minus the number used
                // The number used includes the 24 used by the system, the 1 used by the Desktop file, and the number used by the archive
                ((MasterDirectoryBlockHFS*)(sectors[side][sector].data + 12))->drFreeBks = __builtin_bswap16(1594 - 24 - 1 - allocBlocksUsedHFS);
            } else if (currentSector == 3) {
                // Sector 3 is the volume bitmap, which contains one bit per allocation block on the disk
                // A 0 means the allocation block is free and a 1 means it's used
                // The first 24 blocks are used by the system, so they're always 1, and then anything after that is dependent on the archive size
                // The MSB represents the first block, and the LSB represents the last block
                // Now set the first 24 bits to 1
                sectors[side][sector].data[12] = 0xFF;
                sectors[side][sector].data[13] = 0xFF;
                sectors[side][sector].data[14] = 0xFF;
                // Now iterate through the number of allocation blocks used by the archive and set those bits to 1 as well
                // Include one extra allocation block after the archive for the Desktop file
                for (uint32_t i = 0; i < allocBlocksUsedHFS + 1; i++) {
                    // Figure out which byte and bit to set
                    uint32_t byteIndex = (24 + i) / 8;
                    uint32_t bitIndex = (24 + i) % 8;
                    // And set the bit to 1
                    sectors[side][sector].data[12 + byteIndex] |= (1 << (7 - bitIndex));
                }
            } else if (currentSector == 4) {
                // Sector 4 is the header node of the extents overflow B-tree
                // This one is really easy since we can just copy in our synthesized data without any modifications
                memcpy(sectors[side][sector].data + 12, &headerNodeExtentsOverflow, sizeof(headerNodeExtentsOverflow));
            } else if (currentSector >= 5 && currentSector <= 15) {
                // Sectors 5-15 are the leaf nodes of the extents overflow B-tree
                // But we don't have any overflowing extents, so just leave this sector as all 0's
            } else if (currentSector == 16) {
                // Sector 16 is the header node of the catalog B-tree
                // As with the extents overflow B-tree, we can just copy in our synthesized data without any changes
                memcpy(sectors[side][sector].data + 12, &headerNodeCatalog, sizeof(headerNodeCatalog));
            } else if (currentSector == 17) {
                // Sector 17 is the leaf node of the catalog B-tree
                // This is the hard one because it's where all of the records for our directory and two files are stored
                // It contains 4 records: the directory record for the root directory, the thread record for the root directory, and the file records for our archive and Desktop files, in that order
                // We're going to have to copy in our data for each of these records, so make a running pointer to the current position we're copying into
                uint32_t currentPosition = 0;
                // Start by copying in the node descriptor for this leaf node, which is used to describe the node and how many records it contains
                memcpy(sectors[side][sector].data + 12 + currentPosition, &leafNodeDescriptor, sizeof(leafNodeDescriptor));
                currentPosition += sizeof(leafNodeDescriptor);
                // Next, copy in the catalog key for the directory record for the root directory
                // Save the current position for the record-offset table later on
                uint16_t dirOffset = currentPosition;
                // Notice that we use the ckrKeyLen field to determine how many bytes to copy since this is a variable-length structure based on the length of the directory name
                // The + 1 is to account for the ckrKeyLen field itself, which isn't included in the length
                memcpy(sectors[side][sector].data + 12 + currentPosition, &dirRecordCatKey, dirRecordCatKey.ckrKeyLen + 1);
                currentPosition += dirRecordCatKey.ckrKeyLen + 1;
                // Now copy in the catalog record for the root directory
                memcpy(sectors[side][sector].data + 12 + currentPosition, &catalogDirRecord, sizeof(catalogDirRecord));
                currentPosition += sizeof(catalogDirRecord);
                // Then comes the catalog key for the root directory's thread record
                // Save the current position for the record-offset table later on
                uint16_t threadOffset = currentPosition;
                memcpy(sectors[side][sector].data + 12 + currentPosition, &threadRecordCatKey, threadRecordCatKey.ckrKeyLen + 1);
                currentPosition += threadRecordCatKey.ckrKeyLen + 1;
                // And the thread record itself
                memcpy(sectors[side][sector].data + 12 + currentPosition, &catalogThreadRecord, sizeof(catalogThreadRecord));
                currentPosition += sizeof(catalogThreadRecord);
                // Next up, we have the catalog keys and records for our two files
                // But the order they're written in differs depending on the filename of the archive; they have to be written in alphabetical order
                // So compare the archive name with "Desktop" to see which one comes first
                // HFS does case-insensitive comparisons, so we need to do the same here
                // Convert to uppercase instead of using strcasecmp so that letters come before charaters like "_" or "]"
                bool desktopComesFirst;
                const char* archiveName = shortenedFilename;
                const char* desktopName = "Desktop";
                while (true) {
                    // Iterate through each character of the two strings and convert them to uppercase
                    uint32_t archiveChar = toupper(*archiveName++);
                    uint32_t desktopChar = toupper(*desktopName++);
                    if (archiveChar != desktopChar) {
                        // If the characters differ, then set desktopComesFirst depending on which one is greater and break
                        desktopComesFirst = archiveChar > desktopChar;
                        break;
                    }
                    if (archiveChar == 0) {
                        // If we reached the end of the archive name and they were identical, then just pick the Desktop file to come first
                        // This should never happen though since our archives have extensions and the Desktop file doesn't
                        desktopComesFirst = true;
                        break;
                    }
                }
                // Now iterate through the two record slots that we need to fill and fill them in the correct order
                uint16_t fileOffsets[2]; // The offsets of the two file records in the two slots; used in the record-offset table later
                for (uint32_t slot = 0; slot < 2; slot++) {
                    fileOffsets[slot] = currentPosition; // Save the start position of this record slot in fileOffsets
                    // Then check to see if this slot is for the Desktop file or the archive file
                    if ((slot == 0 && desktopComesFirst) || (slot == 1 && !desktopComesFirst)) {
                        // If it's slot 0 and the Desktop file comes first, or if it's slot 1 and the archive file comes first, then this slot is for the Desktop file
                        // Start by copying in the same catalog key that we set up for the archive file
                        memcpy(sectors[side][sector].data + 12 + currentPosition, &fileRecordCatKey, sizeof(fileRecordCatKey));
                        // Then fill in the ckrKeyLen, ckrCNameLen, and ckrCName fields for the Desktop file; the name is "Desktop"
                        ((CatalogKeyHFS*)(sectors[side][sector].data + 12 + currentPosition))->ckrKeyLen = (6 + strlen("Desktop")) | 1; // 6 bytes for the fixed-length part of the key plus "Desktop", word-aligned
                        ((CatalogKeyHFS*)(sectors[side][sector].data + 12 + currentPosition))->ckrCNameLen = strlen("Desktop");
                        memcpy(sectors[side][sector].data + 12 + currentPosition + offsetof(CatalogKeyHFS, ckrCName), "Desktop", strlen("Desktop"));
                        currentPosition += ((CatalogKeyHFS*)(sectors[side][sector].data + 12 + currentPosition))->ckrKeyLen + 1;
                        // And now copy in the same file record that we set up for the archive; we'll need to make quite a few changes to it
                        memcpy(sectors[side][sector].data + 12 + currentPosition, &catalogFileRecord, sizeof(catalogFileRecord));
                        // Start with the type and creator in the Finder info; the type is FNDR and the creator is ERIK
                        memcpy(((CatalogFileRecordHFS*)(sectors[side][sector].data + 12 + currentPosition))->filUsrWds.fdType, "FNDR", 4);
                        memcpy(((CatalogFileRecordHFS*)(sectors[side][sector].data +12 + currentPosition))->filUsrWds.fdCreator, "ERIK", 4);
                        // Also set the Finder flags to 0x4000 to mark the file as invisible
                        ((CatalogFileRecordHFS*)(sectors[side][sector].data + 12 + currentPosition))->filUsrWds.fdFlags = __builtin_bswap16(0x4000);
                        // Update the filFlNum (the CNID of this file) to 17; the archive was 16 so we need to increment by 1 for this file
                        ((CatalogFileRecordHFS*)(sectors[side][sector].data + 12 + currentPosition))->filFlNum = __builtin_bswap32(17);
                        // Zero out the start block of the file's data fork (filStBlk) since there is no data fork
                        ((CatalogFileRecordHFS*)(sectors[side][sector].data + 12 + currentPosition))->filStBlk = 0;
                        // We can leave the the logical and physical lengths of the file's data fork at 0 for the same reason
                        // But we do need to fill in the start block, logical length, and physical length of the file's resource fork
                        // The start block is the same as filStBk
                        ((CatalogFileRecordHFS*)(sectors[side][sector].data + 12 + currentPosition))->filRStBlk = __builtin_bswap16(24 + allocBlocksUsedHFS);
                        // The logical length is the size of the Desktop file record
                        ((CatalogFileRecordHFS*)(sectors[side][sector].data + 12 + currentPosition))->filRLgLen = __builtin_bswap32(sizeof(emptyDesktopFile));
                        // And the physical length is 1 allocation block
                        ((CatalogFileRecordHFS*)(sectors[side][sector].data + 12 + currentPosition))->filRPyLen = __builtin_bswap32(512);
                        // Zero out the first extent record for the data fork since there is no data fork and it's got a stray 24 in startBlock from the archive
                        ((CatalogFileRecordHFS*)(sectors[side][sector].data + 12 + currentPosition))->filExtRec[0][0] = 0;
                        // And fill in the first extent record for the resource fork; startBlock is the same as filRStBlk and blockCount is 1
                        ((CatalogFileRecordHFS*)(sectors[side][sector].data + 12 + currentPosition))->filRExtRec[0][0] = __builtin_bswap16(24 + allocBlocksUsedHFS);
                        ((CatalogFileRecordHFS*)(sectors[side][sector].data + 12 + currentPosition))->filRExtRec[0][1] = __builtin_bswap16(1);
                        currentPosition += sizeof(catalogFileRecord);
                    } else {
                        // Otherwise, it's for the archive file; start with the file record's catalog key
                        // This one is a little more complicated than the other catalog keys because we need to fill in the ckrKeyLen, ckrCNameLen, and ckrCName fields based on the archive filename
                        // Start by just copying the template into the sector as-is, in its full un-truncated form
                        memcpy(sectors[side][sector].data + 12 + currentPosition, &fileRecordCatKey, sizeof(fileRecordCatKey));
                        // Copy the truncated 31-byte filename into the ckrCName field of the catalog key
                        memcpy(sectors[side][sector].data + 12 + currentPosition + offsetof(CatalogKeyHFS, ckrCName), shortenedFilename, strlen(shortenedFilename));
                        // Now we can fill in the ckrKeyLen and ckrCNameLen fields based on the length of the filename
                        // If the total length of the catalog key is odd, then we need to add 1 to the ckrKeyLen to word-align the next record
                        // So basically we just need to make sure ckrKeyLen is an odd number
                        uint32_t filenameLength = strlen(shortenedFilename);
                        ((CatalogKeyHFS*)(sectors[side][sector].data + 12 + currentPosition))->ckrKeyLen = (6 + filenameLength) | 1;
                        ((CatalogKeyHFS*)(sectors[side][sector].data + 12 + currentPosition))->ckrCNameLen = filenameLength;
                        // Now we can move the current position forward by the length of the catalog key, which is ckrKeyLen + 1
                        currentPosition += ((CatalogKeyHFS*)(sectors[side][sector].data + 12 + currentPosition))->ckrKeyLen + 1;
                        // Finally, we can copy in the catalog record for our archive file
                        memcpy(sectors[side][sector].data + 12 + currentPosition, &catalogFileRecord, sizeof(catalogFileRecord));
                        // There are several fields that we need to fill in here though, starting with the file's Finder info (the type and creator fields)
                        // We already figured these out in initHFSMFSWrapper, so just copy them in
                        memcpy(((CatalogFileRecordHFS*)(sectors[side][sector].data + 12 + currentPosition))->filUsrWds.fdType, typeCode, 4);
                        memcpy(((CatalogFileRecordHFS*)(sectors[side][sector].data + 12 + currentPosition))->filUsrWds.fdCreator, creatorCode, 4);
                        // Next, we need to fill in the logical and physical lengths of the file's data fork
                        // The logical length is just the size of the archive file, and the physical length is the number of allocation blocks used by the archive times the allocation block size
                        ((CatalogFileRecordHFS*)(sectors[side][sector].data + 12 + currentPosition))->filLgLen = __builtin_bswap32(metadata->imageSize);
                        ((CatalogFileRecordHFS*)(sectors[side][sector].data + 12 + currentPosition))->filPyLen = __builtin_bswap32(allocBlocksUsedHFS * 512);
                        // And one last thing: we need to fill in the first extent record for the file's data fork, which is {startBlock, blockCount}
                        // startBlock is always 24, and blockCount is the number of allocation blocks used by the archive
                        ((CatalogFileRecordHFS*)(sectors[side][sector].data + 12 + currentPosition))->filExtRec[0][0] = __builtin_bswap16(24);
                        ((CatalogFileRecordHFS*)(sectors[side][sector].data + 12 + currentPosition))->filExtRec[0][1] = __builtin_bswap16(allocBlocksUsedHFS);
                        currentPosition += sizeof(catalogFileRecord);
                    }
                }
                // Now that we're at the end of the second file record, we need to write the the record offsets for the 4 records and for free space at the end of the sector
                // This offset table has to start at byte (512 - 2 * (numRecords + 1)) in the sector, NOT immediately after the last record
                uint8_t* offsetTablePointer = sectors[side][sector].data + 12 + 502;
                // First, we write the free space offset, which is currentPosition since that's where the next record would start if we inserted one
                *(uint16_t*)(offsetTablePointer) = __builtin_bswap16(currentPosition);
                // Then we write the offsets of the 4 records in reverse order: slot 1 file record, slot 0 file record, thread record, directory record
                // Start with the two file records
                *(uint16_t*)(offsetTablePointer + 2) = __builtin_bswap16(fileOffsets[1]);
                *(uint16_t*)(offsetTablePointer + 4) = __builtin_bswap16(fileOffsets[0]);
                // Then the thread record
                *(uint16_t*)(offsetTablePointer + 6) = __builtin_bswap16(threadOffset);
                // And finally, the directory record
                *(uint16_t*)(offsetTablePointer + 8) = __builtin_bswap16(dirOffset);
            } else if (currentSector >= 18 && currentSector <= 27) {
                // Sectors 18-27 are the remaining leaf nodes of the catalog B-tree
                // We don't have any more records to store, so these are all 0
            } else if (currentSector == 28 + allocBlocksUsedHFS) {
                // Sector 28 + allocBlocksUsedHFS (allocation block 24 + allocBlocksUsedHFS) is the sector that contains the Desktop file's data
                // So just copy in our synthesized Desktop file data
                memcpy(sectors[side][sector].data + 12, &emptyDesktopFile, sizeof(emptyDesktopFile));
                // There's a field in the Desktop file that should contain the same date/time value of 0xE6F1A700 that we use elsewhere
                // This field mirrors the drLsBkUp field in the MDB, and it's at offset DesktopFile.data[0x31-0x34]
                memcpy(sectors[side][sector].data + 12 + offsetof(DesktopFile, data) + 0x31, &masterDirBlockHFS.drVolBkUp, 4);
                // We also need to stick drCrDate into thte Desktop file at offset DesktopFile.data[0x2D-0x30]
                uint32_t drCrDateBE = __builtin_bswap32(drCrDate);
                memcpy(sectors[side][sector].data + 12 + offsetof(DesktopFile, data) + 0x2D, &drCrDateBE, 4);
            } else if (currentSector >= 28 && currentSector <= 1597) {
                // Sectors 28-1597 are the allocation blocks for the archive file's data fork
                // So we just need to copy the appropriate data from the disk image into here
                // We already read in the data up above, so we just need to copy it into the appropriate sector down here
                // The offset into the rawDataBuffer is currentSector - firstDataSector since firstDataSector is the first sector we read into the buffer
                // But only perform the copy if this sector is actually part of the archive data, not something before or after it
                // We already handled the special case of this being the sector containing the Desktop file right above here, so no need to do that here too
                if (currentSector < 28 + allocBlocksUsedHFS) {
                    memcpy(sectors[side][sector].data + 12, rawDataBuffer + (currentSector - firstDataSector) * 512, 512);
                }
            // We already handled sector 1598 (the alternate MDB) above, so we don't need to worry about that here
            } else if (currentSector == 1599) {
                // Sector 1599 is the last sector of the disk, which isn't used by HFS; it's just all 0's
            } else {
                // If we end up here, then something went wrong and we should probably return false
                return false;
            }
        }
    } else {
        // If we end up here, we lucked out and get to use the incredibly simple MFS filesystem
        // As with HFS, if we need to read any archive data, let's go ahead and get it over with
        // This works exactly the same as HFS, except that the archive starts at sector 16 instead of 28
        uint32_t sectorsToRead = 0;
        uint32_t firstDataSector = 0xFFFFFFFF;
        for (uint32_t i = sectorsBeforeTrack; i < sectorsBeforeTrack + sectorsInTrack; i++) {
            // Compare against allocBlocksUsedHFS instead of allocBlocksUsedMFS because MFS allocation blocks are 1K, but we're reading in 512-byte sectors here
            if (i >= 16 && i < 16 + allocBlocksUsedHFS) {
                sectorsToRead++;
                if (firstDataSector == 0xFFFFFFFF) {
                    firstDataSector = i;
                }
            }
        }
        if (sectorsToRead > 0) {
            readFragmentedSectors(imageFile, metadata, firstDataSector - 16, rawDataBuffer, sectorsToRead);
        }

        // And now, just like HFS, iterate through all the sectors we need to fill in
        for (uint32_t currentSector = sectorsBeforeTrack; currentSector < sectorsBeforeTrack + sectorsInTrack; currentSector++) {
            // Figure out which side and sector number this is within the track
            uint32_t sectorInTrack = currentSector - sectorsBeforeTrack;
            uint32_t side = sectorInTrack / sectorsPerTrackSony[track];
            uint32_t sector = sectorInTrack % sectorsPerTrackSony[track];

            // Clear the sector's data to 0, including the tags
            memset(sectors[side][sector].data, 0, sizeof(sectors[side][sector].data));

            // And now figure out what to do for this sector
            if (currentSector == 0 || currentSector == 1) {
                // As with HFS, sectors 0 and 1 are the boot blocks, which stay at 0
            } else if (currentSector == 2 || currentSector == 798) {
                // Sector 2 or Sector 798 is the first half of the Master Directory Block, which we can fill in with our synthesized data
                // First, copy in the first 512 bytes of the MDB
                memcpy(sectors[side][sector].data + 12, &masterDirBlockMFS, 512);
                // And now modify the fields that need to be updated, starting with the drCrDate that we set to a random value
                ((MasterDirectoryBlockMFS*)(sectors[side][sector].data + 12))->drCrDate = __builtin_bswap32(drCrDate);
                // Next, update drFreeBks to the number of free allocation blocks, which is the total number of allocation blocks (391) minus 1 for the Desktop file minus however many the archive uses
                ((MasterDirectoryBlockMFS*)(sectors[side][sector].data + 12))->drFreeBks = __builtin_bswap16(391 - 1 - allocBlocksUsedMFS);
                // And now for the annoying part: the volume block map, which maps out the allocation blocks on the disk
                // This is only present in the Sector 2 copy of the MDB, not in the Sector 798 copy
                // Each block is represented by 12 bits starting at block 2, where 0 means free, 1 means it's the last block of a file, and any other value is the next allocation block in that file's chain
                // FFF means that the allocation block holds the directory, which is impossible on a 400K disk
                // The entries are packed into 3 bytes for every 2 allocation blocks, so for entries 0x123 and 0x456 it would be stored as 0x12 0x34 0x56
                // This means that, since we have 448 bytes remaining in the sector after the MDB, we can store 298 allocation blocks in sector 2
                // Luckily, we already computed this whole map in initHFSMFSWrapper, and it's stored in rawTagBuffer, so we can just copy in the frst 448 bytes of it
                if (currentSector == 2) {
                    memcpy(sectors[side][sector].data + 12 + offsetof(MasterDirectoryBlockMFS, blkMap), rawTagBuffer, 448);
                }
            } else if (currentSector == 3) {
                // Sector 3 is the second half of the Master Directory Block, which is just a continuation of the volume block map
                // So fill in the remaining allocation block entries
                memcpy(sectors[side][sector].data + 12, rawTagBuffer + 448, 512);
            } else if (currentSector == 4) {
                // Sector 4 contains the directory entries for our archive file and the Desktop file; go ahead and copy them in
                // Let's do the archive file first
                memcpy(sectors[side][sector].data + 12, &directoryEntryMFS, sizeof(directoryEntryMFS));
                // Now we need to fill in some fields based on our ourchive, starting with the type/creator info
                // This works just like HFS
                memcpy(((DirectoryEntryMFS*)(sectors[side][sector].data + 12))->flUsrWds.fdType, typeCode, 4);
                memcpy(((DirectoryEntryMFS*)(sectors[side][sector].data + 12))->flUsrWds.fdCreator, creatorCode, 4);
                // Next, fill in the logical and physical lengths of the file's data fork
                // As with HFS, the logical length is the archive size, and the physical length is how many allocation blocks it uses times the block size
                ((DirectoryEntryMFS*)(sectors[side][sector].data + 12))->flLgLen = __builtin_bswap32(metadata->imageSize);
                ((DirectoryEntryMFS*)(sectors[side][sector].data + 12))->flPyLen = __builtin_bswap32(allocBlocksUsedMFS * 1024);
                // And finally, do the filename length and filename itself, which is a max of 31 characters just like HFS
                ((DirectoryEntryMFS*)(sectors[side][sector].data + 12))->flNamLen = strlen(shortenedFilename);
                memcpy(sectors[side][sector].data + 12 + offsetof(DirectoryEntryMFS, flNam), shortenedFilename, strlen(shortenedFilename));

                // Now let's do the Desktop file; we can just copy the template in again right after the archive file's directory entry
                // Make sure to put it at the correct offset, which is the size of the directory entry record, but trimmed down if the name string doesn't need the full space
                // Plus it has to be word-aligned
                uint32_t desktopOffset = 12 + ((sizeof(directoryEntryMFS) - sizeof(directoryEntryMFS.flNam) + (strlen(shortenedFilename) + 1)) & ~1);
                memcpy(sectors[side][sector].data + desktopOffset, &directoryEntryMFS, sizeof(directoryEntryMFS));
                // We need to change several fields here too; start with the the type/creator info, which is FNDR/ERIK
                memcpy(((DirectoryEntryMFS*)(sectors[side][sector].data + desktopOffset))->flUsrWds.fdType, "FNDR", 4);
                memcpy(((DirectoryEntryMFS*)(sectors[side][sector].data + desktopOffset))->flUsrWds.fdCreator, "ERIK", 4);
                // We also need to set the "invisible" bit in the Finder flags so the file doesn't show up in the Finder
                ((DirectoryEntryMFS*)(sectors[side][sector].data + desktopOffset))->flUsrWds.fdFlags = __builtin_bswap16(0x4000);
                // Next, set the file number to 2 since this is the second file in the directory
                ((DirectoryEntryMFS*)(sectors[side][sector].data + desktopOffset))->flFlNum = __builtin_bswap32(2);
                // Then set the start block of the data fork to 0 since the Desktop file doesn't have a data fork
                // No need to touch the logical length or physical length of the data fork since those are already 0
                ((DirectoryEntryMFS*)(sectors[side][sector].data + desktopOffset))->flStBlk = 0;
                // Next, fill in the start block, logical length, and physical length of the file's resource fork
                // The resource fork's logical length is 0x1C4 bytes, which corresponds to a physical length of 1 allocation block (1024 bytes)
                // And the file starts on the next block after the archive ends
                ((DirectoryEntryMFS*)(sectors[side][sector].data + desktopOffset))->flRStBlk = __builtin_bswap16(2 + allocBlocksUsedMFS);
                ((DirectoryEntryMFS*)(sectors[side][sector].data + desktopOffset))->flRLgLen = __builtin_bswap32(0x1C4);
                ((DirectoryEntryMFS*)(sectors[side][sector].data + desktopOffset))->flRPyLen = __builtin_bswap32(1024);
                // And finally, fill in the filename length and filename itself, which is "Desktop"
                ((DirectoryEntryMFS*)(sectors[side][sector].data + desktopOffset))->flNamLen = strlen("Desktop");
                memcpy(sectors[side][sector].data + desktopOffset + offsetof(DirectoryEntryMFS, flNam), "Desktop", strlen("Desktop"));
            } else if (currentSector >= 5 && currentSector <= 15) {
                // Sectors 5-15 are a continuation of the file directory, but we don't use them so these are all 0
            } else if (currentSector == 16 + 2 * allocBlocksUsedMFS) {
                // Sector 16 + 2 * allocBlocksUsedMFS is the first sector after the end of the archive, which is where the Desktop file lives
                // So copy the Desktop file's resource fork data into this sector
                memcpy(sectors[side][sector].data + 12, &emptyDesktopFile, sizeof(emptyDesktopFile));
                // There's a field in the Desktop file that should contain the same date/time value of 0xE6F1A700 that we use elsewhere
                // This field mirrors the drLsBkUp field in the MDB, and it's at offset DesktopFile.data[0x31-0x34]
                memcpy(sectors[side][sector].data + 12 + offsetof(DesktopFile, data) + 0x31, &masterDirBlockMFS.drLsBkUp, 4);
                // We also need to stick drCrDate into thte Desktop file at offset DesktopFile.data[0x2D-0x30]
                uint32_t drCrDateBE = __builtin_bswap32(drCrDate);
                memcpy(sectors[side][sector].data + 12 + offsetof(DesktopFile, data) + 0x2D, &drCrDateBE, 4);
            } else if (currentSector >= 16 && currentSector <= 797) {
                // Sectors 16-797 are the allocation blocks for the archive's data fork (assuming it's not the Desktop file case from above)
                // As with HFS, we already read in the data up above, so now just move it to the right sector if it's in bounds
                // Use allocBlocksUsedHFS instead of MFS because we're talking in terms of 512-byte sectors here, not 1K MFS blocks
                if (currentSector < 16 + allocBlocksUsedHFS) {
                    memcpy(sectors[side][sector].data + 12, rawDataBuffer + (currentSector - firstDataSector) * 512, 512);
                }
            // We already handled sector 798 (the alternate MDB) above, so we skip it here
            } else if (currentSector == 799) {
                // Sector 799 is the last sector of the disk and is unused by MFS, so it stays at 0's
            } else {
                // Any other sector is invalid, so return false
                return false;
            }
        }
    }
    // If we make it down here, then everything went well and we can return true
    return true;
}