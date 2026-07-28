#!/usr/bin/env python

# Copyright 2024 The MITRE Corporation. ALL RIGHTS RESERVED
# Approved for public release. Distribution unlimited 23-02181-25.

"""
Firmware Bundle-and-Protect Tool

"""
import argparse
import struct
from Crypto.Cipher import AES 
from Crypto.Random import get_random_bytes 


def load_aes_key():
    #gets AES key from build
    with open("secret_build_output.txt", "r") as fp:
        for line in fp:
            line = line.strip() 
            if line.startswith("AES_KEY="): 
                return bytes.fromhex(line.split("=", 1)[1])
    raise ValueError(f"AES_KEY not found in {'secret_build_output.txt'}")


def protect_firmware(infile, outfile, version, message):
    # reads firmware and then append the message and then pad the data and then encrypt it and then write it to an output file
    
    aes_key = load_aes_key()

    # Load firmware binary from infile
    with open(infile, "rb") as fp:
        firmware = fp.read()

    fw_size = len(firmware)

    # Append null-terminated message to end of firmware
    plaintext = firmware + message.encode() + b"\00" 

    # pad plaintext to a 16-byte thing 
    pad_len = (-len(plaintext)) % 16
    plaintext += b"\x00" * pad_len
    enc_size = len(plaintext)

    #firmware size has to fit within the encrypted
    assert fw_size <= enc_size, f"fw_size ({fw_size}) exceeds enc_size ({enc_size})"
     # Random IV for AES-GCM 
    iv = get_random_bytes(12)

    # 22-byte header: magic(4) + version(2) + fw_size(2) + enc_size(2) + iv(12)
    header = struct.pack(">IHHH", 0x42354657, version, fw_size, enc_size) + iv
    assert len(header) == 22

    # Encrypt firmware+message
    # size/IV can't be tampered with without breaking the tag
    cipher = AES.new(aes_key, AES.MODE_GCM, nonce=iv, mac_len=16)
    cipher.update(header)
    ciphertext, tag = cipher.encrypt_and_digest(plaintext)

    # Final protected blob: header + ciphertext + 16-byte tag
    firmware_blob = header + ciphertext + tag

    with open(outfile, "wb+") as fp:
        fp.write(firmware_blob)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Firmware Update Tool")
    parser.add_argument("--infile", help="Path to the firmware image to protect.", required=True)
    parser.add_argument("--outfile", help="Filename for the output firmware.", required=True)
    parser.add_argument("--version", help="Version number of this firmware.", required=True)
    parser.add_argument("--message", help="Release message for this firmware.", required=True)
    args = parser.parse_args()

    protect_firmware(infile=args.infile, outfile=args.outfile, version=int(args.version), message=args.message)