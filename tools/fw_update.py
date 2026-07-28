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

In our case, the data is from one line of the Intel Hex formated .hex file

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
FRAME_SIZE = 16
HEADER_SIZE = 22
TAG_SIZE = 16
UPDATE_ACK = b"U_READY\n"

def wait_for_handshake(ser):
    """Consume the bootloader's full multi-byte handshake response."""
    buf = b""
    while not buf.endswith(UPDATE_ACK):
        byte = ser.read(1)
        if not byte:
            raise RuntimeError("Timeout waiting for bootloader handshake")
        buf += byte
    return buf

def send_header(ser, header, debug=False):
    """sends the header"""
    assert(len(header) == HEADER_SIZE)
    magic, version, fw_size, enc_size = struct.unpack(">IHHH", header[:10])
    print(f"Version: {version}\nFirmware size: {fw_size} bytes\nCiphertext size: {enc_size} bytes\n")

#clear leftover boot banner text before starting
    ser.reset_input_buffer()
    # Handshake for update
    ser.write(b"U")

    print("Waiting for bootloader to enter update mode...")
    wait_for_handshake(ser)

    # Send header.
    if debug:
        print_hex(header)

    ser.write(header)

    # Wait for an OK from the bootloader.
    resp = ser.read(1)
    if resp != RESP_OK:
        raise RuntimeError("ERROR: Bootloader rejected header, responded with {}".format(repr(resp)))


def send_frame(ser, frame, debug=False):
    """sends a frame"""
    ser.write(frame)  # Write the frame...

    if debug:
        print_hex(frame)

    resp = ser.read(1)  # Wait for an OK from the bootloader

    if resp != RESP_OK:
        raise RuntimeError("ERROR: Bootloader responded with {}".format(repr(resp)))

    if debug:
        print("Resp: {}".format(ord(resp)))

def send_tag(ser, tag, debug=False):
    """sends tag for authentication purposes"""
    assert len(tag) == TAG_SIZE
    if debug:
        print_hex(tag)
    ser.write(tag)
    resp = ser.read(1)
    if resp != RESP_OK:
        raise RuntimeError("ERROR: Bootloader rejected tag (auth failed), responded with {}".format(repr(resp)))


def update(ser, infile, debug):
    """updates"""
    with open(infile, "rb") as fp:
        firmware_blob = fp.read()

    header = firmware_blob[:HEADER_SIZE]
    tag = firmware_blob[-TAG_SIZE:]
    ciphertext = firmware_blob[HEADER_SIZE:-TAG_SIZE]

    if len(ciphertext) % 16 != 0:
        raise ValueError("Ciphertext length is not a multiple of 16 bytes")

    send_header(ser, header, debug=debug)

    for idx, frame_start in enumerate(range(0, len(ciphertext), FRAME_SIZE)):
        data = ciphertext[frame_start : frame_start + FRAME_SIZE]

        # Construct frame; 
        frame = struct.pack('>H', len(data)) + data

        send_frame(ser, frame, debug=debug)
        print(f"Wrote frame {idx} ({len(frame)} bytes)")

    print("Done writing firmware.")

    # Send a zero length payload to tell the bootlader to finish writing it's page.
    ser.write(b'\x00\x00')
    resp = ser.read(1)  # Wait for an OK from the bootloader
    if resp != RESP_OK:
        raise RuntimeError("ERROR: Bootloader responded to zero length frame with {}".format(repr(resp)))
    print(f"Wrote zero length frame (2 bytes)")

    #sned GCM auth tag; bootloader commits only if success
    send_tag(ser, tag, debug=debug)
    print("Tag accepted. Update successful.")
    return 


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Firmware Update Tool")

    parser.add_argument("--port", help="Provide a path to the Tiva device (default=/dev/ttyACM0)", default='/dev/ttyACM0', required=False)
    parser.add_argument("--firmware", help="Path to firmware image to load.", required=False)
    parser.add_argument("--debug", help="Enable debugging messages.", action="store_true")
    args = parser.parse_args()

    ser = serial.Serial(args.port, 115200, timeout = 2)

    update(ser=ser, infile=args.firmware, debug=args.debug)
    ser.close()
