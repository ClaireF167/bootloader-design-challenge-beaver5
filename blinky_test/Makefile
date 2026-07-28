# Simple Makefile to compile the LED Blinky test
LIB=../design-challenge-beaver5/lib
CFLAGS=-mthumb -mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard -ffunction-sections -fdata-sections -std=c99 -Wall -DPART_TM4C123GH6PM -O0 -I${LIB}

all: blink.bin

blink.o: src/blink.c
	arm-none-eabi-gcc $(CFLAGS) -c -o blink.o src/blink.c

startup_gcc.o: src/startup_gcc.c
	arm-none-eabi-gcc $(CFLAGS) -c -o startup_gcc.o src/startup_gcc.c

blink.axf: blink.o startup_gcc.o
	arm-none-eabi-ld -T blink.ld --entry ResetISR -o blink.axf blink.o startup_gcc.o ${LIB}/driverlib/bin/libdriver.a

blink.bin: blink.axf
	arm-none-eabi-objcopy -O binary blink.axf blink.bin
	mkdir -p bin
	cp blink.bin bin/blink.bin

clean:
	rm -f *.o blink.axf bin/blink.bin