#!/usr/bin/env python

# Copyright 2024 The MITRE Corporation. ALL RIGHTS RESERVED
# Approved for public release. Distribution unlimited 23-02181-25.

"""
Firmware Updater Tool

A frame consists of two sections:
1. Two bytes for the length of the data section
2. A data section of length defined in the length section

[ 0x02 ]  [ variable ]
--------------------
| Length | Data... |
--------------------

We write a frame to the bootloader, then wait for it to respond with an
OK message so we can write the next frame. The OK message in this case is
just a zero
"""

import argparse
import struct
import time
import serial

from util import *


RESP_OK = b"\x00"
RESP_ERROR = b"\x01"
FRAME_SIZE = 1024
HEADER_SIZE = 22
TAG_SIZE = 16
UPDATE_ACK = b"U_READY\n"

def check_resp(ser, stage):
    # checks for success by reading a 1 byte response from the bootloader and if the bootloader rejects the data, thr update process is halted
    resp = ser.read(1)
    if resp == RESP_OK:
        return
    if resp == RESP_ERROR:
        raise RuntimeError(f"Bootloader REJECTED at {stage} (sent ERROR)")
    if resp == b"":
        raise RuntimeError(f"Timeout at {stage} — bootloader may have hung")
    raise RuntimeError(f"Desync at {stage}: got {resp!r} — board reset at an earlier stage")

def wait_for_handshake(ser):
    """Consume the bootloader's full multi-byte handshake response. reads byte by byte until it recieves a string indicating its ready. makes sure the bootleader is ready to receive the header."""
    buf = b""
    while not buf.endswith(UPDATE_ACK):
        byte = ser.read(1)
        if not byte:
            raise RuntimeError("Timeout waiting for bootloader handshake")
        buf += byte
    return buf

def send_header(ser, header, debug=False):
    #sends the 22 byte header 
    assert(len(header) == HEADER_SIZE)
    magic, version, fw_size, enc_size = struct.unpack(">IHHH", header[:10])
    print(f"Version: {version}\nFirmware size: {fw_size} bytes\nCiphertext size: {enc_size} bytes\n")

#clear leftover boot banner text before starting
    time.sleep(0.5)                                    
    ser.reset_input_buffer()
    # Handshake for update
    ser.write(b"U")

    print("Waiting for bootloader to enter update mode...")
    wait_for_handshake(ser)

    # Send header.
    if debug:
        print_hex(header)

    ser.write(header)

    # Wait for an OK from the bootloader. The bootloader will reject it, if its too old.
    check_resp(ser, "header")

def send_frame(ser, frame, idx=None, debug=False):
    ser.write(frame)  # Write the frame...

    if debug:
        print_hex(frame)

    stage = f"frame {idx}" if idx is not None else "frame"
    check_resp(ser, stage)


def send_tag(ser, tag, debug=False):
    # sends the 16 byte authentication tag
    assert len(tag) == TAG_SIZE
    if debug:
        print_hex(tag)
    ser.write(tag)
    check_resp(ser, "tag")                             

def update(ser, infile, debug):
    #updates
    
    #read the firmware
    with open(infile, "rb") as fp:
        firmware_blob = fp.read()

    # split the binary into three sections: header, tag, and ciphertext
    header = firmware_blob[:HEADER_SIZE]
    tag = firmware_blob[-TAG_SIZE:]
    ciphertext = firmware_blob[HEADER_SIZE:-TAG_SIZE]

    # makes sure that the encrypted payload is 16 byte aligned 
    if len(ciphertext) % 16 != 0:
        raise ValueError("Ciphertext length is not a multiple of 16 bytes")

    # sends header (duh)
    send_header(ser, header, debug=debug)

    # send the ciphertext in chunks of up to 1024 bytes (frame size):
    for idx, frame_start in enumerate(range(0, len(ciphertext), FRAME_SIZE)):
        #extract chunk
        data = ciphertext[frame_start : frame_start + FRAME_SIZE]

        # Construct frame; 
        frame = struct.pack('>H', len(data)) + data

        #sends frame and waits 
        send_frame(ser, frame, idx=idx, debug=debug)  
        print(f"Wrote frame {idx} ({len(frame)} bytes)")

    print("Done writing firmware.")

    # Send a zero length payload to tell the bootlader to finish writing it's page.
    ser.write(b'\x00\x00')
    check_resp(ser, "EOF frame")                     
    print(f"Wrote zero length frame (2 bytes)")

    #sned GCM auth tag; bootloader commits only if success
    send_tag(ser, tag, debug=debug)
    print("Tag accepted. Update successful.")
    return 


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Firmware Update Tool")

    parser.add_argument("--port", help="Provide a path to the Tiva device (default=/dev/ttyACM0)", default='/dev/ttyACM0', required=False)
    parser.add_argument("--firmware", help="Path to firmware image to load.", required=True)
    parser.add_argument("--debug", help="Enable debugging messages.", action="store_true")
    args = parser.parse_args()

    ser = serial.Serial(args.port, 115200, timeout = 2)

    update(ser=ser, infile=args.firmware, debug=args.debug)
    ser.close()