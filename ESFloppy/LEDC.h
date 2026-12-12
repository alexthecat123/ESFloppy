// Header file for LEDC functions; we have to handle the LEDC manually to achieve the speed that we need

// Some defines for register addresses
#define LEDC_BASE 0x60019000
#define SYSTEM_BASE 0x600C0000
#define GPIO_BASE 0x60004000

#define SYSTEM_PERIP_CLK_EN0_REG (SYSTEM_BASE + 0x18)
#define SYSTEM_PERIP_RST_EN0_REG (SYSTEM_BASE + 0x20)

#define LEDC_CH0_CONF0_REG (LEDC_BASE + 0x00)
#define LEDC_CH0_CONF1_REG (LEDC_BASE + 0x0C)
#define LEDC_CONF_REG (LEDC_BASE + 0xD0)
#define LEDC_CH0_HPOINT_REG (LEDC_BASE + 0x04)
#define LEDC_CH0_DUTY_REG (LEDC_BASE + 0x08)
#define LEDC_CH0_DUTY_R_REG (LEDC_BASE + 0x10)
#define LEDC_TIMER0_CONF_REG (LEDC_BASE + 0xA0)
#define LEDC_TIMER0_VALUE_REG (LEDC_BASE + 0xA4)
#define LEDC_INT_RAW_REG (LEDC_BASE + 0xC0)
#define LEDC_INT_CLR_REG (LEDC_BASE + 0xCC)

// This function gives the LEDC control over the specified pin
// Since it's inline, we have to both declare AND define it here in the header file
inline __attribute__((__always_inline__)) void LEDCControl(uint32_t pin) {
    // Route LEDC channel 0 to the specified GPIO pin
    REG_WRITE((GPIO_BASE + 0x554 + (pin * 4)), ((REG_READ((GPIO_BASE + 0x554 + (pin * 4))) & 0xFFFFFE00) | 73));
}

// This function gives GPIO control over the specified pin
// As with the above function, it's inline so we have to both declare and define it here in the header file
inline __attribute__((__always_inline__)) void GPIOControl(uint32_t pin) {
    // Route the specified GPIO pin to normal GPIO function
    REG_WRITE((GPIO_BASE + 0x554 + (pin * 4)), ((REG_READ((GPIO_BASE + 0x554 + (pin * 4))) & 0xFFFFFE00) | 256));
}

// Initializes the LEDC peripheral and routes it to the specified pin
void initLEDC(uint32_t pin);

// Sets the frequency (and resolution, they kind of go together) of the LEDC's timer and PWM pulse
void setFreq(uint32_t freq, uint32_t resolution);

// Sets the frequency and resolution, but is inline andtakes raw divider values instead of computing them; use this when you need max speed
inline __attribute__((__always_inline__)) void setFreqRaw(uint32_t divider, uint32_t resolution) {
    // Start by masking the divider downto just 18 bits since the rest are reserved in the LEDC timer register
    divider &= 0x3FFFF;
    // Then set the frequency to that final computed value value
    REG_WRITE(LEDC_TIMER0_CONF_REG, ((REG_READ(LEDC_TIMER0_CONF_REG) & 0xFFC0000F) | (divider << 4)));
    // And then set the timer resolution to whatever's specified in our resolution variable
    REG_WRITE(LEDC_TIMER0_CONF_REG, ((REG_READ(LEDC_TIMER0_CONF_REG) & 0xFFFFFFF0) | resolution));
    // Then start the timer by pulling it out of reset
    REG_CLR_BIT(LEDC_TIMER0_CONF_REG, 1 << 23);
    // And finally, set the LEDC_TIMER0_PARA_UP bit to commit these timer configuration changes
    REG_SET_BIT(LEDC_TIMER0_CONF_REG, 1 << 25);
}

// Sets the duty cycle of the LEDC's PWM pulse
void setDuty(uint32_t duty);

// Enables or disables the output of the LEDC
void enableLEDCOutput(bool enabled);