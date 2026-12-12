// This file contains all the type definitions used throughout the ESFloppy codebase
#pragma once

// Pin definitions for both the standalone and LisaFPGA ESFloppies
#define LED 1 // The activity LED
#define OLED_SCL 2 // I2C clock for the OLED
#define RDA 4 // Read data
#define WRD 5 // Write data
#define SNS_PWM_WRPROT 6 // SNS on Twiggy, PWM on Sony, and WRPROT on Disk II and ///
#define SNS SNS_PWM_WRPROT
#define PWM SNS_PWM_WRPROT
#define WRPROT SNS_PWM_WRPROT
#define WRQ 7 // Write request
#define HDS_A2EMUL 8 // HDS on Sony/Twiggy, nothing on Disk II, and /A2EMUL on Disk ///
#define HDS HDS_A2EMUL
#define A2EMUL HDS_A2EMUL
#define PH3 9 // The four stepper motor phase signals; also used for register selection on Sony
#define PH2 10
#define PH1 11
#define PH0 12
#define SD_SCK 41 // The SD card SPI interface
#define SD_MOSI 40
#define SD_MISO 13
#define SD_CS 16
#define MT1_EN35_INT_EXT 17 // MT1 on Twiggy, /EN3.5 on Disk II, and INT/EXT on Disk ///
#define MT1 MT1_EN35_INT_EXT
#define EN35 MT1_EN35_INT_EXT
#define INT_EXT MT1_EN35_INT_EXT
#define MT0_ENABLE3 18 // MT0 on Twiggy and /ENABLE3 on Disk ///
#define MT0 MT0_ENABLE3
#define ENABLE3 MT0_ENABLE3
#define DR1_ENABLE1 21 // /DR1 on Sony and Twiggy, /ENABLE1 on Disk II and ///
#define DR1 DR1_ENABLE1
#define ENABLE1 DR1_ENABLE1
#define DR0_ENABLE2 33 // /DR0 on Twiggy, /ENABLE2 on Disk II and ///
#define DR0 DR0_ENABLE2
#define ENABLE2 DR0_ENABLE2
#define PREV 34 // The UI navigation buttons
#define SEL 35
#define NEXT 36
#define LISAFPGA_SENSE 37 // A sense pin we use to figure out if we're a standalone ESFloppy or a LisaFPGA ESFloppy; pulled low on LisaFPGA and high on standalone
#define OLED_SDA 46 // I2C data for the OLED

// The sizes of the data and tags on 400K and 800K disks
#define DATA_SIZE_400K 409600
#define DATA_SIZE_800K 819200
#define TAG_SIZE_400K 9600
#define TAG_SIZE_800K 19200

// Same for Twiggy disks
#define DATA_SIZE_TWIGGY 871424
#define TAG_SIZE_TWIGGY 20424

// The total number of sectors on a 400K and 800K disk
#define SECTOR_COUNT_400K 800
#define SECTOR_COUNT_800K 1600

// The max size of a StuffIt archive that we can fit within an 800K HFS-formatted image
#define MAX_ARCHIVE_SIZE_800K 803328
// And the max size that we can fix in a 400K MFS-formatted image
#define MAX_ARCHIVE_SIZE_400K 399360

#define DISK_II_6AND2_SIZE 143360 // The size of a 6-and-2 encoded Disk II (or ///) image in bytes
#define DISK_II_5AND3_SIZE 116480 // And the same for a 5-and-3 encoded Disk II image

// A dc42 image is a 400K image if the encoding byte is 0
#define DC42_400K_ENCODING 0x00
// It's 800K if the encoding byte is 1
#define DC42_800K_ENCODING 0x01
// And it's a Twiggy image if the encoding byte is 0x54
#define DC42_TWIGGY_ENCODING 0x54

// The size of each GCR-encoded sector in bits
#define BITS_PER_SECTOR (sizeof(GcrSonyTwiggySector) * 8)

// The header and data prologues for a GCR sector
#define HEADER_PROLOGUE 0xD5AA96
#define DATA_PROLOGUE 0xD5AAAD

// The timings (in CPU cycles) for the various bit reception cells during a write operation
// These are used to determine what bit pattern was sent by the Lisa based on the time between edges on WRD
#define BIT_TIME_1 717 // 2us with some tolerance (1.5 bit cells)
#define BIT_TIME_01 1195 // 4us with some tolerance (2.5 bit cells)
#define BIT_TIME_001 1673 // 6us with some tolerance (3.5 bit cells)

// The number of bit cells that make up a Disk II (or ///) track
#define DISK_II_TRACK_CELLS 51200
// The size of the buffer that we use to hold the GCR-encoded data for a Disk II track (in bytes)
// This is just the size of trackBufferDecoded since we're reusing it from Sony mode
#define DISK_II_TRACK_BUFFER_SIZE 23232
// Despite the track buffer being large, we only allow a track to be a smaller subset of that size so that we don't waste time copying a huge buffer all the time
#define DISK_II_MAX_TRACK_SIZE 8192
// The max number of bits that we can store in a Disk II track
// It's not 8192 * 8 because that overflows a uint16_t, so we subtract 8
#define DISK_II_MAX_TRACK_BITS ((DISK_II_MAX_TRACK_SIZE * 8) - 8)

// The size (in bytes) of a single track in a NIB image
#define NIB_TRACK_SIZE_BYTES 6656


// The number of bit cells that make up a 6-and-2 Disk II sector, and a 5-and-3 sector
#define DISK_II_SECTOR_CELLS_6AND2 3084
#define DISK_II_SECTOR_CELLS_5AND3 3835

// "MEOW" in ASCII; a magic number we write to RTC memory to indicate that NVS needs to be rewritten
#define RTC_MAGIC_NUMBER 0x4d454f57

// The maximum number of fragments that we can support for a disk image
#define MAX_IMAGE_FRAGMENTS 64

// LUTs describing the drive geometry and tachometer pulse counts for the various different drive types that we support
// Go check geometry.cpp for the actual definitions and meanings of these arrays
extern uint32_t sectorsPerTrackSony[80];
extern uint32_t sectorsPerTrackTwiggy[46];
extern const uint32_t tachPulsesPerTrackMac[80];
extern const uint32_t tachDividerPerTrackMac[80];
extern const uint32_t tachPulsesPerTrackMacFlutter[80];
extern const uint32_t tachDividerPerTrackMacFlutter[80];
extern const uint32_t tachPulsesPerTrackLisa[80];
extern const uint32_t tachDividerPerTrackLisa[80];

// This enum defines the different commands that we can send to the SD card task that runs on the other core
enum SdTaskCommand {
    READ_TRACK, // Just read a track and encode it to GCR
    WRITE_READ_TRACK, // Write out a track and then read in another
    READ_BLOCK, // Read a 512-byte block from the image
    WRITE_BLOCK, // Write a 512-byte block to the image
    CLOSE_IMAGE, // Close disk image file with closeImage()
};

// This struct is used to pass data to the SD card task
struct SdTaskInterface {
    uint32_t writeTrack; // What track (or LBA in the case of DCD/SmartPort) to write
    uint32_t readTrack; // What track (or LBA) to read
    uint32_t writeDrive; // What drive we want to write writeTrack to
    uint32_t readDrive; // What drive we want to read readTrack from
    SdTaskCommand command; // What command to execute
    bool start; // We set this high to tell the task to start processing our requect
    bool finished; // The task sets this high when it's finished processing our request
    uint32_t resultCode; // A result code that the task can set to indicate success or failure of the command
    bool initDone; // This goes high when the task is done initializing itelf
};

// A decoded sector is super simple: just the track, sector, side, format, and 524 bytes of data
// The only one of these that even needs explanation is the format byte, which is as follows for a Sony disk:
// Bits [4:0] - Interleave factor: 2 = 2:1 interleave, 4 = 4:1 interleave
// Bit 5 - Set if double-sided disk, clear if not
// Bits [7:6] - Always 0 because GCR only uses 6 bits and this byte gets transferred as-is in the sector header
// The interpretation for a Twiggy disk is significantly simpler; it can only be 0, 1, or 2, representing which computer the disk was formatted for
// 0 means Apple II or ///, 1 means Lisa, and 2 means Mac, so realistically all we'll ever see is 1
struct DecodedSonyTwiggySector {
    uint8_t track;
    uint8_t sector;
    uint8_t side;
    uint8_t format;
    uint8_t data[524];
};

// A GCR-encoded sector is a lot more complex, since it has all the sync bytes, prologues, epilogues, checksums, and GCR-encoded data
// Conveniently enough, the GCR sector encoding is identical between Sony and Twiggy disks
// The only difference is the interpretation of a few of the header fields
struct GcrSonyTwiggySector {
    // First there's a header that comes before the data itself; it contains info about the sector
    // Before the header though, there are 6 sync bytes that the floppy state machine looks for to get in sync
    // But we need an inter-sector gap to make sure that the FDC is able to keep up at higher interleaves, so do 50 bytes instead
    uint8_t headerSync[75] = {0xFF, 0x3F, 0xCF, 0xF3, 0xFC, 0xFF, 0x3F, 0xCF, 0xF3, 0xFC, 0xFF, 0x3F, 0xCF, 0xF3, 0xFC, 0xFF, 0x3F, 0xCF, 0xF3, 0xFC, 0xFF, 0x3F, 0xCF, 0xF3, 0xFC, 0xFF, 0x3F, 0xCF, 0xF3, 0xFC, 0xFF, 0x3F, 0xCF, 0xF3, 0xFC, 0xFF, 0x3F, 0xCF, 0xF3, 0xFC, 0xFF, 0x3F, 0xCF, 0xF3, 0xFC, 0xFF, 0x3F, 0xCF, 0xF3, 0xFC, 0xFF, 0x3F, 0xCF, 0xF3, 0xFC, 0xFF, 0x3F, 0xCF, 0xF3, 0xFC, 0xFF, 0x3F, 0xCF, 0xF3, 0xFC, 0xFF, 0x3F, 0xCF, 0xF3, 0xFC, 0xFF, 0x3F, 0xCF, 0xF3, 0xFC};
    // And then a prologue to mark the start of the header
    uint8_t headerPrologue[3] = {0xD5, 0xAA, 0x96};
    // Then the actual header fields; first we have the low 6 bits of the Sony track number (which is the whole track number for a Twiggy)
    // Remember, everything here must fit in 6 bits since this is GCR-encoded data
    uint8_t loTrack;
    // Then we have the sector number
    uint8_t sector;
    // Then a byte that contains the high bit of the track number as well as the side number for Sony, and just the side number for Twiggy
    // For Sony, the side number (0 = side 0, 1 = side 1) is in bit 5, and the high track bit is in bit 0, all other bits are 0
    // For Twiggy, the side number is in bit 0, all other bits are 0
    uint8_t hiTrackSide;
    // Then we have the format byte, which has different meanings between Sony and Twiggy, as described with DecodedSonyTwiggySector above
    uint8_t format;
    // The header checksum is next, and it's just a simple XOR of the previous four header bytes
    uint8_t headerChecksum;
    // Finally, we have an epilogue to mark the end of the header
    uint8_t headerEpilogue[3] = {0xDE, 0xAA, 0xFF}; // Epilogue is only 2 bytes, the third is the don't care "heads off" byte
    // Then another set of 6 sync bytes to mark the start of the data field
    uint8_t dataSync[6] = {0xFF, 0x3F, 0xCF, 0xF3, 0xFC, 0xFF};
    // A data prologue
    uint8_t dataPrologue[3] = {0xD5, 0xAA, 0xAD};
    // And then the sector number again for some reason (not sure why they put it here and in the header)
    uint8_t sector_again;
    // And finally the data itself, which is 699 bytes of GCR-encoded data (corresponding to 524 bytes of decoded data)
    uint8_t data[699];
    // Then a 4-byte checksum which is just a simple sum of all the data bytes
    uint8_t dataChecksum[4];
    // And last but not least, a data epilogue
    uint8_t dataEpilogue[3] = {0xDE, 0xAA, 0xFF}; // Epilogue is only 2 bytes, the third is the don't care "heads off" byte
};

// This struct represents a SmartPort packet
struct SmartPortPacket {
    uint8_t selfSync[6]; // The FF 3F CF F3 FC FF self-sync sequence that we know and love from GCR
    uint8_t PBEGIN; // The 0xC3 PBEGIN byte indicating the start of the packet
    uint8_t DEST; // The destination of the packet; 0x80 for the host 0x81+ for the drives
    uint8_t SRC; // The source of the packet; encoded the same as DEST
    uint8_t TYPE; // The packet type; 0x80 for command packets, 0x81 for status packets, and 0x82 for data packets (or 0xC0, 0xC1, 0xC2 for their extended versions)
    uint8_t AUX; // This is 0x80 for a normal packet or 0xC0 for an extended one
    uint8_t STAT; // The status byte; always 0x80 in command packets, but we can modify it to set our status in responses
    uint8_t ODDCNT; // 0x80 | the number of (decoded) bytes in the odd group
    uint8_t GRP7CNT; // 0x80 | the number of 7 (decoded)-byte groups in the packet
    // The actual data of the packet; 591 bytes of encoded data (or 517 decoded) in the worst case of 73 groups and 6 odd bytes
    // Plus 2 bytes for the checksum and 1 for the 0xC8 PEND
    uint8_t data[594];
};

// The different status codes that we can return to the host in the STAT field of a SmartPort status packet
// I'm including the 0x80 bit in the enum values so we don't have to set it when we actually set the STAT field
enum SPStatus {
    Status_OK = 0x80,
    Status_BADCMD = 0x81,
    Status_BUSERR = 0x86,
    Status_BADCTL = 0xA1,
    Status_IOERROR = 0xA7,
    Status_NOWRITE = 0xAB,
    Status_BADBLOCK = 0xAD,
    Status_DISKSW = 0xAE,
    Status_OFFLINE = 0xAF,
    Status_CHAINEND = 0xFF
};

// An enum for the different types of ejects that can be requested from the UI
enum EjectType {
    EjectNone, // No eject requested
    EjectNormal, // A normal eject (pressing the Twiggy eject button)
    EjectForce // A force eject (ripping the disk out of a Sony or Twiggy drive)
};

// A struct that contains some parameters related to a track
// The only reason we really need this is because we need to pass these to a couple different functions
// And it would be a pain to pass them all individually
struct TrackParams {
    uint32_t drive; // Which drive we're currently working with (0 = upper Twiggy, 1 = lower Twiggy/Sony)
    bool motorOn; // Whether the motor is on or not
    bool pendingDispatch; // A flag that indicates whether there's a pending command to dispatch to the SD card task
    int32_t currentTrack; // The track number we're currently on; signed so that we can reach Twiggy track -1
    bool side; // The side of the disk we're currently on
    bool trackChanged; // A flag that indicates whether the track has changed since the last time we checked
    EjectType ejectRequested; // Whether (and what kind of) eject the user has requested from the UI
};

// A struct that contains the current state of the track buffer and which drive owns it
struct BufferStatus {
    int32_t bufferOwnerTrack; // Which track currently owns the track buffer
    uint32_t bufferOwnerDrive; // Which drive currently owns the track buffer
    bool bufferDirty; // Whether the track buffer is dirty and needs to be written out
    uint32_t stashCount; // How many sectors are currently stashed and not yet written into the buffer
    bool loadPending; // Whether a load of the staging buffer into the live buffer is pending (for Disk II and ///)
};

// An enum for whether the drive is a 400K Sony, 800K Sony, Twiggy, DCD (Hard Disk 20), SmartPort, or Disk II
enum DriveType {
    Drive400 = 0,
    Drive800 = 1,
    DriveTwiggy = 2,
    DriveDCD = 3,
    DriveSmartPortHD = 4,
    DriveSmartPortFD = 5,
    DriveDiskII = 6
};

// Another enum for the different systems that we support: Mac, Lisa, and Apple II and ///
enum SystemType {
    SystemMac = 0,
    SystemLisa = 1,
    SystemAppleIIandIII = 2
};

// One for the image format
enum ImageType {
    DC42, // Disk Copy 4.2; only for Sony/Twiggy
    RAW, // Raw; for Sony/Twiggy, DCD, and SmartPort
    ARCHIVE, // StuffIt/BinHex/MacBinary archive; only for Sony
    APM, // Apple Partition Map; for DCD only
    RAW_PO, // Disk II and /// ProDOS order
    RAW_DO, // Disk II and /// DOS order
    RAW_5and3, // Disk II 5-and-3 encoding; always DOS order by definition
    NIB, // Disk II and /// NIB images
    WOZ, // WOZ images; for Disk II and /// only
};

// And one for the head step direction, in (towards spindle) or out (away from spindle)
enum StepDirection {
    IN = false,
    OUT = true
};

// And yet another for what state of a write operation we're in
enum WriteState {
    PROLOGUE, // We're still searching for the prologue
    HEADER, // It was a header prologue, so we're now reading the header
    DATA // It was a data prologue, so we're now reading the data
};

// Another enum for the different emulation modes that we can be in
enum EmulMode {
    ModeSonyLisa, // Sony drive for Lisa
    ModeSonyMac, // Sony drive for Mac
    ModeTwiggy, // Twiggy drive (presumably for Lisa unless you're lucky enough to have a Twiggy Mac)
    ModeDCD, // DCD drive (Hard Disk 20)
    ModeSmartPortHD, // SmartPort hard drive
    ModeSmartPortFD, // SmartPort floppy drive
    ModeSingleDiskII, // Single disk II drive
    ModeDualDiskII, // Dual disk II drive
    ModeIntDisk3, // Internal Disk III drive
    ModeExtDisk3 // External Disk III drive
};

// An enum for the different results that can happen when we try to open a disk image
enum OpenResult {
    ResultSuccess, // The image was opened successfully
    ResultFailedOpen, // The image file failed to open (the disk->open call failed)
    ResultTooFragmented, // The image file is too fragmented to be used (more than MAX_IMAGE_FRAGMENTS fragments)
    ResultInvalidTagSize, // The tag size in the DC42 header is invalid for the given disk type
    ResultInvalidDiskEncoding, // The disk encoding is invalid for the given disk type
    ResultInvalidDiskFormat, // The disk format in the DC42 header is invalid for a Twiggy image
    ResultDARTNotSupported, // The image is an (unsupported) DART image
    ResultInvalidImageSize, // The image size isn't valid for any supported drive type
    ResultBadPartitionMap, // The image has a bad APM partition map (for DCD images)
    ResultNoHFSPartition, // The image has a good partition map but no valid HFS partition (for DCD images)
    ResultWozBadHeader, // The WOZ image has a bad header
    ResultWozFluxNotSupported, // The image is a WOZ image with a FLUX block, which we don't support
    ResultWozWrongDiskType, // The WOZ image has a disk type of 3.5" instead of 5.25"
    ResultWozTrackTooLarge, // The WOZ image has a track that is too large to fit in our track buffer
    ResultWozBadCRC, // The WOZ image has a bad CRC in the header
};

// The structure of a DC42 disk image header
struct DC42Header {
    uint8_t nameLength;
    char volumeName[63];
    uint32_t dataSize;
    uint32_t tagSize;
    uint32_t dataChecksum;
    uint32_t tagChecksum;
    uint8_t diskEncoding;
    uint8_t diskFormat;
    uint16_t dc42Magic;
};

// The INFO block of a WOZ disk image
struct WozInfoBlock {
    // Everything from here to the next comment is present in all WOZ versions (1, 2, and 3)
    char blockID[4]; // The block ID, which is always "INFO"
    uint32_t blockSize; // The size of the block; should be 60 for the INFO block
    uint8_t version; // The WOZ file version; either 1, 2, or 3
    uint8_t diskType; // The disk type; 1 for 5.25" or 2 for 3.5"
    uint8_t writeProtected; // 1 if the disk is write-protected, 0 if not
    uint8_t synchronized; // 1 if the disk was imaged with cross-track synchronization, 0 if not
    uint8_t cleaned; // 1 if the image was cleaned of fake/noisy bits and had them replaced with 0's, 0 if not
    char creator[32]; // The name of the program that created the WOZ image; space-padded
    // Everything from here to the next comment is present in WOZ versions 2 and 3, but not version 1
    uint8_t diskSides; // The number of sides on the disk; 1 for single-sided or 2 for double-sided
    uint8_t bootSectorFormat; // The format of the boot sector; 0 for unknown, 1 for 16-sector, 2 for 13-sector, and 3 for both
    uint8_t optimalBitTiming; // The optimal bit cell for the disk in increments of 125ns, so 32 is the standard 4us
    uint16_t compatibleHardware; // 0x0001 means Apple II and 0x0080 means Apple ///; we don't really care about this field much
    uint16_t requiredRAM; // The amount of RAM needed to use the disk image; we don't care about this one either
    uint16_t largestTrack; // The size of the largest track in 512-byte blocks
    // Everything from here to the end of the struct is present in WOZ version 3, but not versions 1 or 2
    uint16_t fluxBlock; // The block number of the FLUX block, or 0 if it doesn't exist
    uint16_t largestFluxTrack; // The size of the largest track in the FLUX block in 512-byte blocks, or 0 if it doesn't exist
    uint8_t reserved[10]; // Reserved; should be 0's
};

// A single quarter-track entry in the TRKS block of a WOZ2+ disk image
struct WozTrackEntry {
    uint16_t startBlock; // The starting block of the track in the file
    uint16_t blockCount; // The number of blocks that make up the track
    uint32_t bitCount; // The number of bits in the track; it may not completely fill the last block
};

// A single quarter-track entry in a WOZ1 disk image
struct Woz1TrackEntry {
    uint8_t trackData[6646]; // The track data itself, which is always 6646 bytes long; no variable-length fields here like in WOZ2+
    uint16_t bytesUsed; // The number of bytes out of those 6646 that are actually used
    uint16_t bitCount; // The number of bits in the track; it may not completely fill the last byte in bytesUsed
    uint16_t splicePoint; // The bit index into trackData of the first bit of the track; FFFF if there isn't one
    uint8_t spliceNibble; // A nibble to insert at the splice point; only used if splicePoint isn't FFFF
    uint8_t spliceBitCount; // The number of bits in spliceNibble that we actually insert; only used if splicePoint isn't FFFF
    uint16_t reserved; // I don't think I need to explain this one
};

// The TMAP/TRKS block of a WOZ2+ disk image
struct WozTrackTable {
    char tmapBlockID[4]; // The block ID, which is always "TMAP"
    uint32_t tmapBlockSize; // The size of the TMAP block; should be 160
    uint8_t tmap[160]; // The track map itself, which is a 160-byte array where each byte is the index of the corresponding quarter-track in the TRKS block
    char trksBlockID[4]; // The block ID, which is always "TRKS"
    uint32_t trksBlockSize; // The size of the TRKS block; should be 1280 plus however big all of the track data is
    WozTrackEntry trks[160]; // The 160 track entries themselves, one per quarter track
};

// The header of a 2MG disk image
struct TwoMGHeader {
    char signature[4]; // The 2MG signature, which is always "2IMG"
    char creator[4]; // The creator of the image
    uint16_t headerSize; // The size of the header in bytes; should be 64 but is occasionally 52
    uint16_t version; // The version of the 2MG format; should be 1
    uint32_t imageFormat; // The format of the disk image; 0 for DO, 1 for PO, and 2 for raw NIB-style flux
    uint32_t flags; // Some image flags; bit 31 is write-protect, bit 8 is "volume field valid", and bits [7:0] are the volume number (if bit 8 is set)
    uint32_t proDosBlocks; // The number of 512-byte ProDOS blocks in the image; should be 0 unless imageFormat is 1
    uint32_t dataOffset; // The byte offset from the start of the file at which the actual image data begins; normally 64
    uint32_t dataLength; // The length of the image data in bytes
    uint32_t commentOffset; // The byte offset from the start of the file at which the comment data begins, or 0 if there are no comments
    uint32_t commentLength; // The length of the comment data in bytes, or 0 if there are no comments
    uint32_t creatorOffset; // The byte offset from the start of the file at which the creator data begins, or 0 if there is no creator data
    uint32_t creatorLength; // The length of the creator data in bytes, or 0 if there is no creator data
    uint32_t reserved[4]; // Reserved; should be 0's
};

// This struct respresents a single fragment of a file on the SD card
struct FileFragment {
    uint32_t startSector; // The starting physical sector of this fragment on the SD card
    uint32_t fileSector;  // The sector number of the file at which this fragment begins
};

// A struct that contains all the current disk image's metadata
// So the dc42 header, but also the image type, drive type, whether tags are present, whether a disk is inserted, and drive index
struct DiskImageMetadata {
    DC42Header header;
    ImageType imageType;
    DriveType driveType;
    SystemType systemType;
    bool tagsPresent;
    bool diskInserted = false;
    bool readOnly; // Whether or not the disk is read-only
    FileFragment fragTable[MAX_IMAGE_FRAGMENTS]; // The table of file fragments for the disk image; we support up to MAX_IMAGE_FRAGMENTS fragments
    uint32_t partitionStart; // The starting byte address of the HFS partition in an APM image, or of the data section of a 2MG image in Disk II mode
    uint32_t partitionSize; // The size of the partition in bytes; for all non-APM and 2MG images, this is the same as imageSize
    char partitionName[33]; // The name of the HFS partition in the disk image; also only for APM-format images in DCD mode
    uint32_t imageSize; // The size of the entire disk image file in bytes
    uint32_t driveIndex; // The index of the drive that this disk image is currently inserted into
    uint8_t volumeNumber; // The volume number of this Disk II or /// disk
    uint16_t* disk2TrackBitCounts; // A pointer to the array of bit counts for each track in a Disk II image; they're constant for all Disk II images except WOZ
    // The following fields are only used for WOZ images
    uint32_t wozVersion; // The version of the WOZ image; 1, 2, or 3
    uint32_t wozOptimalBitTiming; // The optimal bit timing, in increments of 125ns
    bool wozSynchronized; // Whether the WOZ image was imaged with cross-track synchronization
    bool wozCleaned; // Whether the WOZ image was cleaned of fake/noisy bits and had them replaced with 0's
    uint32_t wozBootSectorFormat; // The format of the boot sector; 0 for unknown, 1 for 16-sector, 2 for 13-sector, and 3 for both
    uint8_t* wozTmap; // A pointer to the TMAP of the WOZ image
};

// We can't pass multiple parameters to a task, so we need to make a struct to hold all the parameters that we want to pass to the SD task
struct SdTaskParams {
    volatile SdTaskInterface* sdTaskInterface; // A pointer to the SdTaskInterface struct is the first param
    GcrSonyTwiggySector (&trackBufferGCR)[2][22]; // We also need to pass in references to the two track buffers
    DecodedSonyTwiggySector (&trackBufferDecoded)[2][22];
    DiskImageMetadata* diskMetadata[4]; // A pointer to the disk metadata structs for each drive
};

// This is the ConfigSettings struct that holds all of ESFloppy's configuration settings
// They're all stored in non-volatile storage so that they persist across power cycles
struct ConfigSettings {
    uint32_t emulMode; // The emulation mode that ESFloppy is currently in
    uint32_t brightness; // The brightness of the OLED
    bool dimDisplay; // Whether or not the OLED should be dimmed after a period of inactivity
};

// A struct representing everything that gets staged to RTC memory in preparation for writing to NVS on the next boot
struct RTCStaging {
    uint32_t magicNumber; // The RTC_MAGIC_NUMBER indicating that the settings here are valid and need to be written to NVS on the next boot
    ConfigSettings settings; // The configuration settings themselves
};

// A struct representing the parsed config settings from the config file that stores the persistent DCD/SmartPort/Disk ][/Disk /// disk assignments
struct DiskConfig {
    char dcdImagePaths[4][1024]; // The paths to the disk images for the four DCD drives; an empty string means no disk
    uint32_t dcdPathStatus[4]; // The status of each of the DCD paths; 0 means all is well, 1 means the path isn't set, 2 means it's set but the file doesn't exist, 3 means the file exists but is a duplicate of another image already loaded, and 4 means the file exists but is not contiguous
    char spHdImagePaths[4][1024]; // And the same for the SmartPort hard drives
    uint32_t spHdPathStatus[4];
    char spFdImagePaths[4][1024]; // SmartPort floppy drives
    uint32_t spFdPathStatus[4];
    char disk2ImagePaths[4][1024]; // Disk ][ drives
    uint32_t disk2PathStatus[4];
    char disk3ImagePaths[4][1024]; // And Disk /// drives
    uint32_t disk3PathStatus[4];
};