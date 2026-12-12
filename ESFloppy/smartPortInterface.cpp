#include <Arduino.h>
#include "SDTask.h"
#include "smartPortUtils.h"
#include "types.h"

// This file contains ESFloppy's implementation of the SmartPort interface for emulating Apple II hard and floppy drives

// SmartPort is a block-based protocol that communicates over the floppy interface just like DCD
// And it was developed at Apple within a year or so of DCD, so you'd think they'd be pretty similar, right?
// NOPE!!!!! In fact, it would be tough to make them any MORE different than they already are
// It's like Apple intentionally wanted to be mean to me by making practically none of my DCD code reusable here, and for no good reason at all
// Anyway...

// Starting at the physical level, SmartPort (which I'll call SP) uses most of our familiar signals quite differently from DCD
// PH0 is the REQ line, which is driven by the host as its half of the handshake; basically the equivalent of CMD in the ProFile protocol
// PH[3:1] all handle enabling and resetting the SP controller
// WRPROT is ACK, which is driven by the drive as its half of the handshake; the equivalent of BSY on the ProFile
// Note that the ACK line is shared between all drives on the bus, so treat it as open-collector; drive it low or high-impedance, but never high
// This shouldn't matter for us since we don't support daisy-chaining, but might as well do it for future-proofing
// RDA and WRD are used for data transfer as you'd expect, except with a 4us bit time instead of the 2us we've been using so far
// And also the polarity of RDA is inverted, but we'll get to that later
// Like ACK, RDA is also shared between drives, so tri-state it when it's not in use; we don't need to treat it as open-collector though
// None of the other signals really matter to us; some of them matter if we daisy-chain with real drives, but we don't support that

// The SP bus is enabled (and drives should listen for commands) whenever PH3 and PH1 are high
// And the host resets the drives by setting PH[3:0] to 0101, which causes the drives to reset all their state and forget their assigned unit numbers

// The host-drive handshake is a 4-phase process that works like this; remember that PH0 is REQ and WRPROT is ACK:
    // - When REQ is low and ACK is high, the system is idle and the drive is ready for whatever we're about to do
    // - The host can then assert REQ, at which point whoever is the one who's supposed to be sending data (host or drive) will send its data
    // - Once the data has been sent in whichever direction, the drive deasserts ACK
    // - The host responds by deasserting REQ and patiently waits for the drive to finish processing (if it has anything to process)
    // - Once the drive is done processing anything it needs to, it asserts ACK again to signal that it's ready for the next transaction
    // - Now the bus is back in the REQ low, ACK high state from the beginning and we're idle again

// This handshake sequence happens twice for reads (once for the command and once for the response data)
// And three times for writes/control commands (once for the command, once for the data, and once for the response)

// Transmitting data on RDA is pretty much the same as our other modes, except the bit time is 4us instead of 2us
// And also, the line idles low instead of high; a 0 bit is holding it low and a 1 bit is a rising edge during the bit time
// It appears as if the rising edge can appear pretty much anywhere within the bit time, and the pulse width of the high part should be about 1us

// Receiving on WRD is identical to before, except with the 4us bit time

// The data encoding, however, is quite different from DCD, and in a way that makes it a good bit more annoying
// Remember that we can only store 7 bits of data in a byte since the IWM requires the high bit to always be set
// DCD solved this by dividing data into 7-byte groups and then encoding them into 8-byte groups
// Where 7 of the 8 bytes contained the high 7 bits of each of our data bytes, and then the 8th byte contained all of the LSBs
// And DCD made it impossible to send non-multiples of 7 bytes; you had to add padding if you weren't at a multiple of 7 which was nice and simple
// SP does the same 7-to-8 encoding scheme, but the details unfortunately differ
// SP sends a byte containing the MSBs of the 7 data bytes first, and then sends 7 data bytes containing the LSBs of each of the 7 bytes after that
// Bit 6 in the MSB byte contains the MSB from the first data byte, and bit 0 contains the MSB from the 7th data byte
// That doesn't sound too horrible, but unfortunately they made it so that you can also send non-multiples of 7 bytes
// The extra bytes are called the "odd group" and are sent before the 7-byte groups
// It starts with an MSB byte just like the 7-byte groups, with the MSB of the first odd byte in bit 6 and then counting down from there
// And then 1-6 data bytes follow depending on what non-multiple of 7 you are
// So if you send 10 bytes in total, then you'll have an odd MSB byte, 3 odd data bytes, and then a single 7-byte group after that

// This all leads up to the packet format that the host and drive use to communicate with each other
// All of the hex values I'm about to specify are in the raw encoded format as you'd see them right as we're sending/receiving them
// Packets start with 6 self-sync bytes of FF 3F CF F3 FC FF (the exact number actually varies a bit depending on the host), just like the self-sync bytes from GCR
// Then comes an 0xC3 PBEGIN byte that marks the start of the packet
// Next is the DEST byte, which is 0x80 if the destination is the host and 0x81+ if the destination is a drive
// The SRC byte comes next, which is encoded the exact same way as DEST but with the source of the packet
// Then we have the TYPE byte, which is 0x80 if this is a command packet, 0x81 for status packets, and 0x82 for data packets
// TYPE can also be 0xC0, 0xC1, or 0xC2 if we want the "extended" versions of those packets
// Next is the AUX byte, which is 0x80 for a normal packet or 0xC0 for an extended one
// Then we have STAT, which is always 0x80 in a command packet, but we set it to (0x80 | status) when sending a response back
// Next is ODDCNT, which is the number of bytes in the odd group, so basically just (0x80 | (payloadSize % 7))
// Make sure to clamp this to 6 or less if the host sends something larger than that, since that wouldn't make any sense
// After that is GRP7CNT, which is the number of 7-byte groups in the payload AKA (0x80 | (payloadSize / 7))
// Clamp GRP7CNT to 73 groups of 7 since that's the max for a 512-byte block and we don't want to overflow our data buffer
// Then we have the ODDMSB byte and the odd data bytes, which are only present if ODDCNT is non-zero
// Followed by the 7-byte groups
// After all of the data, we have 2 bytes of checksum data; it's actually an 8-bit checksum, but it's sent as 2 bytes
// The first byte carries the even bits of the checksum like this: 1 bit6 1 bit4 1 bit2 1 bit0
// And the second byte carries the odd bits like this: 1 bit7 1 bit5 1 bit3 1 bit1
// The checksum is a simple xor of all of the bytes in the packet between PBEGIN and the checksum bytes themselves (exclusive)
// The only catch is that the checksum is calculated on the unencoded group data, but the encoded header data
// So this means that we need to decode the odd group and 7-byte groups first and use them instead of the encoded representation in the packet
// Apparently certain SP hosts compute the checksum incorrectly whenever the decoded payload is between 0x100 and 0x1FF bytes long, so we should ignore a failed checksum in that case
// And finally, the packet ends with an 0xC8 PEND byte to mark that we're done

// Commands are sent from the host to the drive in command packets (type 0x80 or 0xC0) 
// They always consist of 2 odd bytes and 1 7-byte group, so 9 data bytes in total (plus all the overly-complicated header nonsense)
// The actual format of the command packet (when decoded to the 9 data bytes) is:
    // Byte 0: The command itself
    // Byte 1: The parameter count, which is used by the host firmware and is completely useless to us
    // Byte 2: The low byte of a buffer pointer that's completely useless to us
    // Byte 3: The high byte of that same useless buffer pointer
    // Bytes 4-6: Little-endian 24-bit block number, OR a status/control code in byte 4, depending on the command
    // Bytes 7-8: Padding bytes that we should ignore

// There are quite a few SP commands, but many are only for character devices (and other things like RTCs)
// The only ones we care about for block devices (SP hard and floppy drives) are:
    // 0x00: Status; the drive returns different status info based on the value in byte 4
    // 0x01: Read block
    // 0x02: Write block
    // 0x03: Format
    // 0x04: Control; there are lots of different control codes, but all we care about is Eject when emulating a floppy
    // 0x05: Init; sets the drive's unit number that the host will use to address it
// There are also "extended" versions of all of these commands that are the same command byte but OR'ed with 0x40
// The only meaningful difference between the format of an extended command and a normal one is that byte 7 (the first padding byte) is used as another block number byte
// So the block number ends up being 32 bits instead of 24

// Now let's explain each one, starting with the status command (0x00)
// The drive responds to this with a status packet (type 0x81 or 0xC1) that contains the requested status info in the payload
// As I said earlier, there are multiple different types of status we can return based on the value in byte 4 of the command packet
// If any of these don't apply to us, we can return an (0x21 | 0x80) in the header's STAT field to indicate that this function is unsupported
// So here are the status types:
    // 0x00: Device status; returns a 1-byte status code followed by the drive's little-endian block count (3 bytes)
        // The bits of the status code are:
        // Bit 7: 1 if it's a block device, 0 if it's a character device
        // Bit 6: 1 if writes are allowed, 0 if not
        // Bit 5: 1 if reads are allowed, 0 if not
        // Bit 4: 1 if disk in place, 0 if not
        // Bit 3: 1 if formatting is allowed, 0 if not
        // Bit 2: 1 if the disk is write-protected, 0 if not
        // Bit 1: Currently interrupting flag; just hard-code to 0
        // Bit 0: Disk switched flag; used for ejectable devices but stuck at 0 for non-ejectable ones
    // 0x01: Device control block; this is completely device-defined and not useful, so we can just respond with an 0x21
    // 0x02: Newline status; this is only for character devices, so respond with 0x21 again
    // 0x03: The device information block; 25 bytes of identifying info about the drive
        // This info is in the format:
        // Byte 0: The device status code, same as the one from 0x00
        // Bytes 1-3: The drive's little-endian block count
        // Byte 4: The length of the device's ID string from 1 to 16 bytes
        // Bytes 5-20: The ID string itself, padded with spaces if it's shorter than 16 bytes; the high bit of each character must be clear
        // Byte 21: The device type; 0x02 for a hard disk or 0x01 for a UniDisk 3.5" floppy drive
        // Byte 22: The device subtype, which decodes as follows:
            // Bit 7: 1 if it supports extended SP, 0 if not
            // Bit 6: 1 if it reports disk-swapped (0x2E) status codes, 0 if not
            // Bit 5: 1 if the device is fixed, 0 if it's ejectable
            // Bits 4-0: Reserved; should be 0
        // Bytes 23-24: The little endian device version; the high nibble is the major version, the middle two are the minor version, and the low is the release; we can just do 0x1000 to indicate version 1.0.0
    // 0x05: Unidisk-specific status; just respond with 0x21
// The extended version of the status command (0x40) is identical to the normal one, except that the block count that gets reported is 32 bits instead of 24
// And then all of the other byte offsets get shifted accordingly

// Next up, we have the read block command (0x01)
// The command packet contains the block number to read in bytes 4-6, and the drive responds with a data packet (type 0x82 or 0xC2) that contains the block data in the payload
// The block size is 512 bytes, so no tag bytes to worry about here; one of the few things about SP that's nicer than DCD

// The write block command (0x02) works like you would expect
// The host sends the command, handshakes again, and then sends a data (type 0x82 or 0xC2) packet with the block data in the payload
// Even if we're going to refuse to do the write (like if we're write-protected), still read in the data before refusing
// Then the drive writes the data to disk and responds with a success status packet (type 0x81 or 0xC1), which has no payload and just serves to report status in STAT

// The format command (0x03) obviously formats a real drive, but we don't need to do anything for it since that's not needed on our SD card
// So we can just return a success status packet (or an OFFLINE if the disk isn't present or is being swapped) and that's it

// The control command (0x04) is used for various control functions, but the only one we care about is the Eject function
// The function is selected by byte 4 of the command packet, with Eject being function 0x04 and Reset being function 0x00
// After the command packet, the host handshakes again and then sends a data packet (type 0x82 or 0xC2), but we can ignore this since it doesn't matter for eject or reset
// We still need to read it in though so that we don't get desynced from the host
// Ignore the checksums in the data packets; apparently they can be wrong sometimes for control commands
// If our drive supports ejecting, then we should eject the disk and return a success status packet when we see the eject command; if not, then still return success anyway
// For the reset command, we should return a success status packet and reset any necessary internal state, but DO NOT clear our unit number
// We should reject everything except eject and reset with an 0x21 BADCTL status code

// The init command (0x05) is very important because it sets the drive's unit number that the host will use to address it
// This happens once after the drive is reset, and then it remembers its assigned unit number until the next reset
// The way this works is that immediately after reset (the PH[3:0] = 0101 state), the host sends an init command addressed to unit 0x01
// The first drive in the chain should respond to this and set its number to 0x01, and then allow the next drive in the chain to be able to see the bus
// This repeats, and the host increments the unit number each time, until all drives have been assigned a unit number
// Realistically, unless there's a SP device ahead of us in the chain, we'll always get units 1, 2, 3, and 4, but we shouldn't assume this
// When each drive gets its init command, it responds with a success status packet
// All drives before the end of the chain should set stat to 0x80, but the final drive should set it to (0x80 | 0xFF) to indicate the end of the chain
// If we receive an init command after all our drives have been assigned unit numbers, then just ignore it

// Speaking of status, there are quite a few status codes that we can return in the STAT byte, but the only ones that we might ever use are:
    // 0x00 - All is well (duh)
    // 0x01 - BADCMD; the host sent us a command that we don't support
    // 0x06 - BUSERR; a checksum error occurred in the packet that the host sent us
    // 0x21 - BADCTL; the host sent us a control or status subfunction that we don't support
    // 0x27 - IOERROR; we had a problem reading/writing the SD card, although I probably won't actually implement this
    // 0x2B - NOWRITE; the host tried to write to a read-only or write-protected disk
    // 0x2D - BADBLOCK; the host tried to access a block number that doesn't exist
    // 0x2E - DISKSW; we just swapped the disk in the drive (only send this on extended packets)
    // 0x2F - OFFLINE; there isn't a disk in the drive
// Only send OFFLINE if the host tries to do a read/write/format without a disk inserted
// If it just asks for status or an init and there's no disk, answer properly without an error
// A status without a disk inserted should set bit 4 of the status code to 0 and report a 0-block drive
// If a disk was swapped, then we should send an OFFLINE status after the swap, unless it's a STATUS command, in which case we just return the normal status info
// We keep sending OFFLINE until after the host does a read or write, after which we can send the normal status info again
// Any reads during which we're OFFLINE should return a status packet, NOT a data packet

// A couple more random notes before we're done here
// First, obviously we need to high-Z the ACK and RDA lines when we're not using them in case there's a real drive on the bus
// Also, we need to enforce timeouts at various points in communications to keep from hanging if something goes wrong
// The major one is a 50ms timeout during all data transfers; if a packet doesn't finish during this time, then we abort the current command
// Speaking of timeouts...

// It appears as if SP handles bus retries in an interesting way
// If the host liked how we responded to it, then it'll deassert REQ within 500us of us finishing the data transfer
// But if it instead deasserts REQ somewhere between 500us and 10ms after we finish, then it wants us to retransmit our response
// So then we're expected to wait for it to reassert REQ, at which point we should resend our response packet
// This repeats until we either retransmit 5 times and give up, or the host finally accepts our response and deasserts REQ within 500us
// If the host takes even longer than 10ms to deassert REQ, then we just immediately retransmit our response since REQ is still asserted

SmartPortPacket currentPacket; // The current packet that we're operating on

// The unit numbers that the host has assigned to each of our 4 drives; 0xFFFFFFFF means that it hasn't been assigned yet
uint32_t unitNumbers[4] = {0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF};

// The current state of any handshake that's going on on the bus
enum HandshakeState {
    Handshake_Idle, // We're sitting idle with REQ low and ACK high
    Handshake_DataTransfer, // The host asserted REQ and data transfer is commencing
    Handshake_DataTransferDone, // The data transfer is done and the drive deasserted ACK to signal this
    Handshake_HostReady, // The host deasserted REQ and is ready to continue whenever the drive is ready
};

// The current SP command that's being executed
enum CommandState {
    Command_Idle, // I think you can probably figure this one out on your own
    Command_Status, // The host is requesting our status
    Command_Read, // The host is reading a block from us
    Command_Write, // The host is writing a block to us
    Command_Format, // The host is formatting us (so basically doing nothing)
    Command_Control, // The host is sending us a control command (like eject)
    Command_Init, // The host is sending us an init command to set our unit number
    Command_Unknown, // The host sent us a command that we don't support
};

// Our current handshake and command states; we start out idle
HandshakeState currentHandshakeState = Handshake_Idle;
CommandState currentCommandState = Command_Idle;

extern ConfigSettings configSettings; // The configSettings struct that holds all of our NVS-backed settings

uint32_t commandPhase = 0; // What phase of the command we're in; this basically counts how many times we've gone through the handshake process

uint32_t packetDataSize = 0; // The size of the encoded data in the current packet

uint32_t bytesToTransfer = 0; // The number of data bytes that we need to transfer to/from the host in the current transfer phase

SPStatus currentStatus = Status_OK; // Our status that we're going to send back to the host in the STAT field

uint32_t activeUnit = 0xFFFFFFFF; // The unit number of the drive that the host is currently talking to
uint32_t activeUnitIndex = 0; // The index of the drive that the host is talking to from 0-3 of our 4 drives
uint32_t lastValidUnitIndex = 0; // The index of the last drive that we actually want to enumerate and allow the host to talk to

bool diskSwitched[4] = {false, false, false, false}; // Whether or not the disk in each of our 4 units has been swapped
bool prevDiskInserted[4] = {true, true, true, true}; // The previous diskInserted state for each of our 4 units
bool anyDiskSwitched = false; // Whether or not any of our 4 units has had its disk swapped

uint32_t blockNumber = 0; // The block number from the current command; we have to cache it for when our buffer gets overwritten

uint32_t timeoutTimer = 0; // A timer that we'll use to implement timeouts for various parts of communications

uint32_t retryCount = 0; // The number of times that we've transmitted our response to the host

bool extendedCommand = false; // Whether or not the current command is an extended command as opposed to a normal one

bool currLEDState = 1; // The current state of the LED; start with it claiming to be on so we turn it off

static bool ignoreEN35 = true; // Whether or not we should ignore the /EN3.5 signal

// Clears out all of our internal state, including the unit numbers if clearUnits is true
__attribute__((optimize("Ofast"))) IRAM_ATTR void resetState(bool clearUnits) {
    // If clearUnits is set, then go through all four units and set their unit numbers back to the unassigned FFFFFFFF
    if (clearUnits) {
        for (uint32_t i = 0; i < 4; i++) {
            unitNumbers[i] = 0xFFFFFFFF;
        }
    }

    // And then always clear out the other state regardless of clearUnits
    currentHandshakeState = Handshake_Idle;
    currentCommandState = Command_Idle;
    commandPhase = 0;
    packetDataSize = 0;
    timeoutTimer = 0;
    currentStatus = Status_OK;
    activeUnit = 0xFFFFFFFF;
    activeUnitIndex = 0;
    retryCount = 0;
    extendedCommand = false;
    // Turn off the LED if it's on
    if (currLEDState) {
        REG_WRITE(GPIO_OUT_W1TC_REG, (1 << LED));
        currLEDState = 0;
    }
    // And tri-state the ACK and RDA lines too
    REG_WRITE(GPIO_ENABLE_W1TC_REG, (1 << RDA));
    REG_WRITE(GPIO_ENABLE_W1TC_REG, (1 << WRPROT));
}

// The main loop for the SmartPort interface; we call it from loop() and then infinite-loop inside it forever
__attribute__((optimize("Ofast"))) IRAM_ATTR void smartPortLoop(volatile SdTaskInterface* sdTaskInterface, uint8_t *blockBuffer, DiskImageMetadata* metadata[4]) {
    // Remember that ACK (WRPROT) and RDA are shared between all drives on the bus, so go ahead and tri-state them the moment we enter this function
    // First, set them both low
    REG_WRITE(GPIO_OUT_W1TC_REG, (1 << RDA));
    REG_WRITE(GPIO_OUT_W1TC_REG, (1 << WRPROT));
    // And then high-z
    REG_WRITE(GPIO_ENABLE_W1TC_REG, (1 << RDA));
    REG_WRITE(GPIO_ENABLE_W1TC_REG, (1 << WRPROT));

    // Also set lastValidUnitIndex to the last drive that has a disk inserted; this could've changed since the last resetState call
    // For hard disk mode, the last valid unit index is the last drive that has a disk inserted; we don't want to enumerate any nonexistent hard disks
    // For floppy mode, it's always 3 since all 4 drives are valid even if they don't have disks inserted
    if (configSettings.emulMode == ModeSmartPortHD) {
        lastValidUnitIndex = 0xFFFFFFFF; // Reset it to an invalid value so we can check if we found a valid unit
        for (uint32_t i = 0; i < 4; i++) {
            // Update the index to whatever the last inserted unit is
            // Make sure that the previous unit is also inserted though; we don't want to (for instance) set the index to 3 if the config is:
            // inserted, not inserted, inserted, inserted; it should actually be 0 in this case since the first one is the last one in the contiguous chain
            if (metadata[i]->diskInserted && (i == 0 || metadata[i - 1]->diskInserted)) {
                lastValidUnitIndex = i;
            }
            if (!metadata[i]->diskInserted) {
                // The first time we find a unit without a disk, break out; we're done
                break;
            }
        }
        // If we didn't find any valid units, then it'll stay at FFFFFFFF and we can use this value in our future code to know that we don't want to respond to any init commands
        // We don't want any of the invalid units to have unit numbers set, so clear out the unit numbers for any units after the last valid one
        for (uint32_t i = lastValidUnitIndex + 1; i < 4; i++) {
            unitNumbers[i] = 0xFFFFFFFF;
        }
    } else {
        lastValidUnitIndex = 3; // In floppy mode, set it to 3
    }

    // Once we get into this function, we should never return; we want to be stuck in SmartPort land forever until the next reset
    while (1) {
        // First up, check if the state of diskInserted has changed from false to true for any of our drives
        // And if it has, then set the diskSwitched flag for that drive
        for (uint32_t i = 0; i < 4; i++) {
            if (metadata[i]->diskInserted && !prevDiskInserted[i]) {
                diskSwitched[i] = true;
            }
            if (metadata[i]->diskInserted != prevDiskInserted[i]) {
                // If any of the drives have changed state, then set the anyDiskSwitched flag so that we can update lastValidUnitIndex and unitNumbers accordingly
                anyDiskSwitched = true;
            }
            prevDiskInserted[i] = metadata[i]->diskInserted; // And of course update prevDiskInserted to the current value
        }

        // Now read the state of the bus so we can figure out what's going on 
        uint32_t currentGPIO = REG_READ(GPIO_IN_REG);
        // Begin by checking the state of the /EN3.5 signal, which is used by the IIgs and I think the IIc+ to enable 3.5" drives on the bus
        // The 3.5" drive must come first in the physical drive chain, and when it gets enabled, it drives our PH[3:0] low to prevent our SP device from being selected
        // When the 3.5" drive is not enabled (/EN3.5 high), then the phase lines are forwarded right through to our SP device as usual
        // So we need to check the /EN3.5 state and override the phase lines to be low if it's asserted
        // But there's a catch: we route the /EN3.5 signal over a pin on the IDC-20 that's normally reserved for GND
        // If the user uses one of our adapters to connect to their Apple II, then the adapter routes /EN3.5 to the proper pin and everything is good
        // But if they connect directly to the II with a standard cable, /EN3.5 will be stuck grounded all the time, which would prevent our SP device from ever being selected
        // That's where the ignoreEN35 flag comes in; if it's set, then we ignore /EN3.5 entirely and always forward the phases through
        // We initially set this flag to true at startup so that we assume /EN3.5 is broken by default
        // But that means we need to check for that and clear the flag if we see /EN3.5 go high at any point; let's do that first
        if (ignoreEN35 && (currentGPIO & (1 << EN35))) {
            ignoreEN35 = false;
        }
        // Now that that's done, we can check the /EN3.5 state and override the phase lines to disable our SP device if /EN3.5 is asserted and we're not ignoring it
        if (!ignoreEN35 && !(currentGPIO & (1 << EN35))) {
            // Our SP device is disabled when PH[3:0] are low, so clear those bits in currentGPIO so that the rest of our code thinks we read that state from the bus
            currentGPIO &= ~((1 << PH3) | (1 << PH2) | (1 << PH1) | (1 << PH0));
        }

        // First, check for the reset state, which is when PH[3:0] = 0101
        // If we see this, then clear out all of our internal state, INCLUDING the unit numbers assigned to our 4 drives
        if (!(currentGPIO & (1 << PH3)) && (currentGPIO & (1 << PH2)) && !(currentGPIO & (1 << PH1)) && (currentGPIO & (1 << PH0))) {
            resetState(true);
            continue; // Make sure not to execute any other code if we're resetting
        }

        // Refresh our lastValidUnitIndex in case the UI has changed the diskInserted state of any of our drives
        // Only do it if a disk has been switched though; otherwise it's a complete waste of time since nothing has changed
        if (configSettings.emulMode == ModeSmartPortHD && anyDiskSwitched) {
            anyDiskSwitched = false; // Clear the anyDiskSwitched flag since we're handling it now
            lastValidUnitIndex = 0xFFFFFFFF;
            for (uint32_t i = 0; i < 4; i++) {
                if (metadata[i]->diskInserted && (i == 0 || metadata[i - 1]->diskInserted)) {
                    lastValidUnitIndex = i;
                }
                if (!metadata[i]->diskInserted) {
                    break;
                }
            }
            for (uint32_t i = lastValidUnitIndex + 1; i < 4; i++) {
                unitNumbers[i] = 0xFFFFFFFF;
            }
        } else if (configSettings.emulMode == ModeSmartPortFD) {
            lastValidUnitIndex = 3;
        }

        // And then check to see if we're enabled, which is when PH3 and PH1 are both high
        if ((currentGPIO & (1 << PH3)) && (currentGPIO & (1 << PH1))) {
            // If so, then check our current state to see what we should be doing
            switch (currentHandshakeState) {
                case Handshake_Idle:
                    // If we're just getting to idle, then turn off the activity LED
                    if (currLEDState != 0) {
                        currLEDState = 0;
                        REG_WRITE(GPIO_OUT_W1TC_REG, (1 << LED));
                    }
                    // And check to see if the host has pulled REQ high to start a handshake
                    if (currentGPIO & (1 << PH0)) {
                        // If so, then move to the data transfer state to either receive data from the host or send data to it
                        currentHandshakeState = Handshake_DataTransfer;
                        timeoutTimer = micros(); // Start the timeout timer so we can see if the data transfer times out
                    }
                    break;
                case Handshake_DataTransfer:
                    // In the data transfer state, we need to transmit or receive data for the current command
                    // Or if a 50ms timeout period has elapsed and the data transfer still hasn't completed, then we should just give up and return to idle
                    if (micros() - timeoutTimer > 50000) {
                        resetState(false);
                        continue;
                    }
                    // Also turn on the activity LED to indicate that we're doing something
                    if (currLEDState != 1) {
                        currLEDState = 1;
                        REG_WRITE(GPIO_OUT_W1TS_REG, (1 << LED));
                    }
                    // The amount of data to transfer and who's sending is entirely dependent on the current command and commandPhase
                    switch (currentCommandState) {
                        case Command_Idle:
                        {
                            // First do the obvious one; if we're idle but in the data transfer state, then the host is sending us a command packet
                            commandPhase = 0;
                            // So call receiveSPPacket to get the command packet in currentPacket
                            if (!receiveSPPacket(&currentPacket, &packetDataSize)) {
                                // If it returned false, then the host aborted the transfer, so reset to idle
                                resetState(false);
                                continue;
                            }
                            // Once we've got a full packet, decode its data into blockBuffer
                            decodeSPDataBuffer(currentPacket.data, blockBuffer, currentPacket.ODDCNT, currentPacket.GRP7CNT);
                            // Validate that the packet structure/checksum is correct
                            // We can pass 0x80 as the expected TYPE value even though it could also be 0xC0 since the validation function only checks the low nibble
                            currentStatus = validateSPPacket(&currentPacket, 0x80);
                            extendedCommand = (blockBuffer[0] & 0x40) != 0; // If the command byte has bit 6 set, then it's an extended command
                            // Normalize the command byte to be the same for both normal and extended commands by clearing bit 6; we now know which it is with extendedCommand
                            blockBuffer[0] &= 0xBF;
                            // And then make sure that it's address to one of our units
                            // If it's not addressed to one of our unit numbers, then just go back to idle and wait for the next command
                            bool foundUnit = false;
                            for (uint32_t i = 0; i < 4; i++) {
                                if (currentPacket.DEST == unitNumbers[i]) {
                                    // If the DEST matches one of our units, then set that unit and its index as the active unit
                                    foundUnit = true;
                                    activeUnitIndex = i;
                                    activeUnit = currentPacket.DEST;
                                    break;
                                }
                            }
                            if (!foundUnit) {
                                // If we failed to find the unit, then check to see if this is an INIT command
                                // Also be sure that lastValidUnitIndex is non-FFFFFFFF; if it IS FFFFFFFF, then we don't want to enumerate any units at all and can just abort
                                // Also be sure that the currentStatus is OK (meaning that this packet was validated); we don't want to execute a fake INIT command
                                if (blockBuffer[0] == 0x05 && lastValidUnitIndex != 0xFFFFFFFF && currentStatus == Status_OK) {
                                    // If it is, then we need to process it anyway and assign the specified unit number to the first unassigned drive slot
                                    activeUnitIndex = 0xFFFFFFFF; // Reset activeUnitIndex to an invalid value so we can check if we found a slot
                                    for (uint32_t i = 0; i < 4; i++) {
                                        // Abort the loop if we find a unit that doesn't have a disk inserted and we're in hard disk mode
                                        // We don't want to enumerate any hard disks that aren't inserted since they aren't removable
                                        // DO, however, enumerate uninserted floppy drives
                                        if (!metadata[i]->diskInserted && configSettings.emulMode == ModeSmartPortHD) {
                                            break;
                                        }
                                        // An unassigned slot has a unit number of FFFFFFFF
                                        if (unitNumbers[i] == 0xFFFFFFFF) {
                                            unitNumbers[i] = currentPacket.DEST;
                                            activeUnitIndex = i;
                                            activeUnit = currentPacket.DEST;
                                            break;
                                        }
                                    }
                                    if (activeUnitIndex == 0xFFFFFFFF) {
                                        // If we didn't find an unassigned slot, then go back to idle and wait for the next command
                                        resetState(false);
                                        continue;
                                    }
                                } else {
                                    // If it's not an INIT command, then go back to idle as well
                                    resetState(false);
                                    continue;
                                }
                            } else if (foundUnit && blockBuffer[0] == 0x05) {
                                // If we found the unit but it's an INIT command, then we should ignore it since this drive has already been assigned a unit number
                                resetState(false);
                                continue;
                            }

                            // Now parse the command packet to figure out what command the host is trying to execute
                            // No need to actually check the status here; we'll do that once we actually try to execute the command
                            // I know it may not make sense to even parse the command if the packet is invalid, but we have to because write commands require us to read in the data before responding
                            // Read blockBuffer[0] and set currentCommandState based on which command it is
                            // Remember that we normalized the command byte earlier to be the same for normal and extended commands
                            switch (blockBuffer[0]) {
                                case 0x00:
                                    currentCommandState = Command_Status;
                                    break;
                                case 0x01:
                                    currentCommandState = Command_Read;
                                    break;
                                case 0x02:
                                    currentCommandState = Command_Write;
                                    break;
                                case 0x03:
                                    currentCommandState = Command_Format;
                                    break;
                                case 0x04:
                                    currentCommandState = Command_Control;
                                    break;
                                case 0x05:
                                    currentCommandState = Command_Init;
                                    break;
                                default:
                                    currentCommandState = Command_Unknown;
                                    break;
                            }
                            // Now move onto the next handshake state since the data transfer is now done
                            currentHandshakeState = Handshake_DataTransferDone;
                            continue;
                            break;
                        }
                        case Command_Status:
                        case Command_Read:
                        case Command_Format:
                        case Command_Init:
                        case Command_Unknown:
                        {
                            // If we're in the data transfer state for a status, read, format, init, or unknown command, then we need to send back a data/status packet
                            // We're guaranteed to be in commandPhase 1 here, but might as well check anyway to be safe
                            if (commandPhase != 1) {
                                resetState(false);
                                continue;
                            }
                            // We already have the packet from the DataTransferDone state in commandPhase 0, so just send it back
                            // Use our nice and convenient sendSPPacket for this
                            // And make sure that RDA is an output before we start doing this
                            REG_WRITE(GPIO_ENABLE_W1TS_REG, (1 << RDA));
                            if (sendSPPacket(&currentPacket)) {
                                // If we successfully sent the packet, then move to the next handshake state to finish things up
                                retryCount++;
                                currentHandshakeState = Handshake_DataTransferDone;
                                // Once we're finished sending the packet, tri-state RDA again
                                REG_WRITE(GPIO_ENABLE_W1TC_REG, (1 << RDA));
                                timeoutTimer = micros(); // And start the timeout timer so we know if we need to retry
                                continue;
                            } else {
                                // If we failed to send the packet, then the host aborted the transfer, so reset to idle
                                resetState(false);
                                continue;
                            }
                            break;
                        }
                        case Command_Write:
                        {
                            // A write is a little more complex since we have to read data from the host in commandPhase 1 and then write status back out in commandPhase 2
                            if (commandPhase == 1) {
                                // So in commandPhase 1, use receiveSPPacket to read in the full data packet from the host
                                if (receiveSPPacket(&currentPacket, &packetDataSize)) {
                                    // Once the packet has come in, we have to validate it like we did for the command packet
                                    // Don't overwrite currentStatus though; if the command packet was invalid, then we want to propagate that error instead of this status
                                    SPStatus secondPacketStatus = validateSPPacket(&currentPacket, 0x82);
                                    if (currentStatus == Status_OK) {
                                        currentStatus = secondPacketStatus;
                                    }
                                    // It would be really weird for the unit number to be invalid here, but let's check and make sure it's valid anyway
                                    bool foundUnit = false;
                                    for (uint32_t i = 0; i < 4; i++) {
                                        if (currentPacket.DEST == unitNumbers[i]) {
                                            foundUnit = true;
                                            break;
                                        }
                                    }
                                    if (!foundUnit) {
                                        // If the unit number is invalid, then I'm actually not completely sure what we're supposed to do
                                        // So I guess maybe just set status to BADCMD or something?
                                        currentStatus = Status_BADCMD;
                                    }
                                    // Also decode the data into blockBuffer so that we can write it to the SD card
                                    decodeSPDataBuffer(currentPacket.data, blockBuffer, currentPacket.ODDCNT, currentPacket.GRP7CNT);
                                    // Finally, move to the next state so we can actually go do the write
                                    currentHandshakeState = Handshake_DataTransferDone;
                                } else {
                                    // If receiveSPPacket returned false, then the host aborted the transfer, so reset to idle
                                    resetState(false);
                                    continue;
                                }
                            } else if (commandPhase == 2) {
                                // In commandPhase 2, send a status packet back to the host to report how the write went
                                // This is a copy-paste of the way that we sent data for the status and read commands above
                                REG_WRITE(GPIO_ENABLE_W1TS_REG, (1 << RDA));
                                if (sendSPPacket(&currentPacket)) {
                                    retryCount++;
                                    currentHandshakeState = Handshake_DataTransferDone;
                                    REG_WRITE(GPIO_ENABLE_W1TC_REG, (1 << RDA));
                                    timeoutTimer = micros();
                                    continue;
                                } else {
                                    resetState(false);
                                    continue;
                                }
                            } else {
                                // If we somehow got into any other commandPhase, then something went seriously wrong, so reset to idle
                                resetState(false);
                                continue;
                            }
                            break;
                        }
                        case Command_Control:
                        {
                            // Handling a control command here is pretty much identical to a write command
                            // The only difference is that we can ignore the checksum in the data packet since apparently some hosts calculate it wrong for control commands
                            if (commandPhase == 1) {
                                if (receiveSPPacket(&currentPacket, &packetDataSize)) {
                                    SPStatus secondPacketStatus = validateSPPacket(&currentPacket, 0x82);
                                    if (currentStatus == Status_OK) {
                                        currentStatus = secondPacketStatus;
                                    }
                                    bool foundUnit = false;
                                    for (uint32_t i = 0; i < 4; i++) {
                                        if (currentPacket.DEST == unitNumbers[i]) {
                                            foundUnit = true;
                                            break;
                                        }
                                    }
                                    if (!foundUnit) {
                                        currentStatus = Status_BADCMD;
                                    }
                                    decodeSPDataBuffer(currentPacket.data, blockBuffer, currentPacket.ODDCNT, currentPacket.GRP7CNT);
                                    currentHandshakeState = Handshake_DataTransferDone;
                                } else {
                                    // Abort the transfer if receiveSPPacket returned false
                                    resetState(false);
                                    continue;
                                }
                            } else if (commandPhase == 2) {
                                REG_WRITE(GPIO_ENABLE_W1TS_REG, (1 << RDA));
                                if (sendSPPacket(&currentPacket)) {
                                    retryCount++;
                                    currentHandshakeState = Handshake_DataTransferDone;
                                    REG_WRITE(GPIO_ENABLE_W1TC_REG, (1 << RDA));
                                    timeoutTimer = micros();
                                    continue;
                                } else {
                                    resetState(false);
                                    continue;
                                }
                            } else {
                                // If we somehow got into any other commandPhase, then something went seriously wrong, so reset to idle
                                resetState(false);
                                continue;
                            }
                            break;
                        }
                    }
                    break;
                case Handshake_DataTransferDone:
                    // In the DataTransferDone state, we have essentially unlimited time (within reason) to do whatever we need to do in order to process the command
                    // For some commands, this is little more than forming a response packet, but for others it involves SD card accesses
                    // First, pull ACK low to signal that we've entered this state and are done with the data transfer
                    REG_WRITE(GPIO_ENABLE_W1TS_REG, (1 << WRPROT));
                    REG_WRITE(GPIO_ENABLE_W1TC_REG, (1 << RDA)); // And also put RDA back into high-z again
                    // And then figure out what we need to do based on the current command and commandPhase and then do it
                    switch (currentCommandState) {
                        case Command_Idle:
                        {
                            // This should be completely impossible...
                            resetState(false);
                            break;
                        }
                        case Command_Status:
                        {
                            // If we got a status command, then figure out what type of status the host wants and send it back
                            // Only form the status packet if we're in commandPhase 0; commandPhase 1 is the host's handshake for receiving the packet, at which point it's obviously already been formed
                            if (commandPhase == 0) {
                                // There are only two types of status that we care about; device status (0x00) and the device information block (0x03)
                                // Check byte 4 of the packet data to see if it's a valid status type
                                uint32_t packetLength = extendedCommand ? 5 : 4; // Assume it's a 4-byte or 5-byte status packet for for now, depending on whether it's normal or extended
                                // The status type is in byte 3 for extended commands and byte 4 for normal commands
                                uint8_t statusType = extendedCommand ? blockBuffer[3] : blockBuffer[4];
                                if (statusType == 0x00 || statusType == 0x03) {
                                    // Both of these status types require us to send back a status code and the drive's block count, so start by forming that
                                    // As a reminder from earlier, the bits of the status byte are:
                                        // Bit 7: 1 if it's a block device, 0 if it's a character device
                                        // Bit 6: 1 if writes are allowed, 0 if not
                                        // Bit 5: 1 if reads are allowed, 0 if not
                                        // Bit 4: 1 if disk in place, 0 if not
                                        // Bit 3: 1 if formatting is allowed, 0 if not
                                        // Bit 2: 1 if the disk is write-protected, 0 if not
                                        // Bit 1: Currently interrupting flag; just hard-code to 0
                                        // Bit 0: Disk switched flag; used for ejectable devices but stuck at 0 for non-ejectable ones
                                    // Our base status is going to be 0xE8, which is a block device allowing read/write/formatting, with no disk in place and no write-protect
                                    uint8_t statusByte = 0xE8;
                                    // We can modify the disk in place, disk switched, and write-protect bits from here if necessary
                                    // So set bit 4 if a disk is inserted in the current unit
                                    if (metadata[activeUnitIndex]->diskInserted) {
                                        statusByte |= 0x10;
                                    }
                                    // Set bit 0 if the disk was swapped
                                    // But only if we're emulating a floppy drive; hard drives aren't supposed to be removable and don't support this code
                                    if (diskSwitched[activeUnitIndex] && configSettings.emulMode == ModeSmartPortFD) {
                                        statusByte |= 0x01;
                                    }
                                    // Clear bits 6 and 3 and set bit 2 if the disk is read-only
                                    if (metadata[activeUnitIndex]->readOnly) {
                                        statusByte &= ~0x40;
                                        statusByte &= ~0x08;
                                        statusByte |= 0x04;
                                    }
                                    // And then stick this into blockBuffer[0]
                                    blockBuffer[0] = statusByte;
                                    // Now get the block count from the metadata and put it into blockbuffer[4:1] in little-endian format
                                    // Or fill it with zero if no disk is inserted
                                    // Extended commands use blockBuffer[4:1] for the block count, while normal commands use blockBuffer[3:1]
                                    // But we can just fill the whole thing no matter what and then use the packet length to differentiate
                                    if (metadata[activeUnitIndex]->diskInserted) {
                                        // The Apple II seems to freak out if the block count is ever reported to be greater than 0xFFFF, so cap it there
                                        // This appears to be true for both normal and extended commands, and is really stupid because this limits us to just 65536 blocks
                                        // Anyone who uses a bigger disk image will just lose out on the extra space
                                        uint32_t adjustedBlockCount = metadata[activeUnitIndex]->partitionSize >> 9;
                                        if (adjustedBlockCount > 0xFFFF) {
                                            adjustedBlockCount = 0xFFFF;
                                        }
                                        blockBuffer[1] = (adjustedBlockCount) & 0xFF;
                                        blockBuffer[2] = ((adjustedBlockCount) >> 8) & 0xFF;
                                        blockBuffer[3] = ((adjustedBlockCount) >> 16) & 0xFF;
                                        blockBuffer[4] = ((adjustedBlockCount) >> 24) & 0xFF;
                                    } else {
                                        blockBuffer[1] = 0;
                                        blockBuffer[2] = 0;
                                        blockBuffer[3] = 0;
                                        blockBuffer[4] = 0;
                                    }
                                    // If the status type is 0x00, then we're done now, but if it's 0x03, then we have more work to do
                                    if (statusType == 0x03) {
                                        // 0x03 means we need to also send the device information block, which is 25 or 26 bytes long depending on normal/extended
                                        // Bytes 0-3 (or 0-4) are the status/block count from before
                                        // Byte 4 or 5 is the length of the ID string, which is 11
                                        blockBuffer[4 + extendedCommand] = 11;
                                        // Bytes 5-20 or 6-21 are the ID string itself, padded with spaces to fill up the space
                                        // It's either ESFloppy HD or ESFloppy FD depending on whether we're emulating a hard or floppy drive
                                        if (configSettings.emulMode == ModeSmartPortHD) {
                                            memcpy(&blockBuffer[5 + extendedCommand], "ESFloppy HD     ", 16);
                                        } else {
                                            memcpy(&blockBuffer[5 + extendedCommand], "ESFloppy FD     ", 16);
                                        }
                                        // Byte 21 or 22 is the device type, which is 0x02 for a hard disk or 0x01 for a floppy
                                        if (configSettings.emulMode == ModeSmartPortHD) {
                                            blockBuffer[21 + extendedCommand] = 0x02;
                                        } else {
                                            blockBuffer[21 + extendedCommand] = 0x01;
                                        }
                                        // Byte 22 or 23 is the device sybtype, which decodes as:
                                            // Bit 7: 1 if it supports extended SP, 0 if not
                                            // Bit 6: 1 if it reports disk-swapped (0x2E) status codes, 0 if not
                                            // Bit 5: 1 if the device is fixed, 0 if it's ejectable
                                            // Bits 4-0: Reserved; should be 0
                                        // We support extended SP and report disk-swapped status codes, so bit 7 is always 1 and bit 6 is 1 for floppies
                                        // Bit 5 will depend on whether we're emulating a hard or floppy drive, so this byte will either be 0xA0 or 0xC0
                                        // Actually just kidding, 0xC0 makes the IIgs think that we're an Apple 3.5" Drive, which is different from a UniDisk 3.5" and requires an extra driver
                                        // So instead say 0x40, which works with the built-in driver and disables extended SP commands, which doesn't really matter anyway
                                        // Turns out I lied about the 0xA0 too; the IIgs ROM appears to send bad checksums when it does extended SP writes
                                        // And we reject those writes as we should, so it's impossible to get anything meaningful out of extended SP commands
                                        // So we'll set the subtype to 0x20 instead of 0xA0 for hard drives, disabling extended SP but marking it as non-removable
                                        if (configSettings.emulMode == ModeSmartPortHD) {
                                            blockBuffer[22 + extendedCommand] = 0x20;
                                        } else {
                                            blockBuffer[22 + extendedCommand] = 0x40;
                                        }
                                        // And finally, bytes 23-24 or 24-25 are the little-endian device version, which we'll say is 0x1000 for version 1.0.0
                                        blockBuffer[23 + extendedCommand] = 0x00;
                                        blockBuffer[24 + extendedCommand] = 0x10;
                                        // Also change the packetLength to 25 or 26 since we're now sending back longer status packet now
                                        packetLength = extendedCommand ? 26 : 25;
                                    }
                                    // Now that we've built the status info, we can create the status packet to send back to the host
                                    // The packet size is either 4-5 bytes or 25-26 bytes depending on whether it's a 0x00 or 0x03 status type
                                    // And the TYPE/AUX fields will be either 0x81/0x80 or 0xC1/0xC0 depending on whether it's a normal or extended command
                                    createSPPacket(&currentPacket, 0x80, activeUnit, extendedCommand ? 0xC1 : 0x81, extendedCommand ? 0xC0 : 0x80, currentStatus, blockBuffer, packetLength);
                                    // Note that we do NOT actually update diskSwitched here; that's only done in actual read and write commands
                                } else {
                                    // If the code is anything else, then send back an empty status packet with the STAT field set to BADCTL
                                    createSPPacket(&currentPacket, 0x80, activeUnit, extendedCommand ? 0xC1 : 0x81, extendedCommand ? 0xC0 : 0x80, Status_BADCTL, blockBuffer, 0);
                                }
                            }
                            break;
                        }
                        case Command_Read:
                        {
                            // If we got a read command, then figure out which block the host wants to read and send it back
                            // Only do this if we're in commandPhase 0 though
                            if (commandPhase == 0) {
                                // First up, ensure that the command is actually valid and there's a disk inserted; if not, then just send back an empty status packet
                                if (currentStatus != Status_OK || !metadata[activeUnitIndex]->diskInserted) {
                                    // If the command is invalid, then send back the invalid status; if the disk isn't inserted, then send back OFFLINE status
                                    createSPPacket(&currentPacket, 0x80, activeUnit, extendedCommand ? 0xC1 : 0x81, extendedCommand ? 0xC0 : 0x80, (currentStatus != Status_OK) ? currentStatus : Status_OFFLINE, blockBuffer, 0);
                                    break;
                                }
                                // For a read, the block number is in bytes 4-6 (normal command) or 3-6 (extended command) of the command packet in little-endian, so read that in
                                if (extendedCommand) {
                                    blockNumber = blockBuffer[3] | (blockBuffer[4] << 8) | (blockBuffer[5] << 16) | ((uint32_t)blockBuffer[6] << 24);
                                } else {
                                    blockNumber = blockBuffer[4] | (blockBuffer[5] << 8) | (blockBuffer[6] << 16);
                                }
                                // Wait for any pending SD ops to finish before we try to dispatch this new one
                                while (!sdTaskInterface->finished);
                                // Once it's done, start up a read for the requested block number
                                while (!tryToStartSDBlock(sdTaskInterface, activeUnitIndex, blockNumber, false));
                                // And wait for it to finish
                                while (!sdTaskInterface->finished);
                                // There are three ways that this could end: success, an out-of-bounds block number, or a disk that's not inserted
                                // We can figure out which happened by checking the resultCode of the sdTaskInterface
                                if (sdTaskInterface->resultCode == 2) {
                                    // A 2 means that the disk isn't inserted, so send back an empty status packet with STAT set to OFFLINE
                                    createSPPacket(&currentPacket, 0x80, activeUnit, extendedCommand ? 0xC1 : 0x81, extendedCommand ? 0xC0 : 0x80, Status_OFFLINE, blockBuffer, 0);
                                } else if (sdTaskInterface->resultCode == 1) {
                                    // A 1 means that the block number was out of bounds, so send back a status packet with STAT set to BADBLOCK
                                    createSPPacket(&currentPacket, 0x80, activeUnit, extendedCommand ? 0xC1 : 0x81, extendedCommand ? 0xC0 : 0x80, Status_BADBLOCK, blockBuffer, 0);
                                } else {
                                    // A 0 means that the read was successful, so send back the actual read data in a data packet with STAT set to OK
                                    // If the disk was just swapped, then send back an empty status packet with OFFLINE status instead, or with DISKSW status if it's an extended command
                                    if (diskSwitched[activeUnitIndex] && configSettings.emulMode == ModeSmartPortFD) {
                                        createSPPacket(&currentPacket, 0x80, activeUnit, extendedCommand ? 0xC1 : 0x81, extendedCommand ? 0xC0 : 0x80, extendedCommand ? Status_DISKSW : Status_OFFLINE, blockBuffer, 0);
                                    } else {
                                        createSPPacket(&currentPacket, 0x80, activeUnit, extendedCommand ? 0xC2 : 0x82, extendedCommand ? 0xC0 : 0x80, Status_OK, blockBuffer, 512);
                                    }
                                    // And then update diskSwitched so we don't send OFFLINE/DISKSW for more than one command
                                    diskSwitched[activeUnitIndex] = false;
                                }
                            }
                            break;
                        }
                        case Command_Write:
                        {
                            // A write command is broken into 3 phases
                            // In phase 0, we just receive the command and then wait for the data to come along in phase 1
                            // In phase 1, we receive the data, write it to the SD card, and then need to prep a status packet to send back
                            // And then in phase 2, we send the status packet back to the host and don't need to do anything here
                            if (commandPhase == 0) {
                                // In phase 0, we just need to read the block number from the command packet and store it for later
                                // We have to grab it now because the blockBuffer will be overwritten with the data in phase 1 and it'll vanish
                                if (extendedCommand) {
                                    blockNumber = blockBuffer[3] | (blockBuffer[4] << 8) | (blockBuffer[5] << 16) | ((uint32_t)blockBuffer[6] << 24);
                                } else {
                                    blockNumber = blockBuffer[4] | (blockBuffer[5] << 8) | (blockBuffer[6] << 16);
                                }
                            } else if (commandPhase == 1) {
                                // When we end up in phase 1, blockBuffer contains the data that the host wants to write, so simply extract the block number and write it
                                // We definitely want to double-check that the command validation passed first though!!!
                                // If it didn't pass, return an empty status packet with the invalid status
                                if (currentStatus != Status_OK) {
                                    createSPPacket(&currentPacket, 0x80, activeUnit, extendedCommand ? 0xC1 : 0x81, extendedCommand ? 0xC0 : 0x80, currentStatus, blockBuffer, 0);
                                    break;
                                }

                                // Otherwise, we're clear to proceed with the write; only do this if diskSwitched is false
                                // We don't want to accept writes when we're notifying the host that the disk was just swapped
                                if (!(diskSwitched[activeUnitIndex] && configSettings.emulMode == ModeSmartPortFD)) {
                                    // Before we actually write, check our write-protect status; if the disk is write-protected, then send back a status packet with a status of NOWRITE
                                    if (metadata[activeUnitIndex]->readOnly) {
                                        createSPPacket(&currentPacket, 0x80, activeUnit, extendedCommand ? 0xC1 : 0x81, extendedCommand ? 0xC0 : 0x80, Status_NOWRITE, blockBuffer, 0);
                                        break;
                                    }
                                    // Wait for any pending SD ops to finish
                                    while (!sdTaskInterface->finished);
                                    // And then start a write
                                    while (!tryToStartSDBlock(sdTaskInterface, activeUnitIndex, blockNumber, true));
                                    // And wait for it to finish
                                    while (!sdTaskInterface->finished);
                                    // As with reads, we could succeed, get an out of bounds block error, or a disk not inserted error
                                    // So handle all three of those here
                                    if (sdTaskInterface->resultCode == 2) {
                                        createSPPacket(&currentPacket, 0x80, activeUnit, extendedCommand ? 0xC1 : 0x81, extendedCommand ? 0xC0 : 0x80, Status_OFFLINE, blockBuffer, 0);
                                    } else if (sdTaskInterface->resultCode == 1) {
                                        createSPPacket(&currentPacket, 0x80, activeUnit, extendedCommand ? 0xC1 : 0x81, extendedCommand ? 0xC0 : 0x80, Status_BADBLOCK, blockBuffer, 0);
                                    } else {
                                        createSPPacket(&currentPacket, 0x80, activeUnit, extendedCommand ? 0xC1 : 0x81, extendedCommand ? 0xC0 : 0x80, Status_OK, blockBuffer, 0);
                                        diskSwitched[activeUnitIndex] = false;
                                    }
                                } else {
                                    // If diskSwitched is true, then we don't want to do the write, but we still need to send back a status packet
                                    // Just prepare a status packet with STAT set to OFFLINE or DISKSW depending on whether it's a normal or extended command
                                    createSPPacket(&currentPacket, 0x80, activeUnit, extendedCommand ? 0xC1 : 0x81, extendedCommand ? 0xC0 : 0x80, extendedCommand ? Status_DISKSW : Status_OFFLINE, blockBuffer, 0);
                                    // And clear diskSwitched too
                                    diskSwitched[activeUnitIndex] = false;
                                }
                            }
                            break;
                        }
                        case Command_Format:
                        {
                            // This one's stupidly-simple; we don't actually need to format anything on an SD card, so just send back a "success" response and that's about it
                            // We still need to potentially replace currentStatus with Status_OFFLINE/DISKSW if the disk was just swapped though or if there's no disk at all
                            SPStatus sendStatus = currentStatus;
                            if (diskSwitched[activeUnitIndex] && configSettings.emulMode == ModeSmartPortFD) {
                                sendStatus = extendedCommand ? Status_DISKSW : Status_OFFLINE;
                            } else if (!metadata[activeUnitIndex]->diskInserted) {
                                sendStatus = Status_OFFLINE;
                            } else if (metadata[activeUnitIndex]->readOnly) {
                                // Or with NOWRITE if the disk is write-protected
                                sendStatus = Status_NOWRITE;
                            }
                            if (commandPhase == 0) {
                                createSPPacket(&currentPacket, 0x80, activeUnit, extendedCommand ? 0xC1 : 0x81, extendedCommand ? 0xC0 : 0x80, sendStatus, blockBuffer, 0);
                                // Once again, don't update diskSwitched here; only do that in read/write commands
                            }
                            break;
                        }
                        case Command_Control:
                        {
                            // Control commands work like writes in that phase 0 is the command, phase 1 is the data, and phase 2 is our response
                            // This time though, the data in phase 1 is meaningless to us
                            if (commandPhase == 0) {
                                // In the same way that we had to cache the block number for writes, we need to cache the control code here
                                // Just store it in blockNumber since we don't need that for control commands
                                // Remember that blockNumber starts at index 3 for extended commands and index 4 for normal commands
                                blockNumber = extendedCommand ? blockBuffer[3] : blockBuffer[4];
                            } else if (commandPhase == 1) {
                                // The only 2 control codes we care about are reset (0x00) and eject (0x04), both in byte 4 of the command
                                if (blockNumber == 0x00 || blockNumber == 0x04) {
                                    // In either case, just prepare a "success" response packet with STAT set to either OK or OFFLINE/DISKSW depending on whether the disk was swapped
                                    // Note that we still return success on an eject request for a non-removable disk; we just ignore it
                                    createSPPacket(&currentPacket, 0x80, activeUnit, extendedCommand ? 0xC1 : 0x81, extendedCommand ? 0xC0 : 0x80, (diskSwitched[activeUnitIndex] && configSettings.emulMode == ModeSmartPortFD) ? (extendedCommand ? Status_DISKSW : Status_OFFLINE) : currentStatus, blockBuffer, 0);
                                    // If it was an eject command, then we also need to eject the current disk (if it's removable)
                                    if (blockNumber == 0x04 && configSettings.emulMode == ModeSmartPortFD) {
                                        // Wait for the SD task to finish anything it's doing
                                        while (sdTaskInterface->finished == false);
                                        // And then set up the "close image" command
                                        sdTaskInterface->command = CLOSE_IMAGE;
                                        sdTaskInterface->finished = false;
                                        sdTaskInterface->readDrive = activeUnitIndex;
                                        __sync_synchronize();
                                        sdTaskInterface->start = true; // Finally, start the task

                                        // Also, clear the diskSwiched flag for this drive so that we can set it again if a new disk is inserted
                                        diskSwitched[activeUnitIndex] = false;
                                    }
                                    // No need to do anything extra for a reset command; all our state gets reset in Handshake_HostReady anyway
                                    // Don't touch diskSwitched here either
                                } else {
                                    // Otherwise, send back a "failure" response packet with STAT set to BADCTL
                                    createSPPacket(&currentPacket, 0x80, activeUnit, extendedCommand ? 0xC1 : 0x81, extendedCommand ? 0xC0 : 0x80, Status_BADCTL, blockBuffer, 0);
                                }
                            }
                            break;
                        }
                        case Command_Init:
                        {
                            // The init command is also stupidly-simple; we already assigned the unit number to our drive slot, so all we need to do here is send back a success packet
                            // I don't think we even need to check for a disk swap here, so the status should always be either OK or CHAINEND
                            // Remember that we respond with status OK if the unit we just assigned is NOT at the end of the chain, and CHAINEND if it IS the last one in the chain
                            // Remember that we can determine if we're at the end of the chain by checking if activeUnitIndex is >= lastValidUnitIndex
                            if (commandPhase == 0) {
                                createSPPacket(&currentPacket, 0x80, activeUnit, extendedCommand ? 0xC1 : 0x81, extendedCommand ? 0xC0 : 0x80, (activeUnitIndex >= lastValidUnitIndex) ? Status_CHAINEND : Status_OK, blockBuffer, 0);
                                // I guess we also need to clear diskSwitched here just to be safe
                                diskSwitched[activeUnitIndex] = false;
                            }
                            break;
                        }
                        case Command_Unknown:
                        {
                            // Finally, in the case of an unknown command, just send back a "failure" response packet with STAT set to BADCMD
                            // No need to do the disk-swapped check here since the command is invalid anyway and we always want the status to be BADCMD
                            if (commandPhase == 0) {
                                createSPPacket(&currentPacket, 0x80, activeUnit, extendedCommand ? 0xC1 : 0x81, extendedCommand ? 0xC0 : 0x80, Status_BADCMD, blockBuffer, 0);
                            }
                            break;
                        }
                    }
                    currentHandshakeState = Handshake_HostReady; // Now that any processing has been completed, move to the next handshake state
                    timeoutTimer = micros(); // Also start the timeout timer so that we can time out if the host doesn't acknowledge us fast enough
                    break;
                case Handshake_HostReady:
                    // This is the last state of a handshake; by the time we get here, all data transfer and processing is done
                    // So our only real jobs here are to make sure the host accepted any data we just sent it and to move to the next commandPhase
                    // Now figure out what command we're in to determine how to approach all this
                    switch (currentCommandState) {
                        case Command_Idle:
                            // This should never happen
                            resetState(false);
                            break;
                        case Command_Status:
                        case Command_Read:
                        case Command_Format:
                        case Command_Init:
                        case Command_Unknown:
                            // For all of these 2-phase commands, we handle things the same way
                            // Check if the host has pulled REQ low yet to indicate that it's ready to continue
                            if (!(currentGPIO & (1 << PH0))) {
                                // If so, assert ACK to indicate that we're ready to move on
                                REG_WRITE(GPIO_ENABLE_W1TC_REG, (1 << WRPROT));
                                // And then just move straight to the next commandPhase if we were in commandPhase 0
                                if (commandPhase == 0) {
                                    commandPhase = 1;
                                    // And then move back to the idle state to wait for the host to handshake with us again
                                    currentHandshakeState = Handshake_Idle;
                                } else {
                                    // If we were in commandPhase 1, then we just finished sending a response packet to the host
                                    // But we need to make sure that the host actually accepted it
                                    // If the host deasserted REQ within 500us of the data transmission finishing, then it accepted the packet just fine
                                    if (micros() - timeoutTimer < 500) {
                                        // In that case, we're now done with this command, so reset everything to prep for the next command
                                        resetState(false);
                                        continue;
                                    } else {
                                        // If not, then the host didn't accept the packet, so we need to retry sending it
                                        // So just go back to idle without incrementing commandPhase so that the host can handshake again and try to resend it
                                        if (retryCount < 6) {
                                            currentHandshakeState = Handshake_Idle;
                                            timeoutTimer = micros(); // Also restart the timeout timer
                                        } else {
                                            // But if we're already retried 5 times and the host still isn't accepting the packet, then just give up and reset to idle
                                            resetState(false);
                                        }
                                    }
                                }
                            // If the host still hasn't pulled REQ low after 10ms of waiting, then this is another signal that we need to retry the transmission
                            } else if (micros() - timeoutTimer > 10000) {
                                // If we're in the first commandPhase, then it doesn't make sense to retry since we didn't send anything, so just go back to idle
                                if (commandPhase == 0) {
                                    resetState(false);
                                } else {
                                    // But if we're in the second commandPhase, then we need to retry sending the packet
                                    if (retryCount < 6) {
                                        currentHandshakeState = Handshake_Idle;
                                        timeoutTimer = micros();
                                    } else {
                                        resetState(false);
                                    }
                                }
                            }
                            break;
                        case Command_Write:
                        case Command_Control:
                            // We handle the two 3-phase commands together too
                            // This works the same way as the 2-phase commands, except that we move straight through phases 0 and 1 and only do the retry stuff on 2
                            if (!(currentGPIO & (1 << PH0))) {
                                REG_WRITE(GPIO_ENABLE_W1TC_REG, (1 << WRPROT));
                                if (commandPhase < 2) {
                                    commandPhase++;
                                    currentHandshakeState = Handshake_Idle;
                                } else {
                                    if (micros() - timeoutTimer < 500) {
                                        resetState(false);
                                        continue;
                                    } else {
                                        if (retryCount < 6) {
                                            currentHandshakeState = Handshake_Idle;
                                            timeoutTimer = micros();
                                        } else {
                                            resetState(false);
                                        }
                                    }
                                }
                            } else if (micros() - timeoutTimer > 10000) {
                                if (commandPhase < 2) {
                                    resetState(false);
                                } else {
                                    if (retryCount < 6) {
                                        currentHandshakeState = Handshake_Idle;
                                        timeoutTimer = micros();
                                    } else {
                                        resetState(false);
                                    }
                                }
                            }
                            break;
                    }
                    break;
            }
        } else {
            // If the bus is disabled, then clear out our current state (besides our assigned unit numbers) to get back to idle
            resetState(false);
        }

    }
}
