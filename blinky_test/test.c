#include <stdint.h>
#include <stdbool.h>
#include "inc/hw_memmap.h"
#include "driverlib/sysctl.h"
#include "driverlib/gpio.h"

int main(void) {
    // Set the clock to run at 40 MHz
    SysCtlClockSet(SYSCTL_SYSDIV_5 | SYSCTL_USE_PLL | SYSCTL_XTAL_16MHZ | SYSCTL_OSC_MAIN);

    // Enable the GPIO Port F peripheral (where the on-board LEDs are)
    SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOF);

    // Configure the LED pins (PF1 = Red, PF2 = Blue, PF3 = Green) as outputs
    GPIOPinTypeGPIOOutput(GPIO_PORTF_BASE, GPIO_PIN_1 | GPIO_PIN_2 | GPIO_PIN_3);

    while (1) {
        // Turn on the Blue LED (PF2)
        GPIOPinWrite(GPIO_PORTF_BASE, GPIO_PIN_1 | GPIO_PIN_2 | GPIO_PIN_3, GPIO_PIN_2);
        SysCtlDelay(SysCtlClockGet() / 3); // 1 Second Delay

        // Turn on the Green LED (PF3)
        GPIOPinWrite(GPIO_PORTF_BASE, GPIO_PIN_1 | GPIO_PIN_2 | GPIO_PIN_3, GPIO_PIN_3);
        SysCtlDelay(SysCtlClockGet() / 3); // 1 Second Delay
    }
}
