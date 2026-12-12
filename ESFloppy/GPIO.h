// Header file for GPIO functions
#include "types.h"

// All of these functions except initPins are inline to maximize speed
// And since they're inline, we have to both declare AND define them here in the header file
// We'll define initPins here too, just to avoid having a separate GPIO.cpp file for a single function

// All this code is stolen almost verbatim from ESProFile, just with the pins changed
// Never mind, that's actually not true anymore; pretty much everything has been rewritten now
// They're all inline functions to maximize speed

// These functions set/clear RDA and SNS with direct register writes
inline __attribute__((__always_inline__)) void writeRDA(bool state){
    if(state){
        REG_WRITE(GPIO_OUT_W1TS_REG, 0b1 << RDA);
    }
    else{
        REG_WRITE(GPIO_OUT_W1TC_REG, 0b1 << RDA);
    }
}

inline __attribute__((__always_inline__)) void writeSNS(bool state){
    if(state){
        REG_WRITE(GPIO_OUT_W1TS_REG, 0b1 << SNS);
    }
    else{
        REG_WRITE(GPIO_OUT_W1TC_REG, 0b1 << SNS);
    }
}

// And here's a function to set all of our pins to the correct direction and state based
// Since some of the pins are reused for different purposes depending on the emulation mode, we need to set them based on emulMode
inline void initPins(EmulMode emulMode) {
    pinMode(LED, OUTPUT);
    pinMode(RDA, OUTPUT);
    pinMode(WRD, INPUT);
    if (emulMode == ModeTwiggy) {
        // On Twiggy, SNS_PWM_WRPROT is SNS, which is an output
        pinMode(SNS_PWM_WRPROT, OUTPUT);
        // Set SNS low to avoid asserting any of the Twiggy registers
        digitalWrite(SNS, LOW);
    } else {
        // In Sony/DCD modes, SNS_PWM_WRPROT is PWM, which is an input
        // In Disk II and /// modes, it's WRPROT, which is actually an output, but we'll set it as an input here since the Disk II and SP code handles the pin direction for us
        pinMode(SNS_PWM_WRPROT, INPUT);
    }
    pinMode(WRQ, INPUT);
    // HDS is repurposed as /A2EMUL on Disk ///, but it's an input in both cases
    // Make sure it's pulled up so that /A2EMUL is high when nothing is connected to it
    pinMode(HDS_A2EMUL, INPUT_PULLUP);
    pinMode(PH3, INPUT);
    pinMode(PH2, INPUT);
    pinMode(PH1, INPUT);
    pinMode(PH0, INPUT);
    // MT1_EN35_INT_EXT is MT1 on Twiggy, /EN3.5 on Disk II, and INT/EXT on Disk ///; it's an input in all cases
    // Once again, put a pullup on it so that /EN3.5 floats high
    // Only enable the pullup if we're not in Twiggy mode; we don't want MT1 floating high because that turns on the motor
    // In fact, in Twiggy mode, we probably want to pull down instead
    if (emulMode != ModeTwiggy) {
        pinMode(MT1_EN35_INT_EXT, INPUT_PULLUP);
    } else {
        pinMode(MT1_EN35_INT_EXT, INPUT_PULLDOWN);
    }
    // MT0_ENABLE3 is MT0 on Twiggy and /ENABLE3 on Disk ///; it's an input in both cases, and pull it up so /ENABLE3 floats high
    // Same deal here; do a pullup in all cases except Twiggy, where we want a pulldown
    if (emulMode != ModeTwiggy) {
        pinMode(MT0_ENABLE3, INPUT_PULLUP);
    } else {
        pinMode(MT0_ENABLE3, INPUT_PULLDOWN);
    }
    // Same deal for DR1_ENABLE1 (DR1 on Sony/Twiggy, /ENABLE1 on Disk II and ///))
    pinMode(DR1_ENABLE1, INPUT_PULLUP);
    // And DR0_ENABLE2 (DR0 on Twiggy, /ENABLE2 on Disk II and ///)
    pinMode(DR0_ENABLE2, INPUT_PULLUP);
    pinMode(PREV, INPUT);
    pinMode(SEL, INPUT);
    pinMode(NEXT, INPUT);
    pinMode(LISAFPGA_SENSE, INPUT_PULLUP);
    digitalWrite(LED, LOW); // Turn off the LED initially
    digitalWrite(RDA, HIGH); // And keep RDA high to signify no drive connected until everything is set up
}