```text
 ____  _____    ___     _______ ____  ____  
| __ )| ____|  / \ \   / / ____|  _ \| ___| 
|  _ \|  _|   / _ \ \ / /|  _| | |_) |___ \ 
| |_) | |___ / ___ \ V / | |___|  _ < ___) |
|____/|_____/_/   \_\_/  |_____|_| \_\____/ 
```

# Cryptographic Automotive Software Handler and Bootloader (CrASHBoot)

Installation and development guide for the most secure (TM) automotive bootloader on the planet! We guarentee that cars running our software will be unhackable (provided hacking is not attempted). Of all the automotive bootloaders, this is certainly one of them. Read on and tremble at our embedded security skillz.

# Project Structure
```
├── bootloader *
│   ├── bin
│   │   ├── bootloader.bin
│   ├── src
│   │   ├── bootloader.c
│   │   ├── startup_gcc.c
│   ├── bootloader.ld
│   ├── Makefile
├── firmware
│   ├── bin
│   │   ├── firmware.bin
│   ├── lib
│   ├── src
├── lib
│   ├── driverlib
│   ├── inc
│   ├── uart
├── tools *
│   ├── bl_build.py
│   ├── fw_protect.py
│   ├── fw_update.py
│   ├── util.py
├── README.md

Directories marked with * are part of the CrASHBoot system
```

## Bootloader

The `bootloader` directory contains source code that is compiled and loaded onto the TM4C microcontroller. The bootloader manages which firmware can be updated to the TM4C. When connected to the fw_update tool, the bootloader checks the version of the new firmware against the internal firmware version before accepting the new firmware.

The bootloader will also start the execution of the loaded vehicle firmware.

### bootloader.c

Overview: This code will make sure that updates sent to the car company are genuine and unmodified before installing it, keeps the firmware encrypted so competitors can’t steal it, and blocks attackers from installing old vulnerable versions. It uses AES-128-GCM which encrypts the firmware and produces an authentication tag which seals the whole message.

#### Each function’s functionality:
- main: This function prints a welcome banner and then loops, reading one byte at a time. The character U triggers an update and B triggers a boot, this does not have security logic by itself.
- load_firmware: This receives an encrypted firmware image over serial and decrypts it piece by piece, checks the authentication tag and installs the firmware only if everything verifies. Along the way it checks the version number to block rollback attacks and invalidates the old firmware. If any of these checks fail it errors out and resets the board.
- invalidate_metadata: Runs at the start of each update. It marks the current firmware as invalid so the board won't boot it. This way, if an update fails partway through, the broken firmware can't run.
- program_flash: Writes the decrypted firmware into flash memory one page at a time. It first erases the page it's about to write to, since flash has to be cleared before new data can go in. Then it writes the data in 4-byte chunks, because that's the size the flash hardware works with. If the data doesn't divide evenly into 4-byte chunks, the leftover 1 to 3 bytes are packed into one last chunk and padded with filler so nothing extra gets written past the real data.
- boot_firmware: Runs when B is received. It checks that firmware is actually there and that it was marked valid, which only happens after the authentication tag passes. If both checks pass, it prints the firmware's release message and starts running the firmware. If not, it locks the board until a valid update is installed.


## Tools

There are three python scripts in the `tools` directory which are used to:

1. Provision the bootloader (`bl_build.py`)
2. Package the firmware (`fw_protect.py`)
3. Update the firmware to a TM4C with a provisioned bootloader (`fw_update.py`)

### bl_build.py

This script calls `make` in the `bootloader` directory.

Generates fresh AES key every build and builds the bootloader.
- AES-128
- Replaces old AES key; firmware encrypted using the old key will not authenticate against a newly build bootloader
Writes 32 hex characters to secret_build_output.txt
- Constructs bootloader/inc/secrets.h
make_bootloader() runs make


### fw_protect.py

This script bundles the version and release message with the firmware binary.

Overview: Takes unprotected firmware + secret_build_output.txt + version + release message. Then, encrypts firmware+message with AES-GCM using secret key. Then, creates a tag (MAC) to authenticate header and firmware. Then, outputs header + ciphertext + tag into fw_prot.bin

#### load_aes_key:
takes the private key from secret_build_output.txt
#### protect_firmware:
1. takes in secret_build_output.txt, version, message
2. appends null terminated message to end of unprotected firmware →pads it to 16 byte (?)
3. creates header w magic + version + firmware size + encrypted data size + iv
4. encrypts firmware →creates a tag + ciphertext 
5. writes header + ciphertext + tag to fw_prot.bin


### fw_update.py

This script opens a serial channel with the bootloader, then writes the firmware metadata and binary broken into data frames to the bootloader.

Securely sends new firmware updates to the Tiva:

Establishes a connection and starts a handshake protocol. The script reads the firmware file and splits the binary file into three sections: Header (first 22 bytes), Ciphertext, and Authentication Tag (last 16 bytes). The script makes sure that the encrypted firmware length is a multiple of 16 bytes for the block cipher. It reads the first 10 bytes of the header to see the ciphertext size, firmware version, and unencrypted size. It clears the leftover boot banner text. It completes the handshake and then splits the data into up to 1024 byte chunks (frame size). Each chunk starts with a 2 byte big endian length and then has the encrypted data chunk. It then sends every chunk one by one and verifies every frame was sent successfully. The device verifies the authentication tag and then flashes the firmware before closing the connection.

# Building and Flashing the Bootloader

1. Enter the `tools` directory and run `bl_build.py`

```
cd ./tools
python bl_build.py
```

2. Flash the bootloader using `lm4flash` tool
   
```
sudo lm4flash ../bootloader/bin/bootloader.bin
```

## Using WolfSSL

In order to use the WolfSSL cryptographic functionality, you will need to first clone the WolfSSL repository. This repository contains WolfSSL as a submodule:

Run to clone wolfssl to ./lib
```
git submodule update --init --recursive
```

You must also uncomment the wolfssl build instructions in the ./bootloader/Makefile in order to include WolfSSL in your build.

A sample `user_settings.h` is available in the ./bootloader/inc directory. This will allow you to configure the library to suit your project needs.

# Bundling and Updating Firmware

1. Enter the firmware directory and `make` the example firmware. You will not have to design a firmware for this challenge, teams will be provided with firmwares built by the instructors during the attack phase. The `firmware` directory contains an example firmware.

```
cd ../firmware
make
```

2. Enter the tools directory and run `fw_protect.py`

```
cd ../tools
python fw_protect.py --infile ../firmware/bin/firmware.bin --outfile firmware_protected.bin --version 2 --message "Firmware V2"
```

This creates a firmware bundle called `firmware_protected.bin` in the tools directory.

3. Reset the TM4C by pressig the RESET button

4. Run `fw_update.py`

```
python fw_update.py --firmware ./firmware_protected.bin --port <Path to your Tiva (/dev/ttyACM0, /dev/tty.usb...)> --debug
```

If the firmware bundle is accepted by the bootloader, the `fw_update.py` tool will report it wrote all frames successfully.

Additional firmwares can be updated by repeating steps 3 and 4, but only firmware versions higher than the one flashed to the board (or version 0) will be accepted.

# Interacting with the Bootloader

Using `pyserial` module:

```
python -m serial.tools.miniterm /dev/ttyACM0 115200
```

You can now interact with the bootloader and firmware! Type 'B' to boot.

Exit miniterm: `Ctrl-]`
Exit picocom: `Ctrl-A X`

# Launching the Debugger
Use OpenOCD with the configuration files for the board to get it into debug mode and open GDB server ports:
```bash
openocd -f /usr/share/openocd/scripts/interface/ti-icdi.cfg -f /usr/share/openocd/scripts/board/ti_ek-tm4c123gxl.cfg
```

Start GDB and connect to the main OpenOCD debug port:
```bash
gdb-multiarch -ex "target extended-remote localhost:3333" bootloader/bin/bootloader.axf
```

Go to `main` function and set a breakpoint
```
layout src
list main
break bootloader.c:50
```

Thank you.

```text
                   |    :|
                   |     |
                   |    .|
               ____|    .|
             .' .  ).   ,'
           .' c   '7 ) (
       _.-"       |.'   `.
     .'           "8E   :|
     |          _}""    :|
     |         (   |     |
    .'         )   |    :|
.odCG8o_.---.__8E  |    .|
`Y8MMP""       ""  `-...-'   cgmm
```

Copyright 2024 The MITRE Corporation. ALL RIGHTS RESERVED <br>
Approved for public release. Distribution unlimited 23-02181-25.
