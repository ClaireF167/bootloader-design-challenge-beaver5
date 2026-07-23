# Copyright 2024 The MITRE Corporation. ALL RIGHTS RESERVED
# Approved for public release. Distribution unlimited 23-02181-25.

"""
Bootloader Build Tool

This tool is responsible for building the bootloader from source and copying
the build outputs into the host tools directory for programming.
"""

import os
import pathlib
import secrets
import subprocess
import sys

#Define base paths using the repository structure from the template
REPO_ROOT = pathlib.Path(__file__).parent.parent.absolute()
BOOTLOADER_DIR = os.path.join(REPO_ROOT, "bootloader")

def generate_secrets() -> None:
    """
    Generates 128-bit key for AES-128-GCM.
    Writes the key to 'secret_build_output.txt' in the current working directory,
    and generates 'secrets.h' inside the bootloader directory so the key is
    embedded into the compiled bootloader binary.
    """
    #Generate 128-bit AES key (16 bytes)
    aes_key = secrets.token_bytes(16)

    #Save the AES key to secret_build_output.txt
    with open("secret_build_output.txt", "w") as f:
        f.write(f"AES_KEY={aes_key.hex()}\n")
    print("Generated and saved AES key to secret_build_output.txt")

    #Create secrets.h
    secrets_h_path = os.path.join(BOOTLOADER_DIR, "secrets.h")
    with open(secrets_h_path, "w") as f:
        f.write("// Auto-generated secrets for Team Beaver5\n")
        f.write("#ifndef SECRETS_H\n")
        f.write("#define SECRETS_H\n\n")
        f.write("#include <stdint.h>\n\n")
        
        #Write AES-128 Key
        aes_formatted = ", ".join(f"0x{b:02x}" for b in aes_key)
        f.write(f"static const uint8_t aes_key[16] = {{ {aes_formatted} }};\n\n")
        
        f.write("#endif // SECRETS_H\n")
    print(f"Generated secrets.h header file at: {secrets_h_path}")

def make_bootloader() -> bool:
    #Build the bootloader from source.
    os.chdir(BOOTLOADER_DIR)
    subprocess.call("make clean", shell=True)
    status = subprocess.call("make", shell=True)
    #Return true if make returned 0, otherwise return false.
    #!!!!! Change later - reminder
    return status == 0

if __name__ == "__main__":
    #Generate AES-128-GCM keys first
    generate_secrets()

    #Build the bootloader
    success = make_bootloader()
    
    #Error checking
    if success:
        print("Bootloader built successfully!")
        sys.exit(0)
    else:
        print("Error: Bootloader compilation failed.")
        sys.exit(1)