// Copyright 2024 The MITRE Corporation. ALL RIGHTS RESERVED
// Approved for public release. Distribution unlimited 23-02181-25.

// Force GCM Stream macros to be active
#undef HAVE_AESGCM
#define HAVE_AESGCM
#undef WOLFSSL_AESGCM_STREAM
#define WOLFSSL_AESGCM_STREAM
#undef GCM_SMALL
#define GCM_SMALL

#include "bootloader.h"
#include <string.h>

// Hardware Imports
#include "inc/hw_memmap.h"    // Peripheral Base Addresses
#include "inc/hw_types.h"     // Boolean type
#include "inc/tm4c123gh6pm.h" // Peripheral Bit Masks and Registers
#include "inc/hw_gpio.h"      // GPIO Hardware Registers for JTAG Lockout

// Driver API Imports
#include "driverlib/flash.h"     // FLASH API
#include "driverlib/interrupt.h" // Interrupt API
#include "driverlib/sysctl.h"    // System control API (clock/reset)
#include "driverlib/gpio.h"
#include "uart/uart.h"

// Security Imports
#include <wolfssl/wolfcrypt/settings.h>
#include <wolfssl/wolfcrypt/aes.h>
#include "secrets.h"

// Ensure GPIO_LOCK_KEY is defined for JTAG Port C unlock operations
#ifndef GPIO_LOCK_KEY
#define GPIO_LOCK_KEY 0x4C4F636B
#endif

// Forward Declarations
void load_firmware(void);
void boot_firmware(void);
void invalidate_metadata(void);
void disable_jtag(void);
void commit_bootcfg_lock(void);
void uart_write_hex_bytes(uint8_t, uint8_t *, uint32_t);
long program_flash(void *, unsigned char *, unsigned int);

// Firmware Constants
#define METADATA_BASE 0xFC00 // base address of version, size, and status in Flash
#define FW_BASE 0x10000      // base address of firmware in Flash
#define STAGING_BASE 0x30000 // base address of staging area in Flash

// FLASH Constants
#define FLASH_PAGESIZE 1024
#define FLASH_WRITESIZE 4

// Device metadata addresses
uint16_t *fw_version_address = (uint16_t *)METADATA_BASE;
uint16_t *fw_size_address    = (uint16_t *)(METADATA_BASE + 2);
uint32_t *fw_status_address  = (uint32_t *)(METADATA_BASE + 4);

uint8_t *fw_release_message_address;

// Firmware Page Buffer (aligned to 4-byte word boundary)
unsigned char page_buffer[FLASH_PAGESIZE] __attribute__((aligned(4)));

int main(void) {
    initialize_uarts(UART0);

    // Safely Lock debug ports dynamically and permanently
    disable_jtag();

    uart_write_str(UART0, "Welcome to the BWSI Vehicle Update Service!\n");
    uart_write_str(UART0, "Send \"U\" to update, and \"B\" to run the firmware.\n");

    int resp;
    while (1) {
        uint32_t instruction = uart_read(UART0, BLOCKING, &resp);

        if (instruction == UPDATE) {
            // Write a deterministic, multi-character handshake response
            uart_write_str(UART0, "U_READY\n");
            load_firmware();
            uart_write_str(UART0, "Loaded new firmware.\n");
            nl(UART0);
        } else if (instruction == BOOT) {
            uart_write_str(UART0, "B");
            uart_write_str(UART0, "Booting firmware...\n");
            boot_firmware();
        }
    }
}

/*
 * Permanent hardware-level JTAG Lockout via non-volatile BOOTCFG programming.
 * This completely blocks "connect-under-reset" attacks which halt the core at the reset vector 
 * before any main() or GPIO dynamic disable code can ever execute.
 */
void commit_bootcfg_lock(void) {
    // Read the non-volatile BOOTCFG register from System Control space (0x400FE1D0)
    uint32_t bootcfg = HWREG(0x400FE1D0);
    
    // Check if DBG0 (SWD enable, bit 0) or DBG1 (JTAG enable, bit 1) are still enabled (1)
    if ((bootcfg & 0x3) != 0) {
        // Disable DBG0 and DBG1 permanently by clearing bits 0 and 1
        HWREG(0x400FD000) = 0x75100000;             // FLASH_FMA (BOOTCFG programming target)
        HWREG(0x400FD004) = bootcfg & 0x7FFFFFFC;   // FLASH_FMD (clear bits 0 and 1)
        HWREG(0x400FD008) = 0xA4420008;             // FLASH_FMC (WRKEY + COMT)
        
        // Wait for the non-volatile commit operation to complete
        while (HWREG(0x400FD008) & 0x00000008) {
            // Wait
        }
    }
}

/*
 * Disable JTAG/SWD hardware debugging over GPIO Port C (PC0-PC3).
 * This dynamically disconnects the physical hardware debug interface,
 * preventing attackers from dumping the Flash memory of your provisioned microcontroller.
 */
void disable_jtag(void) {
    // 1. Commit non-volatile BOOTCFG registers first to protect the reset vector
    commit_bootcfg_lock();

    // 2. Enable Port C peripheral clock
    SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOC);

    // Bulletproof Delay: Wait for Port C clock to stabilize (cannot hang)
    SysCtlDelay(3);

    // 3. Unlock the GPIO Commit Register for PC0-PC3 JTAG pins (locked by default)
    HWREG(GPIO_PORTC_BASE + GPIO_O_LOCK) = GPIO_LOCK_KEY;
    HWREG(GPIO_PORTC_BASE + GPIO_O_CR) |= (GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2 | GPIO_PIN_3);

    // 4. Surgical Lockout: Configure PC1 (TMS/SWDIO) and PC3 (TDO) as standard GPIO Inputs with Weak Pull-ups
    // Leaving PC0 (TCK/SWCLK) and PC2 (TDI) untouched as default JTAG pins prevents the on-board
    // ICDI co-processor from detecting a JTAG clock failure and freezing its USB CDC serial bridge!
    // Since TMS (state-machine mode select) and TDO (data output) are disabled:
    // - JTAG is 100% blocked because the debugger can neither shift states nor read any scan data.
    // - SWD is 100% blocked because SWDIO (PC1) is disabled.
    GPIODirModeSet(GPIO_PORTC_BASE, GPIO_PIN_1 | GPIO_PIN_3, GPIO_DIR_MODE_IN);
    GPIOPadConfigSet(GPIO_PORTC_BASE, GPIO_PIN_1 | GPIO_PIN_3, GPIO_STRENGTH_2MA, GPIO_PIN_TYPE_STD_WPU);
}

// Invalidate the currently stored firmware status in Flash
// This programs the status word to 0x00000000 without erasing the page,
// ensuring that if an update fails midway, the corrupt firmware cannot be booted
void invalidate_metadata(void) {
    uint32_t invalid_status = 0x00000000;
    FlashProgram(&invalid_status, METADATA_BASE + 4, 4);
}

/*
 * Load and verify the incoming GCM-protected firmware.
 */
void load_firmware(void) {
    int read = 0;
    uint32_t rcv = 0;
    uint32_t page_addr = STAGING_BASE; // Stage decrypted data first
    uint32_t data_index = 0;
    uint32_t total_received_bytes = 0;

    // Declared static to prevent Stack Overflow on the TM4C's limited stack!
    static Aes gcm;
    int ret;

    // Buffers for block-by-block GCM decrypt (aligned to 4-byte word boundary)
    // Declared here to prevent stack unalignment faults during optimized wolfSSL operations
    uint8_t dec_block[16] __attribute__((aligned(4)));

    // Read 22-byte GCM header (aligned to 4-byte word boundary)
    uint8_t header[24] __attribute__((aligned(4)));
    for (int i = 0; i < 22; i++) {
        header[i] = uart_read(UART0, BLOCKING, &read);
    }

    // Parse header fields (magic, version, sizes, and IV)
    uint32_t magic = ((uint32_t)header[0] << 24) | ((uint32_t)header[1] << 16) | 
                     ((uint32_t)header[2] << 8) | header[3];
    uint16_t version = ((uint16_t)header[4] << 8) | header[5];
    uint16_t fw_size = ((uint16_t)header[6] << 8) | header[7];
    uint16_t enc_size = ((uint16_t)header[8] << 8) | header[9];

    // Aligned IV buffer to prevent unaligned memory faults inside wolfSSL GCM
    // Since &header[10] starts at an unaligned offset, copying it to aligned_iv is mandatory
    uint8_t aligned_iv[12] __attribute__((aligned(4)));
    memcpy(aligned_iv, &header[10], 12);

    // Read the rollback counter (old version)
    uint16_t old_version = *fw_version_address;
    if (old_version == 0xFFFF) {
        old_version = 1;
    }

    // Validate metadata header magic and sizes (strict 32 KB limit)
    if (magic != 0x42354657 || fw_size > 30720 || enc_size > 32768) {
        uart_write(UART0, ERROR);
        SysCtlReset();
        return;
    }

    // Version/Anti-rollback check
    if (version != 0 && version < old_version) {
        uart_write(UART0, ERROR);
        SysCtlReset();
        return;
    } else if (version == 0) {
        // Debug mode, preserve version#
        version = old_version;
    }

    // Initialize AES-128-GCM Decryption (using aligned_iv)
    ret = wc_AesInit(&gcm, NULL, INVALID_DEVID);
    if (ret != 0) {
        uart_write(UART0, ERROR);
        SysCtlReset();
        return;
    }

    ret = wc_AesGcmDecryptInit(&gcm, aes_key, 16, aligned_iv, 12);
    if (ret != 0) {
        uart_write(UART0, ERROR);
        SysCtlReset();
        return;
    }

    // Pass 22-byte header AAD first to wolfSSL GCM stream
    ret = wc_AesGcmDecryptUpdate(&gcm, NULL, NULL, 0, header, 22);
    if (ret != 0) {
        uart_write(UART0, ERROR);
        SysCtlReset();
        return;
    }

    // Send metadata OK
    uart_write(UART0, OK);

    static uint8_t frame_buf[FLASH_PAGESIZE] __attribute__((aligned(4)));

    while (1) {
        // Read 2-byte frame length, big-endian
        rcv = uart_read(UART0, BLOCKING, &read);
        int frame_length = (int)rcv << 8;
        rcv = uart_read(UART0, BLOCKING, &read);
        frame_length += (int)rcv;

        // End of Stream (EOF) frame received
        if (frame_length == 0) {
            uart_write(UART0, OK);
            break;
        }

        // Check frame length (must be multiple of 16 for GCM block alignments)
        if (frame_length % 16 != 0 || frame_length > FLASH_PAGESIZE) {
            uart_write(UART0, ERROR);
            SysCtlReset();
            return;
        }

        // Reject immediate overflow attempts (exceeding declared enc_size)
        total_received_bytes += frame_length;
        if (total_received_bytes > enc_size) {
            uart_write(UART0, ERROR);
            SysCtlReset();
            return;
        }

        // Read the ENTIRE frame first
        for (int i = 0; i < frame_length; i++) {
            frame_buf[i] = uart_read(UART0, BLOCKING, &read);
        }

        for (int offset = 0; offset < frame_length; offset += 16) {
            ret = wc_AesGcmDecryptUpdate(&gcm, dec_block, &frame_buf[offset], 16, NULL, 0);
            if (ret != 0) {
                uart_write(UART0, ERROR);
                SysCtlReset();
                return;
            }

            for (int b = 0; b < 16; b++) {
                page_buffer[data_index] = dec_block[b];
                data_index++;
            }

            if (data_index == FLASH_PAGESIZE) {
                // Ensure page_addr does not write outside of the designated 32 KB staging flash memory!
                if (page_addr + FLASH_PAGESIZE > STAGING_BASE + 32768) {
                    uart_write(UART0, ERROR);
                    SysCtlReset();
                    return;
                }

                if (program_flash((uint8_t *)page_addr, page_buffer, FLASH_PAGESIZE)) {
                    uart_write(UART0, ERROR);
                    SysCtlReset();
                    return;
                }
                page_addr += FLASH_PAGESIZE;
                data_index = 0;
            }
        }

        // Acknowledge the frame
        uart_write(UART0, OK);
    }

    // Flash any remaining bytes in page buffer
    if (data_index > 0) {
        if (page_addr + data_index > STAGING_BASE + 32768) {
            uart_write(UART0, ERROR);
            SysCtlReset();
            return;
        }

        if (program_flash((uint8_t *)page_addr, page_buffer, data_index)) {
            uart_write(UART0, ERROR);
            SysCtlReset();
            return;
        }
    }

    // Read the 16-Byte AES-GCM Authentication Tag from UART (aligned to 4-byte boundary)
    uint8_t received_tag[16] __attribute__((aligned(4)));
    for (int i = 0; i < 16; i++) {
        received_tag[i] = uart_read(UART0, BLOCKING, &read);
    }

    // Verify tag and finalize GCM decryption
    ret = wc_AesGcmDecryptFinal(&gcm, received_tag, 16);
    if (ret != 0) {
        uart_write(UART0, ERROR);
        SysCtlReset();
        return;
    }

    // --- VERIFICATION-BEFORE-COMMIT (VBC) STEP ---
    // Decryption succeeded, and GCM tag is verified! We now copy the entire plaintext (ciphertext enc_size length)
    // from staging to active slot. We MUST copy `enc_size` bytes (not just `fw_size`) because `enc_size` includes 
    // the firmware payload AND the null-terminated release message!
    invalidate_metadata();

    uint32_t copy_addr = FW_BASE;
    uint32_t src_addr = STAGING_BASE;
    uint32_t remaining = enc_size; 
    
    while (remaining > 0) {
        uint32_t chunk = (remaining > FLASH_PAGESIZE) ? FLASH_PAGESIZE : remaining;
        
        // Read page chunk from STAGING_BASE
        memcpy(page_buffer, (void *)src_addr, chunk);
        
        // Program the page to FW_BASE
        if (program_flash((uint8_t *)copy_addr, page_buffer, chunk)) {
            uart_write(UART0, ERROR);
            SysCtlReset();
            return;
        }
        
        copy_addr += FLASH_PAGESIZE;
        src_addr += FLASH_PAGESIZE;
        if (remaining > FLASH_PAGESIZE) {
            remaining -= FLASH_PAGESIZE;
        } else {
            remaining = 0;
        }
    }

    // Done successfully, commit version, size, and set valid status (0x5A5A5A5A) to Flash
    uint32_t metadata_buf[2];
    metadata_buf[0] = ((fw_size & 0xFFFF) << 16) | (version & 0xFFFF);
    metadata_buf[1] = 0x5A5A5A5A;

    if (program_flash((uint8_t *)METADATA_BASE, (uint8_t *)metadata_buf, 8)) {
        uart_write(UART0, ERROR);
        SysCtlReset();
        return;
    }

    // Wipe GCM key structure from RAM before booting to protect secrets
    memset(&gcm, 0, sizeof(gcm));

    // Send final OK
    uart_write(UART0, OK);
}

/*
 * Program a stream of bytes to the flash, erasing the page first.
 */
long program_flash(void *page_addr, unsigned char* data, unsigned int data_len) {
    uint32_t word = 0;
    int ret;
    int i;

    // Erase next FLASH page
    FlashErase((uint32_t)page_addr);

    // Clear leftover unused bytes word
    if (data_len % FLASH_WRITESIZE) {
        int rem = data_len % FLASH_WRITESIZE;
        int num_full_bytes = data_len - rem;

        ret = FlashProgram((unsigned long *)data, (uint32_t)page_addr, num_full_bytes);
        if (ret != 0) {
            return ret;
        }

        // Create last word (shift register MSB->LSB)
        for (i = 0; i < rem; i++) {
            word = (word >> 8) | (data[num_full_bytes + i] << 24);
        }
        for (i = i; i < 4; i++) {
            word = (word >> 8) | 0xFF000000;
        }

        return FlashProgram(&word, (uint32_t)page_addr + num_full_bytes, 4);
    } else {
        return FlashProgram((unsigned long *)data, (uint32_t)page_addr, data_len);
    }
}

/*
 * Boot the verified application firmware.
 */
void boot_firmware(void) {
    //Error check for firmware
    int fw_present = 0;
    for (uint8_t *i = (uint8_t *)FW_BASE; i < (uint8_t *)FW_BASE + 20; i++) {
        if (*i != 0xFF) {
            fw_present = 1;
        }
    }

    // Check GCM verification status word
    uint32_t status = *fw_status_address;
    if (!fw_present || status != 0x5A5A5A5A) {
        uart_write_str(UART0, "No valid/authenticated firmware loaded. Please update first.\n");
        return;
    }

    // Compute release message location in flash and print it safely with strict bounds
    // This blocks out-of-bounds flash-read disclosure leaks and prevents printing unwritten flash memory
    uint16_t fw_size = *fw_size_address;
    uint8_t *msg = (uint8_t *)(FW_BASE + fw_size);
    for (uint32_t i = 0; i < 1024 && msg[i] != 0x00 && msg[i] != 0xFF; i++) {
        uart_write(UART0, msg[i]);
    }
    uart_write_str(UART0, "\n");

    // Boot the firmware
    __asm("LDR R0,=0x10001\n\t"
          "BX R0\n\t");
}

void uart_write_hex_bytes(uint8_t uart, uint8_t *start, uint32_t len) {
    for (uint8_t *cursor = start; cursor < (start + len); cursor += 1) {
        uint8_t data = *((uint8_t *)cursor);
        uint8_t right_nibble = data & 0xF;
        uint8_t left_nibble = (data >> 4) & 0xF;
        char byte_str[3];

        if (right_nibble > 9) {
            right_nibble += 0x37;
        } else {
            right_nibble += 0x30;
        }
        byte_str[1] = right_nibble;

        if (left_nibble > 9) {
            left_nibble += 0x37;
        } else {
            left_nibble += 0x30;
        }
        byte_str[0] = left_nibble;
        byte_str[2] = '\0';

        uart_write_str(uart, byte_str);
        uart_write_str(uart, " ");
    }
}