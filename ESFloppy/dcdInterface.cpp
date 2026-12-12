#include <Arduino.h>
#include "dcdUtils.h"
#include "SDTask.h"
#include "types.h"

// This source file contains all of the source code for ESFloppy's DCD (Directly-Connected Disk) emulation mode
// The only DCD known to exist is the Hard Disk 20, but we'll just emulate the protocol and accept disks of any size

// These are the icons for our four DCD drives; each icon displays a different number on it to indicate the drive
// All icons are 32x32 in row-major order (as you'd expect) with 4 bytes per row and the MSB being the leftmost pixel
// Like the Lisa, a 1 bit means black and a 0 bit means white
// You also have to have a mask for each icon that indicates which pixels are opaque and which are transparent; a 1 bit means opaque
const uint8_t dcdIcons[4][128] = {
    {
        // Drive 1
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x70, 0x00, 0x00, 0x00, 0x78,
        0x00, 0x00, 0x00, 0x7C, 0x20, 0x20, 0x00, 0x3C,
        0x30, 0x60, 0x00, 0x1E, 0x3F, 0xE0, 0x00, 0x0E,
        0x3F, 0xE0, 0x00, 0x0E, 0x3F, 0xEF, 0xF8, 0x0E,
        0x7F, 0xFF, 0xFE, 0x0E, 0x77, 0x7F, 0xFF, 0x9E,
        0x77, 0x7F, 0xFF, 0xFE, 0x7F, 0xFF, 0xFF, 0xFE,
        0x7D, 0xFF, 0xFF, 0xFC, 0x3A, 0xFF, 0xFF, 0xF8,
        0x1F, 0xFF, 0xFF, 0xF0, 0x0F, 0xFF, 0xFF, 0xE0,
        0x01, 0xFF, 0xFF, 0xC0, 0x7F, 0xFF, 0xFF, 0xFE,
        0x80, 0x00, 0x00, 0x01, 0x80, 0x00, 0x00, 0x21,
        0x80, 0x00, 0x00, 0x61, 0x80, 0x00, 0x00, 0x21,
        0x80, 0x00, 0x00, 0x21, 0x80, 0x00, 0x00, 0x21,
        0x8C, 0x00, 0x00, 0x21, 0x80, 0x00, 0x00, 0x71,
        0x80, 0x00, 0x00, 0x01, 0x7F, 0xFF, 0xFF, 0xFE,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    },
    {
        // Drive 2
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x70, 0x00, 0x00, 0x00, 0x78,
        0x00, 0x00, 0x00, 0x7C, 0x20, 0x20, 0x00, 0x3C,
        0x30, 0x60, 0x00, 0x1E, 0x3F, 0xE0, 0x00, 0x0E,
        0x3F, 0xE0, 0x00, 0x0E, 0x3F, 0xEF, 0xF8, 0x0E,
        0x7F, 0xFF, 0xFE, 0x0E, 0x77, 0x7F, 0xFF, 0x9E,
        0x77, 0x7F, 0xFF, 0xFE, 0x7F, 0xFF, 0xFF, 0xFE,
        0x7D, 0xFF, 0xFF, 0xFC, 0x3A, 0xFF, 0xFF, 0xF8,
        0x1F, 0xFF, 0xFF, 0xF0, 0x0F, 0xFF, 0xFF, 0xE0,
        0x01, 0xFF, 0xFF, 0xC0, 0x7F, 0xFF, 0xFF, 0xFE,
        0x80, 0x00, 0x00, 0x01, 0x80, 0x00, 0x00, 0x71,
        0x80, 0x00, 0x00, 0x89, 0x80, 0x00, 0x00, 0x09,
        0x80, 0x00, 0x00, 0x11, 0x80, 0x00, 0x00, 0x21,
        0x8C, 0x00, 0x00, 0x41, 0x80, 0x00, 0x00, 0xF9,
        0x80, 0x00, 0x00, 0x01, 0x7F, 0xFF, 0xFF, 0xFE,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    },
    {
        // Drive 3
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x70, 0x00, 0x00, 0x00, 0x78,
        0x00, 0x00, 0x00, 0x7C, 0x20, 0x20, 0x00, 0x3C,
        0x30, 0x60, 0x00, 0x1E, 0x3F, 0xE0, 0x00, 0x0E,
        0x3F, 0xE0, 0x00, 0x0E, 0x3F, 0xEF, 0xF8, 0x0E,
        0x7F, 0xFF, 0xFE, 0x0E, 0x77, 0x7F, 0xFF, 0x9E,
        0x77, 0x7F, 0xFF, 0xFE, 0x7F, 0xFF, 0xFF, 0xFE,
        0x7D, 0xFF, 0xFF, 0xFC, 0x3A, 0xFF, 0xFF, 0xF8,
        0x1F, 0xFF, 0xFF, 0xF0, 0x0F, 0xFF, 0xFF, 0xE0,
        0x01, 0xFF, 0xFF, 0xC0, 0x7F, 0xFF, 0xFF, 0xFE,
        0x80, 0x00, 0x00, 0x01, 0x80, 0x00, 0x00, 0xF1,
        0x80, 0x00, 0x00, 0x09, 0x80, 0x00, 0x00, 0x09,
        0x80, 0x00, 0x00, 0x71, 0x80, 0x00, 0x00, 0x09,
        0x8C, 0x00, 0x00, 0x09, 0x80, 0x00, 0x00, 0xF1,
        0x80, 0x00, 0x00, 0x01, 0x7F, 0xFF, 0xFF, 0xFE,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    },
    {
        // Drive 4
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x70, 0x00, 0x00, 0x00, 0x78,
        0x00, 0x00, 0x00, 0x7C, 0x20, 0x20, 0x00, 0x3C,
        0x30, 0x60, 0x00, 0x1E, 0x3F, 0xE0, 0x00, 0x0E,
        0x3F, 0xE0, 0x00, 0x0E, 0x3F, 0xEF, 0xF8, 0x0E,
        0x7F, 0xFF, 0xFE, 0x0E, 0x77, 0x7F, 0xFF, 0x9E,
        0x77, 0x7F, 0xFF, 0xFE, 0x7F, 0xFF, 0xFF, 0xFE,
        0x7D, 0xFF, 0xFF, 0xFC, 0x3A, 0xFF, 0xFF, 0xF8,
        0x1F, 0xFF, 0xFF, 0xF0, 0x0F, 0xFF, 0xFF, 0xE0,
        0x01, 0xFF, 0xFF, 0xC0, 0x7F, 0xFF, 0xFF, 0xFE,
        0x80, 0x00, 0x00, 0x01, 0x80, 0x00, 0x00, 0x11,
        0x80, 0x00, 0x00, 0x31, 0x80, 0x00, 0x00, 0x51,
        0x80, 0x00, 0x00, 0x91, 0x80, 0x00, 0x00, 0xF9,
        0x8C, 0x00, 0x00, 0x11, 0x80, 0x00, 0x00, 0x11,
        0x80, 0x00, 0x00, 0x01, 0x7F, 0xFF, 0xFF, 0xFE,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    }
};

// Here are the masks that I was talking about
const uint8_t dcdIconMasks[4][128] = {
    {
        // Drive 1
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x70, 0x00, 0x00, 0x00, 0x78,
        0x00, 0x00, 0x00, 0x7C, 0x20, 0x20, 0x00, 0x3C,
        0x30, 0x60, 0x00, 0x1E, 0x3F, 0xE0, 0x00, 0x0E,
        0x3F, 0xE0, 0x00, 0x0E, 0x3F, 0xEF, 0xF8, 0x0E,
        0x7F, 0xFF, 0xFE, 0x0E, 0x7F, 0xFF, 0xFF, 0x9E,
        0x7F, 0xFF, 0xFF, 0xFE, 0x7F, 0xFF, 0xFF, 0xFE,
        0x7F, 0xFF, 0xFF, 0xFC, 0x3F, 0xFF, 0xFF, 0xF8,
        0x1F, 0xFF, 0xFF, 0xF0, 0x0F, 0xFF, 0xFF, 0xE0,
        0x01, 0xFF, 0xFF, 0xC0, 0x7F, 0xFF, 0xFF, 0xFE,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0x7F, 0xFF, 0xFF, 0xFE,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    },
    {
        // Drive 2
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x70, 0x00, 0x00, 0x00, 0x78,
        0x00, 0x00, 0x00, 0x7C, 0x20, 0x20, 0x00, 0x3C,
        0x30, 0x60, 0x00, 0x1E, 0x3F, 0xE0, 0x00, 0x0E,
        0x3F, 0xE0, 0x00, 0x0E, 0x3F, 0xEF, 0xF8, 0x0E,
        0x7F, 0xFF, 0xFE, 0x0E, 0x7F, 0xFF, 0xFF, 0x9E,
        0x7F, 0xFF, 0xFF, 0xFE, 0x7F, 0xFF, 0xFF, 0xFE,
        0x7F, 0xFF, 0xFF, 0xFC, 0x3F, 0xFF, 0xFF, 0xF8,
        0x1F, 0xFF, 0xFF, 0xF0, 0x0F, 0xFF, 0xFF, 0xE0,
        0x01, 0xFF, 0xFF, 0xC0, 0x7F, 0xFF, 0xFF, 0xFE,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0x7F, 0xFF, 0xFF, 0xFE,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    },
    {
        // Drive 3
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x70, 0x00, 0x00, 0x00, 0x78,
        0x00, 0x00, 0x00, 0x7C, 0x20, 0x20, 0x00, 0x3C,
        0x30, 0x60, 0x00, 0x1E, 0x3F, 0xE0, 0x00, 0x0E,
        0x3F, 0xE0, 0x00, 0x0E, 0x3F, 0xEF, 0xF8, 0x0E,
        0x7F, 0xFF, 0xFE, 0x0E, 0x7F, 0xFF, 0xFF, 0x9E,
        0x7F, 0xFF, 0xFF, 0xFE, 0x7F, 0xFF, 0xFF, 0xFE,
        0x7F, 0xFF, 0xFF, 0xFC, 0x3F, 0xFF, 0xFF, 0xF8,
        0x1F, 0xFF, 0xFF, 0xF0, 0x0F, 0xFF, 0xFF, 0xE0,
        0x01, 0xFF, 0xFF, 0xC0, 0x7F, 0xFF, 0xFF, 0xFE,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0x7F, 0xFF, 0xFF, 0xFE,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    },
    {
        // Drive 4
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x70, 0x00, 0x00, 0x00, 0x78,
        0x00, 0x00, 0x00, 0x7C, 0x20, 0x20, 0x00, 0x3C,
        0x30, 0x60, 0x00, 0x1E, 0x3F, 0xE0, 0x00, 0x0E,
        0x3F, 0xE0, 0x00, 0x0E, 0x3F, 0xEF, 0xF8, 0x0E,
        0x7F, 0xFF, 0xFE, 0x0E, 0x7F, 0xFF, 0xFF, 0x9E,
        0x7F, 0xFF, 0xFF, 0xFE, 0x7F, 0xFF, 0xFF, 0xFE,
        0x7F, 0xFF, 0xFF, 0xFC, 0x3F, 0xFF, 0xFF, 0xF8,
        0x1F, 0xFF, 0xFF, 0xF0, 0x0F, 0xFF, 0xFF, 0xE0,
        0x01, 0xFF, 0xFF, 0xC0, 0x7F, 0xFF, 0xFF, 0xFE,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0x7F, 0xFF, 0xFF, 0xFE,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    }
};

// The different DCD commands that we can receive from the host; anything else is unknown/unimplemented
#define DCD_CMD_READ 0x00
#define DCD_CMD_WRITE 0x01
#define DCD_CMD_WRITE_CONTINUE 0x41
#define DCD_CMD_WRITE_VERIFY 0x02
#define DCD_CMD_WRITE_VERIFY_CONTINUE 0x42
#define DCD_CMD_STATUS 0x03
#define DCD_CMD_FORMAT 0x19
#define DCD_CMD_VERIFY_FORMAT 0x1A

// This is the header that the host sends to the DCD whenever it sends us any data
struct DCDHeader {
    uint8_t syncAA; // The 0xAA sync byte
    uint8_t sendGroups; // How many 8-byte data groups the host is sending us
    uint8_t receiveGroups; // How many 8-byte data groups the host wants us to send back
};

// This struct represents a command packet that we receive from the host
// Remember that we have to decodeDCDData() the command before we can put it in this struct
struct DCDCommandPacket {
    uint8_t command; // The command byte itself
    uint8_t numBlocks; // The number of 532-byte blocks to read/write, if applicable
    uint8_t blockNumber[3]; // The 24-bit block number to read/write, if applicable
    uint8_t zeroPadding; // A pad byte; always zero
    uint8_t data[533]; // A checksum in data[0] if it's a read, or the write data plus a checksum in data[532] if it's a write
};

// This struct represents the response packet that the DCD sends back to the host
// As with DCDCommandPacket, this is the decoded version, so encodeDCDData() it before sending it back to the host
struct DCDResponsePacket {
    uint8_t commandResponse; // The command response byte; see dcdInterface.cpp for an explanation of the different values
    uint8_t blocksLeft; // The number of blocks left to read/write, if applicable
    uint8_t status[4]; // 4 bytes of status info; only status[0] really actually matters
    uint8_t data[533]; // A checksum in data[0] if it's a write, or the read data plus a checksum in data[532] if it's a read
};

// The status block that we return in response to a "controller status" command; as with the other structs, this is the decoded version
struct StatusBlock {
    uint8_t deviceType[2]; // The big-endian device type; 0x0001 for a hard drive
    uint8_t deviceManufacturer[2]; // The big-endian device manufacturer; 0x0001 for Apple
    uint8_t characteristics; // A byte representing the characteristics of the device; we want it to be 0xE6 if we have a custom icon and 0xE2 if not
    uint8_t totalBlocks[3]; // The total number of 532-byte blocks on the disk, in 24-bit big-endian format
    uint8_t spareCount[2]; // The big-endian number of spare blocks on the disk; the HD20 returns 0x0045
    uint8_t badBlockCount[2]; // The big-endian number of bad blocks on the disk; we'll always keep this at 0x0000
    uint8_t reserved[52]; // A whole lot of reserved space
    uint8_t icon[128]; // The 32x32 monochrome icon that we want to display for the disk (if any)
    uint8_t iconMask[128]; // The mask for the icon
    uint8_t locStringLength; // The length of the location string that follows; can be up to 15 characters long
    char locString[15]; // The location string itself; this is technically a Pascal string, but I separated the length byte out into locStringLength
};

uint32_t prevGPIO = 0; // The previous state of all the GPIO pins

uint32_t currentDrive = 0; // The currently-selected DCD drive (0-3)

uint32_t resetTimer = 0; // A timer that we use to track how long we've been in the DCD_Reset state

bool responseReady = false; // A flag that we set when we're ready to send a response back to the host
bool doneSendingResponse = false; // A flag that we set when we're done sending a response back to the host
uint32_t packetCount = 0; // The number of packets that we've sent back to the host so far
uint32_t responseSize = 0; // The size (in 7-byte groups) of the response that we're sending back to the host; it may be different than what it requested

uint32_t writeBaseAddress = 0; // The base block address that we're writing to; we offset from this during multi-block writes
uint32_t writeOffset = 0; // And here's the offset
uint32_t writeTotalBlocks = 0; // The total number of blocks that we're writing in this write op

// The state of the DCD interface; this is just a human-readable version of the [PH2:PH0] bits
enum DCDState {
    DCD_Holdoff = 0,
    DCD_Data = 1,
    DCD_Idle = 2,
    DCD_Handshake = 3,
    DCD_Reset = 4,
    DCD_ID_5 = 5,
    DCD_ID_6 = 6,
    DCD_ID_7 = 7
};

// The internal state of our DCD state machine
enum InternalState {
    Internal_Idle,
    Internal_Read,
    Internal_Write,
    Internal_Status,
    Internal_Format,
    Internal_VerifyFormat,
    Internal_Unknown,
    Internal_NAK
};

uint32_t nextGroup = 0; // The next byte group number that we want to send or receive

DCDState currentDCDState; // The current state of the DCD interface
DCDState prevDCDState; // The previous state of the DCD interface

// And the same for our internal state
InternalState currentInternalState;

DCDHeader dcdHeader; // The DCD header that we received from the host
DCDCommandPacket commandPacket; // The current DCD command that the host sent us
DCDResponsePacket responsePacket; // The response that we're going to send back

StatusBlock statusBlock; // The status block that we send back in response to a "controller status" command

bool statusLEDState = false; // Whether the status LED is on or off
bool prevStatusLEDState = false; // And its previous state
bool prevDriveEnable = true; // The previous state of /DR1; use to detect when the host first selects/deselects us
bool doHandshake = false; // Whether or not we should be doing a handshake (pulling RDA low) in the DCD_Handshake state

// This is the main command loop for the DCD interface; it gets called from the loop() and never returns
__attribute__((optimize("Ofast"))) IRAM_ATTR void dcdLoop(volatile SdTaskInterface* sdTaskInterface, uint8_t *blockBuffer, DiskImageMetadata* metadata[4]) {
    // The DCD protocol is quite different from the Sony/Twiggy protocols that we're already familiar with
    // It's a command-based protocol that still uses RDA and WRD for data transfer but repurposes some of the other signals

    // /DR1 is used as the enable signal just like on Sony/Twiggy, so that's a nice consistency
    // PH3 is used as a "daisy-chain" signal; you're allowed to chain as many drives together as you want, but the most the Mac supports is 4 and many only support 2
    // Each time PH3 gets pulsed high, the next drive in the chain becomes active and the previous one becomes inactive
    // If there's no drive present, then states 5, 6, and 7 should all read high (see below)
    // The PH3 pulses don't wrap around to drive 0 after drive 3; the only way to get back to drive 0 is to clear and then set /DR1 again
    // The host uses [PH2:PH0] as a 3-bit state to tell our DCD what it should currently be doing

    // The states are:
    // State Number | PH2 | PH1 | PH0 | Meaning
    // 0            | 0   | 0   | 0   | Holdoff
    // 1            | 0   | 0   | 1   | Data Transfer
    // 2            | 0   | 1   | 0   | Idle
    // 3            | 0   | 1   | 1   | Handshake
    // 4            | 1   | 0   | 0   | Reset
    // 5            | 1   | 0   | 1   | DCD Identity Register 0; Set RDA Low
    // 6            | 1   | 1   | 0   | DCD Identity Register 1; Set RDA High
    // 7            | 1   | 1   | 1   | DCD Identity Register 2; Set RDA High

    // States 5, 6, and 7 are pretty self explanatory; the host examines 6, 7, and then 5 at boot and expects to see 1,1,0 to make sure that the drive is a DCD and not a Sony
    // State 4 is also pretty self-explanatory; it's how the host resets the DCD and the DCD is expected to signal that it's done resetting by pulling RDA high the next time we're in state 2 (idle)
    // State 2 is the idle state, and here we should always just return RDA=1 unless we have a response ready, in which case we return 0
    // State 3 is the handshake state, and it's where the host goes whenever it wants to see if we're ready to send or receive data
    // Whenever the host wants to do something, it goes to state 3 and waits for us to pull RDA low to indicate we're ready, and then it goes on to whatever other state it needs to go to
    // The timeouts here are quite large; it's willing to wait several seconds for us to respond
    // State 1 is the data transfer state; this (and part of state 0) is the only place where real data transfer over RDA/WRD occurs
    // Whenever we're in this state, the host will either be sending us data on WRD or receiving data from us on RDA depending on the context
    // State 0 is the holdoff state, and it's where the host goes whenever it needs to pause the transfer to go and service something else (like a mouse movement)
    // Whenever the host enters State 0, we finish the current group (either the host finishes sending it to us or we finish sending it to them) and then we stop
    // We just sit and do nothing until the host goes back to State 1, at which point the host or us sends an 0xAA sync byte (see below) and resume where we left off
    // If the host wants to abort a transfer, it goes from State 1 (Data Transfer) to State 0 (Holdoff) and then to State 2 (Idle) without going through any other states

    // The general flow for a host to DCD write is:
    // - We start in State 2 (Idle)
    // - The host goes to State 3 (Handshake) and waits for us to pull RDA low to indicate we're ready
    // - Once we pull RDA low, the host goes to State 1 (Data Transfer) and starts sending us data on WRD
    // - Once it's done, the host returns to State 3 (Handshake) and expects RDA to be high to indicate that we received things
    // - The host goes back to State 2 (Idle)

    // The general flow for a DCD to host read is:
    // - We start in State 2 (Idle)
    // - We pull RDA low to indicate that we finished processing the host's command and have data ready
    // - The host goes to State 3 (Handshake) and then immediately to State 1 (Data Transfer) to start reading data from us on RDA
    // - We send all of the data to the host and it returns to State 3 (Handshake) once it counts that we've sent as many bytes as it requested
    // - The host expects RDA to be high when it returns to State 3, and then it goes back to State 2 (Idle)
    // For a multi-block read, we repeat this entire process for each block of the read; none of it is skipped

    // Now I should probably explain the actual format of the data that gets sent back and forth

    // Data is transmitted over RDA and WRD exactly how it is on a Sony/Twiggy floppy drive
    // Each bit time is 2us long (actually a little more thanks to the Mac's clock speed but it doesn't matter)
    // And a falling edge on RDA during the bit time represents a 1, while the absence of an edge represents a 0
    // Any edge on WRD during the bit time represents a 1, while the absence of an edge represents a 0, once again just like a Sony/Twiggy

    // The high bit of each byte being sent over RDA/WRD has to be set to satisfy the IWM, so each byte can only contain 7 bits of data
    // The protocol gets around this and represents 8-bit bytes by always sending data in 8-byte packets that represent 7 bytes of actual data
    // The first 7 bytes of the packet are 0x80 | (dataByte >> 1) and then the 8th byte is 0x80 | (all of the LSBs of the previous 7 bytes)
    // The LSBs are put into the 8th byte in order, so the LSB of the first byte goes into bit 0, and the LSB of the 7th byte goes into bit 6
    // It's weird, but when the host is sending data to the DCD, the LSB byte comes first and is followed by the 7 data bytes
    // But when the DCD is sending data to the host, the 7 data bytes come first and are followed by the LSB byte

    // All of the data transmitted in this protocol is a multiple of 8 bytes because of this (except for headers, which are sent unencoded and can be shorter)
    // So holdoff finishes the current 8-byte group before pausing, lengths are counted in 8-byte groups, and padding is needed if the length of something isn't a multiple of 7 real data bytes

    // Whenever data is sent from the host to the DCD, it always starts with a header that is NOT 8-byte encoded
    // The header starts with an 0xAA sync byte
    // Followed by an 0x80 + sendGroups, where sendGroups is the number of 8-byte groups that the host is going to send after the header
    // Then it sends an 0x80 + expectedGroups, where expectedGroups is the number of 8-byte groups that the host expects to receive back from the DCD in response
    // Then it starts sending the actual 8-byte encoded data, which is sendGroups * 8 bytes long

    // Whenever data is sent from the DCD to the host, we have a similar but much simpler header
    // It's just the 0xAA sync immediately followed by the data groups

    // If holdoff interrupts a transmission, then the transmission will resume with an 0xAA sync byte followed by the next data group; it doesn't go straight into the data
    // Note that it's impossible for a holdoff to occur within the header, so no need to worry about encountering one anywhere except in the data groups

    // If something goes wrong (like a checksum failure), then the DCD can send a NAK to signal this to the host
    // The NAK is 0x7F 0x00 0x00 0x00 0x00 0x00 0x81; read a bit further and you'll see that the 0x7F is the NAK command and the 0x81 is the checksum
    // It turns out though that there's a bug in the Mac's DCD implementation that causes it to retry the command as (0x7F + 0x80) | 0x3F = 0x3F (after a bus reset) instead of whatever the original command byte was
    // So instead of NAK-ing a bad command, we'll just let the host time out and retry that way instead; that way it'll send the proper command

    // Now we need to talk about the actual commands that can be sent to the DCD and what they do
    // Everything we're about to talk about gets 8-byte encoded, so you'll notice that everything is in groups of 7 real data bytes

    // Each data payload starts with a command identifier in byte 0; the actual command is stored in the low 6 bits
    // The high 2 bits have special meanings; bit 7 is clear if the command/payload is coming from the host, and set if it's a response from the DCD
    // Bit 6 is set if this payload is a continuation of a previous payload, and clear if it's the start of a new payload

    // A read command is 0x00
    // Byte 0 of the host-to-DCD read command is of course the 0x00
    // Byte 1 is the number of blocks that we want to read, and bytes 2-4 are the big-endian 24-bit block number that we want to start reading from
    // Byte 5 is always 0, and byte 6 is a checksum such that the sum of all the bytes in the payload including the checksum is 0x00 % 256

    // The drive responds to this with a payload that starts with 0x80
    // Byte 1 is the number of blocks remaining that we still need to send (including this one)
    // Bytes 2-5 are status bytes, but byte 2 is the only one that really matters
    // Byte 2 status of 0x00 means everything is fine, 0x80 means that the op failed, 0x40 means "soft error", and 0x20 means "fewer than 5 spare blocks"
    // Bytes 6-537 are the actual block data; 20 tag bytes followed by 512 data bytes
    // The HFS filesystem doesn't pay attention to the tags at all, so we just send them out as 0's and don't even store them in our disk image
    // And finally, byte 538 is a checksum just like the one in the host-to-DCD command
    // The drive will send one of these responses for each block requested, decrementing the number of blocks remaining each time

    // A write command is 0x01
    // Byte 0 of the host-to-DCD write command is the 0x01 itself
    // Byte 1 is the number of blocks that we want to write
    // Bytes 2-4 are the big-endian 24-bit block number that we want to start writing to
    // Byte 5 is a 0x00 padding byte
    // Bytes 6-537 are the block data to write; once again the 20 tag bytes first and then 512 data bytes
    // And then last but not least, the checksum in 538

    // The drive responds to this with an 0x81 payload that's identical to the read response, just with bytes 6-537 removed

    // If the host has more than one block to write, then it'll send the next block of data in a continuation payload with a command of 0x41
    // The format of this is identical to the 0x01 write command, except that the block number is 0
    // Byte 1 decrements each time just like it does on the DCD response side

    // A write-verify is an 0x02/0x82/0x42 and works just like the write; we'll treat it as the exact same thing

    // The "controller status" command is 0x03
    // Byte 0 is the 0x03, byte 1 is either 0x00 or 0x01 but it doesn't matter, bytes 2-5 are 0x00, and byte 6 is the checksum

    // The drive responds with an 0x83 in byte 0
    // Byte 1 is an 0x00
    // Bytes 2-5 are the drive status just like before
    // Then comes the actual controller status, which is shockingly complex
    // First up, we have the device type at bytes 6 and 7 which is 0x0001
    // Then we have the device manufacturer at 8 and 9 which is also 0x0001 (presumably meaning Apple)
    // Then there's the characteristics byte at byte 10; this has a bunch of bits that describe the drive's capabilities
    // Bit 7 is set if the drive is mountable; I have no idea why there would be a context in which this wouldn't be set
    // Bit 6 is set if the drive is readable
    // Bit 5 is set if the drive is writable
    // Bit 4 is set if the drive is ejectable; the Mac only scans for drives at startup, so there isn't really a point in ejecting a DCD
    // Bit 3 is the write-protect bit
    // Bit 2 is set if the controller status payload includes a custom icon for the drive; if it's clear then the default icon is used
    // Bit 1 is the disk in place bit
    // Bit 0 doesn't seem to be used for anything
    // The real HD20 sends 0xE6 here, so mountable, readable, writable, not ejectable, not write-protected, has a custom icon, and disk in place
    // Then there's the drive's block count at bytes 11-13; the HD20 is 0x009835, but we'll just substitute the actual size of our image
    // Bytes 14 and 15 are the number of spare blocks; the HD20 has 0x0045
    // Bytes 16 and 17 are the number of bad blocks; we'll always return 0x0000
    // Bytes 18-69 are reserved
    // Bytes 70-197 are the 32x32 custom icon for the drive if we have one
    // Bytes 198-325 are the 32x32 icon mask if we have one
    // Bytes 326-341 are a Pascal string that contains the location of the drive; it's what gets displayed in the Finder's "Where:" field.
    // Byte 342 is the checksum

    // Commands 0x19 and 0x1A are the "format disk" and "verify format" commands
    // We don't need to take any action based on them, but we do need to process them and return the proper data
    // For the format command, byte 1 is 0x01, bytes 2-5 are 0x00, and byte 6 is the checksum
    // For the verify format command, byte 1 is 0x00, bytes 2-5 are 0x00, and byte 6 is the checksum

    // The DCD responds to the format command with an 0x99 and the verify format with an 0x9A command byte (duh)
    // Byte 1 of both responses is an 0x00
    // Bytes 2-5 of the responses are the drive status
    // And byte 6 is the checksum

    // There are other commands too, but none of them are actually ever used and appear to just have been for internal diagnostic use
    // So the DCD should generate fake responses to them by returning the amount of data that they request, but just filling the data portion with 0's
    // Of course, we should still send the header and the command response; those should NOT be zero
    
    // Before we get into things, initialize our statusBlock with the proper info
    // Explanations of the fields can be found in dcdUtils.cpp and in the big DCD protocol explanation
    statusBlock.deviceType[0] = 0x00;
    statusBlock.deviceType[1] = 0x01;
    statusBlock.deviceManufacturer[0] = 0x00;
    statusBlock.deviceManufacturer[1] = 0x01;
    statusBlock.characteristics = 0xE6; // This is the value for a read/write drive with a custom icon, but we'll modify it later if our drive is read-only
    statusBlock.totalBlocks[0] = 0x00; // The code that sends out the status block will update this to the correct number for the current disk image
    statusBlock.totalBlocks[1] = 0x00;
    statusBlock.totalBlocks[2] = 0x00;
    statusBlock.spareCount[0] = 0x00;
    statusBlock.spareCount[1] = 0x45;
    statusBlock.badBlockCount[0] = 0x00;
    statusBlock.badBlockCount[1] = 0x00;
    // Ignore the reserved, icon, and iconMask fields for now
    statusBlock.locStringLength = 0x08;
    statusBlock.locString[0] = 'E';
    statusBlock.locString[1] = 'S';
    statusBlock.locString[2] = 'F';
    statusBlock.locString[3] = 'l';
    statusBlock.locString[4] = 'o';
    statusBlock.locString[5] = 'p';
    statusBlock.locString[6] = 'p';
    statusBlock.locString[7] = 'y';
    statusBlock.locString[8] = '\0';

    // Now enter an infinite loop so we never return from here once we enter this function
    while(1) {
        // Assume the status LED is on unless we see otherwise and change it later on
        statusLEDState = true;
        // Start by reading the current state of our GPIO pins
        uint32_t currentGPIO = REG_READ(GPIO_IN_REG);
        // And save the current DCD bus state based on the [PH2:PH0] bits
        currentDCDState = (DCDState)((((currentGPIO >> PH0) & 0x01)) | (((currentGPIO >> PH1) & 0x01) << 1) | (((currentGPIO >> PH2) & 0x01) << 2));

        // Check to see if /DR1 is deasserted; if so, then reset back to the first drive in our sequence of drives
        // And also reset all our state; a deselection is supposed to essentially reset the whole DCD interface
        if (currentGPIO & (1 << DR1)) {
            currentDrive = 0;
            responseReady = false;
            currentInternalState = Internal_Idle;
            nextGroup = 0;
            packetCount = 0;
            doneSendingResponse = false;
            statusLEDState = false;
            // And set RDA to a high-impedance state on the first run of this block so that other drives can take over the bus
            if (prevDriveEnable) {
                REG_WRITE(GPIO_ENABLE_W1TC_REG, 1 << RDA);
                prevDriveEnable = false;
            }
        } else {
            // Otherwise, we have a LOT of potential work to do
            // Start by making sure that RDA is an output
            if (!prevDriveEnable) {
                REG_WRITE(GPIO_ENABLE_W1TS_REG, 1 << RDA);
                prevDriveEnable = true;
            }
            // Then check for rising edges on PH3; if we see one, then increment to the next drive in our drive set
            if ((currentGPIO & (1 << PH3)) && !(prevGPIO & (1 << PH3))) {
                currentDrive += 1;
            }
            if (currentDrive > 3) {
                // If we've fallen off the end of the drive list, force RDA high all the time to signal "no drive connected"
                REG_WRITE(GPIO_OUT_W1TS_REG, 1 << RDA);
                statusLEDState = false;
            } else {
                // Otherwise, we need to take action based on our current state
                // This is going to be based on a combination of our internal state and the DCD state the host is sending
                // First divide things up based on the DCD state
                switch(currentDCDState) {
                    case DCD_Holdoff:
                        // In the holdoff state, don't do anything except make sure that RDA is high
                        REG_WRITE(GPIO_OUT_W1TS_REG, 1 << RDA);
                        break;
                    case DCD_Data:
                        // The data state is where all the hard work is; this is where all reading and writing occurs
                        if (currentInternalState == Internal_Idle) {
                            // If we're idle, then we need to grab a command from the host and start processing it
                            // First we need to get the DCD header from the host, which is NOT 7-to-8 byte encoded
                            // So just read the bytes manually one by one
                            // Only do this if we haven't already received the header; this is denoted by nextGroup being 0
                            if (nextGroup == 0) {
                                dcdHeader.syncAA = receiveDCDData();
                                // If the sync byte isn't 0xAA, then just abort
                                if (dcdHeader.syncAA != 0xAA) {
                                    break;
                                }
                                // Mask off the high bit of sendGroups and receiveGroups since they're always garbage 1 bits thanks to the IWM
                                dcdHeader.sendGroups = receiveDCDData() & 0x7F;
                                // Also cap sendGroups at 77 since that's the max number of groups that we can fit in one of our packt structs
                                if (dcdHeader.sendGroups > 77) {
                                    dcdHeader.sendGroups = 77;
                                }
                                // Make sure it's not zero too; we always should be receiving at least 1 group from the host
                                if (dcdHeader.sendGroups == 0) {
                                    dcdHeader.sendGroups = 1;
                                }
                                dcdHeader.receiveGroups = receiveDCDData() & 0x7F;
                                // Bound receiveGroups for the same reason
                                if (dcdHeader.receiveGroups == 0) {
                                    dcdHeader.receiveGroups = 1;
                                }
                                if (dcdHeader.receiveGroups > 77) {
                                    dcdHeader.receiveGroups = 77;
                                }
                            }
                            // There's one other case where we may need to receive the header again, and that's if we just came here from holdoff
                            // In that case, the host will send us an 0xAA header and then continue sending data, so we need to absorb that byte
                            if (prevDCDState == DCD_Holdoff) {
                                dcdHeader.syncAA = receiveDCDData();
                            }
                            // If the header isn't 0xAA for whatever reason, then abort and return to idle
                            if (dcdHeader.syncAA != 0xAA) {
                                responseReady = false;
                                currentInternalState = Internal_Idle;
                                nextGroup = 0;
                                packetCount = 0;
                                doneSendingResponse = false;
                                break;
                            }
                            // Once we have the header (if applicable), we need to read the actual command packet from the host
                            // This IS 7-to-8 byte encoded, so we can just use the receiveDataGroups() function to read in each group
                            // The drive wants to send us sendGroups number of groups, so read in that many groups
                            if (nextGroup < dcdHeader.sendGroups) {
                                bool success = receiveDataGroups((uint8_t*)&commandPacket, dcdHeader.sendGroups, &nextGroup);
                                // If we failed to receive the data group, then return to the top of the loop to find out why and take action accordingly
                                if (!success) {
                                    break;
                                }
                            }

                            if (nextGroup >= dcdHeader.sendGroups) {
                                // If we've received all of the groups that we need, we can now process the command and prepare a response
                                // The reason why I did another if here instead of an else is because we need to process the command immediately after receiving it
                                // An else would wait for the next run of the case block, at which point the host could've already moved out of the DCD_Data state and then it would never execute
                                nextGroup = 0; // Reset the nextGroup so we can start counting from group 0 again
                                // First and foremost, make sure that the checksum is valid
                                if (!validateChecksum((uint8_t*)&commandPacket, (dcdHeader.sendGroups * 7) - 1)) {
                                    // If not, then set our internal state to the NAK state and skip the rest of the command processing
                                    currentInternalState = Internal_NAK;
                                } else {
                                    // Otherwise, if the checksum is valid, then figure out which command we received and set our internal state accordingly
                                    switch (commandPacket.command) {
                                        case DCD_CMD_READ:
                                            currentInternalState = Internal_Read;
                                            break;
                                        case DCD_CMD_WRITE:
                                        case DCD_CMD_WRITE_CONTINUE:
                                        case DCD_CMD_WRITE_VERIFY:
                                        case DCD_CMD_WRITE_VERIFY_CONTINUE:
                                            // We treat write continuations the same as normal writes
                                            // They both send the exact same data packet, except that continuations don't have the block address
                                            // So we cache the block address from the last "real" write command in writeBaseAddress
                                            // And then we just offset from that by 1 block each time we get a continuation command
                                            if (commandPacket.command == DCD_CMD_WRITE || commandPacket.command == DCD_CMD_WRITE_VERIFY) {
                                                // If it's a real write command, set the base address and reset the offset to 0
                                                writeBaseAddress = (commandPacket.blockNumber[0] << 16) | (commandPacket.blockNumber[1] << 8) | commandPacket.blockNumber[2];
                                                writeOffset = 0;
                                                // Also store the total number of blocks that we're going to write so that we can keep track of it if we get a continuation command
                                                writeTotalBlocks = commandPacket.numBlocks;
                                            } else if (commandPacket.numBlocks >= 1 && commandPacket.numBlocks <= writeTotalBlocks) {
                                                // If it's a continuation command, then we with numBlocks between 1 and the total number of blocks we're writing, then set the writeOffset to the current block
                                                writeOffset = writeTotalBlocks - commandPacket.numBlocks;
                                            } else {
                                                // Otherwise, if it's a continuation but the numBlocks is out of range, then just increment writeOffset by 1
                                                writeOffset += 1;
                                            }
                                            currentInternalState = Internal_Write;
                                            break;
                                        case DCD_CMD_STATUS:
                                            currentInternalState = Internal_Status;
                                            break;
                                        case DCD_CMD_FORMAT:
                                            currentInternalState = Internal_Format;
                                            break;
                                        case DCD_CMD_VERIFY_FORMAT:
                                            currentInternalState = Internal_VerifyFormat;
                                            break;
                                        default:
                                            currentInternalState = Internal_Unknown;
                                            break;
                                    }
                                }
                            }
                        } else {
                            // If we're not idle, then we may have data to send back to the host
                            // Check if we have anything to send, which is the case if responseReady is true
                            // But only send if we're reentering the DCD_Data state from another state or if we're not in group 0; we don't want to send the data while the host is still lingering on the previous data state
                            if (responseReady && (prevDCDState != DCD_Data || nextGroup != 0)) {
                                // If this is the case, then we need to first send an 0xAA sync byte and then send the response data in 7-byte groups
                                if (nextGroup == 0 || prevDCDState == DCD_Holdoff) {
                                    // If this is the first group, or we just returned from holdoff, then send the sync byte first
                                    transmitDCDData(0xAA);
                                }
                                // Now send the actual response data in 7-byte groups
                                if (nextGroup < responseSize) {
                                    bool success = transmitDataGroups((uint8_t*)&responsePacket, responseSize, &nextGroup);
                                    if (!success) {
                                        // If we didn't get through all the data, return to the top of the loop to find out why
                                        break;
                                    }
                                }
                                if (nextGroup >= responseSize) {
                                    // If we've sent all of the groups that we need, then we're done sending the response
                                    nextGroup = 0; // Reset nextGroup so we can start counting from group 0 again
                                    doneSendingResponse = true; // Mark that we're done sending the response
                                    responseReady = false; // And clear the response ready flag so we don't try to send it again
                                    packetCount += 1; // Increment the packet count so we know how many packets we've sent
                                }
                            }
                        }
                        break;
                    case DCD_Idle:
                        // In the idle state, all we do is set RDA low if we have a response ready to send back to the host
                        // And high otherwise (which is where we'll be the vast majority of the time)
                        if (responseReady) {
                            REG_WRITE(GPIO_OUT_W1TC_REG, 1 << RDA);
                        } else {
                            REG_WRITE(GPIO_OUT_W1TS_REG, 1 << RDA);
                        }
                        // I guess there's one other thing to do too; check if we came here directly from the holdoff state
                        // If so, that means the host wants to abort, and we should reset all our internal state
                        // One other condition for abort is if we end up here but nextGroup is nonzero
                        // This could happen if we went into holdoff while in the blocking transmit/receive functions and the holdoff already passed, so we didn't record it here as a prevDCDState
                        // But the telltale sign of this is that nextGroup never got zeroed out at the end of a successful transmission, so that's how we know it happened
                        if (prevDCDState == DCD_Holdoff || nextGroup != 0) {
                            currentInternalState = Internal_Idle;
                            responseReady = false;
                            nextGroup = 0;
                            packetCount = 0;
                            doneSendingResponse = false;
                        }
                        // Oh yeah, also turn the status LED off
                        statusLEDState = false;
                        break;
                    case DCD_Handshake:
                        // In the handshake state, we're expected to set RDA low if we just came here from Idle and are ready to receive a command
                        // And it's expected to be high in all other cases (like at the end of read/write ops if we came here from Data instead, for instance)
                        if (prevDCDState != DCD_Handshake) {
                            // If we just entered this state, then figure out if we should actually be setting RDA low or not
                            // We only want to do it if the previous DCD state was Idle and our internal state is also Idle
                            // If we were coming here from the Data state, then we do NOT want to set RDA low
                            doHandshake = (prevDCDState == DCD_Idle) && (currentInternalState == Internal_Idle);
                        }
                        // Now set RDA high or low depending on what we just determined
                        if (doHandshake) {
                            REG_WRITE(GPIO_OUT_W1TC_REG, 1 << RDA);
                        } else {
                            REG_WRITE(GPIO_OUT_W1TS_REG, 1 << RDA);
                        }
                        break;
                    case DCD_Reset:
                        // If the host leaves us here for 100ms or more, then we need to reset our state machine
                        // Do nothing if we're here for less than 100ms
                        if (prevDCDState != DCD_Reset) {
                            // If we just entered this state, then we need to start our 100ms timer
                            resetTimer = esp_cpu_get_cycle_count();
                        } else {
                            // If we've been in this state for a while, check if 100ms have passed
                            if (esp_cpu_get_cycle_count() - resetTimer >= 24000000) {
                                REG_WRITE(GPIO_OUT_W1TS_REG, 1 << RDA); // If so, set RDA high to signal that we've reset
                                responseReady = false; // And clear the response ready flag
                                currentInternalState = Internal_Idle; // And reset our internal state
                                nextGroup = 0; // And reset our next group number
                                packetCount = 0;
                                doneSendingResponse = false;
                            }
                        }
                        break;
                    case DCD_ID_5:
                        // In the ID_5 state, we want to set RDA low if there's a drive at this drive number, and high otherwise
                        // So just check the metadata and set it accordingly
                        if (metadata[currentDrive]->diskInserted) {
                            REG_WRITE(GPIO_OUT_W1TC_REG, 1 << RDA);
                        } else {
                            REG_WRITE(GPIO_OUT_W1TS_REG, 1 << RDA);
                        }
                        break;
                    case DCD_ID_6:
                        // ID_6 always sets RDA high regardless of whether or not a drive is at this address
                        REG_WRITE(GPIO_OUT_W1TS_REG, 1 << RDA);
                        break;
                    case DCD_ID_7:
                        // And ID_7 is the same as ID_6
                        REG_WRITE(GPIO_OUT_W1TS_REG, 1 << RDA);
                        break;
                }

                // Regardless of which state we're in and what we're doing, we need to work towards completing the current command (if there is one)
                // So figure out what the current command actually is
                switch (currentInternalState) {
                    case Internal_Idle:
                        // If we're idle, then we have nothing to do; just wait for the data state to receive a command from the host
                        break;
                    case Internal_Read:
                        // First up, check to see if we've reached the end condition for our read command, which is successfully transmitting all of the requested blocks
                        if (doneSendingResponse && packetCount >= commandPacket.numBlocks) {
                            // If so, then reset our state back to idle
                            currentInternalState = Internal_Idle;
                            responseReady = false;
                            packetCount = 0;
                            nextGroup = 0;
                            doneSendingResponse = false;
                        } else if (!responseReady) {
                            // Otherwise, if there's not a packet in the middle of transmission, then we need to prepare the next one
                            // For a read command, the first thing we should probably do is start the SD task so that it can be running in the background while we do other stuff
                            // So start it up and ask it to read our desired block into blockBuffer, which is actually trackBufferDecoded that we're just reusing here because why not
                            // If you really look at things, you'll notice that in a multi-block read, we immediately start sending the next block without any delay after the previous one
                            // You'd think that the host would get mad about this, but it's actually fine because the 1ms-ish SD card access time blocks things for plenty long enough for the host to catch up
                            // The address we want to read from is the base read address given in the command packet plus the number of blocks we've already sent if it's a multi-block read
                            uint32_t readAddress = (commandPacket.blockNumber[0] << 16 | commandPacket.blockNumber[1] << 8 | commandPacket.blockNumber[2]) + packetCount;
                            while (!tryToStartSDBlock(sdTaskInterface, currentDrive, readAddress, false)) {
                                // Just block until the SD task is ready to start; we're in no rush here unlike with floppy emulation
                            }
                            // Now that the task is going, set up the rest of the response packet with the proper info
                            responsePacket.commandResponse = commandPacket.command | 0x80; // Set the high bit of the command to indicate that this is a response
                            responsePacket.blocksLeft = commandPacket.numBlocks - packetCount; // The number of blocks left to read is the total number to send minus our offset into that amount
                            for (uint32_t i = 0; i < 4; i++) {
                                responsePacket.status[i] = 0x00; // Status is always zero since we're a perfect little emulator (hopefully...)
                            }
                            // Zero out the first 20 bytes of the data field since those are reserved for the tags that we don't use
                            for (uint32_t i = 0; i < 20; i++) {
                                responsePacket.data[i] = 0x00;
                            }
                            // Now block again until the SD task is done reading the block into blockBuffer
                            while (!sdTaskInterface->finished);
                            // Once it's done, copy the data from blockBuffer into our response packet; skip the first 20 tag bytes
                            memcpy(&responsePacket.data[20], blockBuffer, 512);
                            // Check to make sure that the SD operation succeeded; if not, then set the status to indicate an error
                            if (sdTaskInterface->resultCode != 0) {
                                responsePacket.status[0] = 0x80; // Status byte 0 being 0x80 means "operation failed"
                            }
                            // And finally, we need to compute the checksum of the whole response and put it in the last byte
                            uint8_t checksum = computeChecksum((uint8_t*)&responsePacket, (dcdHeader.receiveGroups * 7) - 1);
                            responsePacket.data[((dcdHeader.receiveGroups - 1) * 7)] = checksum;
                            responseReady = true; // Now that we've copied everything over, we're ready to respond
                            doneSendingResponse = false; // And we're not done sending the response yet
                            responseSize = dcdHeader.receiveGroups;
                        }
                        break;
                    case Internal_Write:
                        // Given that we handle each block in a multi-block write as a separate command, the end condition for a write is just sending a single response packet
                        // This is regardless of the length of the write; it's shockingly simple
                        if (doneSendingResponse) {
                            currentInternalState = Internal_Idle;
                            responseReady = false;
                            packetCount = 0;
                            nextGroup = 0;
                            doneSendingResponse = false;
                        } else if (!doneSendingResponse && !responseReady) {
                            // Otherwise, if we haven't even done the write and generated the response yet, then we obviously need to stop slacking and do that
                            // First, write the data to the SD card; the write address is our base address plus the writeOffset that we increment for each continuation command
                            uint32_t writeAddress = writeBaseAddress + writeOffset;
                            // Make sure to copy the write data into blockBuffer so that the SD task can see it
                            memcpy(blockBuffer, &commandPacket.data[20], 512);
                            while (!tryToStartSDBlock(sdTaskInterface, currentDrive, writeAddress, true)) {
                                // As with the read, just block here until the task starts
                            }
                            // Now that the SD task is running, let's generate the response packet to send back to the host
                            responsePacket.commandResponse = commandPacket.command | 0x80; // Set the high bit of the command to indicate that this is a response
                            responsePacket.commandResponse = responsePacket.commandResponse & 0xBF; // And clear the 0x40 bit of the command since that should only be set in the host's continuation to us
                            responsePacket.blocksLeft = commandPacket.numBlocks; // The command packet will always contain the number of blocks left to write (it decrements during continuations), so just copy it
                            for (uint32_t i = 0; i < 4; i++) {
                                responsePacket.status[i] = 0x00; // Once again, zero out the status
                            }
                            // As with the read, wait for the SD task to finish
                            while (!sdTaskInterface->finished);
                            // And check that we have a successful result code, setting 0x80 status if not
                            if (sdTaskInterface->resultCode != 0) {
                                responsePacket.status[0] = 0x80;
                            }
                            // There's no other data to put in the response (unlike the read), so go ahead and compute the checksum
                            uint8_t checksum = computeChecksum((uint8_t*)&responsePacket, (dcdHeader.receiveGroups * 7) - 1);
                            responsePacket.data[((dcdHeader.receiveGroups - 1) * 7)] = checksum;
                            responseReady = true; // Now that we've copied everything over, we're ready to respond
                            responseSize = dcdHeader.receiveGroups; // The response size is exactly what the host expects
                        }
                        break;
                    case Internal_Status:
                    {
                        // Status is just one packet; if we're done transmitting it, then reset our state back to idle
                        if (doneSendingResponse) {
                            currentInternalState = Internal_Idle;
                            responseReady = false;
                            packetCount = 0;
                            nextGroup = 0;
                            doneSendingResponse = false;
                        } else if (!doneSendingResponse && !responseReady) {
                            // Otherwise, generate the response packet to send back to the host
                            // Start with the standard boilerplate command response, blocksLeft, and status values
                            responsePacket.commandResponse = commandPacket.command | 0x80;
                            responsePacket.blocksLeft = 0x00;
                            for(uint32_t i = 0; i < 4; i++) {
                                responsePacket.status[i] = 0x00;
                            }
                            // The status command returns a pretty complex response
                            // But luckily that response is already pretty much entirely preformed for us in our statusBlock
                            // The only things we need to update are the totalBlocks field, which is the total number of 532-byte blocks in the disk image file
                            uint32_t totalBlocks = metadata[currentDrive]->partitionSize >> 9;
                            // Then stick the result into statusBlock.totalBlocks in big-endian order
                            statusBlock.totalBlocks[0] = (totalBlocks >> 16) & 0xFF;
                            statusBlock.totalBlocks[1] = (totalBlocks >> 8) & 0xFF;
                            statusBlock.totalBlocks[2] = totalBlocks & 0xFF;
                            // And then we also need to update the characteristics field to indicate whether or not the drive is read-only
                            if (metadata[currentDrive]->readOnly) {
                                statusBlock.characteristics = 0xCE;
                            } else {
                                statusBlock.characteristics = 0xE6;
                            }
                            // And finally, we need to update the icon and iconMask fields with the proper icon and icon mask for this drive number
                            memcpy(statusBlock.icon, dcdIcons[currentDrive], 128);
                            memcpy(statusBlock.iconMask, dcdIconMasks[currentDrive], 128);
                            // Now that we've updated theose two fields, we can copy the statusBlock into our responsePacket
                            memcpy(&responsePacket.data, &statusBlock, sizeof(StatusBlock));
                            // And one last thing: we need to compute the checksum of the whole response and put it in the last byte
                            uint8_t checksum = computeChecksum((uint8_t*)&responsePacket, (dcdHeader.receiveGroups * 7) - 1);
                            responsePacket.data[((dcdHeader.receiveGroups - 1) * 7)] = checksum;
                            responseReady = true; // Now that we've copied everything over, we're ready to respond
                            responseSize = dcdHeader.receiveGroups; // The response size is exactly what the host expects
                        }
                        break;
                    }
                    case Internal_Format:
                        // Format is also just one single packet, so reset our state once it's sent
                        if (doneSendingResponse) {
                            currentInternalState = Internal_Idle;
                            responseReady = false;
                            packetCount = 0;
                            nextGroup = 0;
                            doneSendingResponse = false;
                        } else if (!doneSendingResponse && !responseReady) {
                            // We don't actually need to format anything, but we do need to send back a valid response
                            // The proper response to a format command is blocksLeft = 0x00 and status = 0x00 0x00 0x00 0x00
                            responsePacket.commandResponse = commandPacket.command | 0x80; // Set the high bit of the command to indicate that this is a response
                            responsePacket.blocksLeft = 0x00;
                            for (uint32_t i = 0; i < 4; i++) {
                                responsePacket.status[i] = 0x00;
                            }
                            responsePacket.data[0] = 0x00 - responsePacket.commandResponse; // The checksum is really easy since there's only one nonzero byte; it's just 0 minus the command byte
                            responseReady = true; // Mark that the response is ready to send back to the host
                            responseSize = dcdHeader.receiveGroups; // The response size is exactly what the host expects
                        }
                        break;
                    case Internal_VerifyFormat:
                        // Once again, it's just a single packet, so finish up once it's sent
                        if (doneSendingResponse) {
                            currentInternalState = Internal_Idle;
                            responseReady = false;
                            packetCount = 0;
                            nextGroup = 0;
                            doneSendingResponse = false;
                        } else if (!doneSendingResponse && !responseReady) {
                            // Same deal here as with format; there's nothing to format but we do need to respond properly at least
                            // The response is the same as with the format command; the only reason I'm handling these separately is in case we want to add future functionality to either one
                            responsePacket.commandResponse = commandPacket.command | 0x80; // Set the high bit of the command to indicate that this is a response
                            responsePacket.blocksLeft = 0x00;
                            for (uint32_t i = 0; i < 4; i++) {
                                responsePacket.status[i] = 0x00;
                            }
                            responsePacket.data[0] = 0x00 - responsePacket.commandResponse; // The checksum is really easy since there's only one nonzero byte; it's just 0 minus the command byte
                            responseReady = true;
                            responseSize = dcdHeader.receiveGroups; // The response size is exactly what the host expects
                        }
                        break;
                    case Internal_Unknown:
                    {
                        // Yet another single-packet response
                        if (doneSendingResponse) {
                            currentInternalState = Internal_Idle;
                            responseReady = false;
                            packetCount = 0;
                            nextGroup = 0;
                            doneSendingResponse = false;
                        } else if (!doneSendingResponse && !responseReady) {
                            // If we received an unknown command, then just pretend like we know what we're doing send back a response of the correct size
                            // But just fill the data portion of the response with all zeros
                            responsePacket.commandResponse = commandPacket.command | 0x80; // Set the high bit of the command to indicate that this is a response
                            responsePacket.blocksLeft = 0x00;
                            for(uint32_t i = 0; i < 4; i++) {
                                responsePacket.status[i] = 0x00;
                            }
                            uint8_t checksum = 0x00 - responsePacket.commandResponse;
                            // Now figure out how many zeros to put in before the checksum based on receiveGroups (the number of groups the host expects to receive)
                            if (dcdHeader.receiveGroups == 1) {
                                // If it's 1, then just put the checksum in data[0] and leave the rest of the data array alone
                                responsePacket.data[0] = checksum;
                            } else {
                                // Otherwise, fill the data array with receiveGroups * 7 zeros and stick the checksum at the end
                                for (uint32_t i = 0; i < ((dcdHeader.receiveGroups - 1) * 7); i++) {
                                    responsePacket.data[i] = 0x00;
                                }
                                responsePacket.data[(dcdHeader.receiveGroups - 1) * 7] = checksum;
                            }
                            responseReady = true;
                            responseSize = dcdHeader.receiveGroups; // The response size is the same as the number of groups the host expects to see
                        }
                        break;
                    }
                    case Internal_NAK:
                        // In the case of a NAK, we used to send back the 0x7F response packet you can see commented out below
                        // But there's a bug in the Mac's DCD implementation that causes it to improperly handle a NAK response
                        // Instead of retrying the command as it should after a bus reset, it retries with a command of (0x7F + 0x80) | 0x3F = 0x3F, which is invalid
                        // So it's impossible to get a valid retry out of a NAK
                        // The better solution here is to just ignore the bad command and return to idle
                        // In that case, the host will time out and retry the command properly, and everything will work as expected
                        currentInternalState = Internal_Idle;
                        responseReady = false;
                        packetCount = 0;
                        nextGroup = 0;
                        doneSendingResponse = false;
                        /*
                        // And ANOTHERRRRR single-packet response
                        if (doneSendingResponse) {
                            currentInternalState = Internal_Idle;
                            responseReady = false;
                            packetCount = 0;
                            nextGroup = 0;
                            doneSendingResponse = false;
                        } else if (!doneSendingResponse && !responseReady) {
                            // If something went wrong (like a bad checksum), then we need to send a NAK back to the host
                            // A NAK is just a command response of 7F followed by 5 bytes of 00 and then a checksum of 81
                            responsePacket.commandResponse = 0x7F;
                            responsePacket.blocksLeft = 0x00;
                            for(uint32_t i = 0; i < 4; i++) {
                                responsePacket.status[i] = 0x00;
                            }
                            responsePacket.data[0] = 0x81;
                            responseReady = true;
                            responseSize = 1; // The response size is just 1 group since the NAK is only 7 bytes long, regardless of what the host expects
                        }
                        */
                        break;
                }
            }
        }

        // If the status LED state has changed, then turn the LED on or off accordingly
        if (statusLEDState != prevStatusLEDState) {
            if (statusLEDState) {
                REG_WRITE(GPIO_OUT_W1TS_REG, 1 << LED);
            } else {
                REG_WRITE(GPIO_OUT_W1TC_REG, 1 << LED);
            }
        }

        // Don't forget to update our previous states to our current states at the end of the loop
        prevDCDState = currentDCDState;
        prevGPIO = currentGPIO;
        prevStatusLEDState = statusLEDState;
    }
}