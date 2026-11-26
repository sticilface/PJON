/* PJON SoftwareBitBang bootloader - shared definitions and application hook
   ___________________________________________________________________________

   This header is shared by:
   - the bootloader itself (bootloader/SoftwareBitBang/ATmega328P, also built
     for the ATmega2560)
   - the application running on the target
   - the uploader / server (the device that sends the firmware over PJON)

   It is plain C so the bootloader can include it without the PJON library.

   Over-the-air protocol (PJON local mode, port PJON_BOOT_PORT). Every packet
   sent to the bootloader must use CRC32: PJON uses it automatically only
   above 15 bytes, so senders must force it (bus.set_crc_32(true)) at least
   for the short commands.

   Application (normal PJON sketch, PJON_INCLUDE_PORT must be defined):
     'B' serial[4]               -> application restarts into the bootloader.
                                    The serial must match the device's serial
                                    (pjon_boot_serial()), and the packet's
                                    rx_id must not be the broadcast id
                                    (PJON_BROADCAST), otherwise 'B' is
                                    ignored. This prevents accidents:
                                    broadcast 'B', misaddressed 'B', mixed-up
                                    ids.
     'S'                         -> query serial (unicast only): the
                                    application replies 's' serial[4] to the
                                    sender. Senders must know the target's
                                    serial to send 'B'; a running application
                                    is queried with 'S', the bootloader's 'b'
                                    announcement carries it.

   Bootloader:
     'P'                         -> ping: acknowledged only if the last page
                                    was written and verified (or no page was
                                    written yet)
     'W' addrH addrL data[CHUNK] -> one chunk of a flash page. addr is the
                                    byte address of the chunk, aligned to
                                    PJON_BOOT_CHUNK_SIZE. Chunks of a page
                                    must be sent in order; a chunk can be
                                    repeated (lost acknowledgement). When the
                                    last chunk of a page is received it is
                                    acknowledged, then the page is erased,
                                    written and verified (~9ms, the bootloader
                                    does not listen meanwhile). A missing or
                                    out of order chunk makes the page fail.
     'X' addrE addrH addrL data[CHUNK]
                                 -> the same as 'W' with a 24 bits address,
                                    for MCUs with more than 64kB of flash
                                    (ATmega2560). Bootloaders for those MCUs
                                    accept both 'W' (below 64kB) and 'X';
                                    the ATmega328P bootloader only 'W'.
     'G'                         -> start the application: acknowledged only
                                    if the last page is correct
     'I' serial[4] id            -> assign a device id: accepted (and
                                    acknowledged) only if serial is the
                                    device's serial. The id is saved in EEPROM.
                                    Unprovisioned devices answer to id 255
                                    (PJON_NOT_ASSIGNED), the serial selects one
                                    of them.

   Bootloader -> master (PJON_BOOT_MASTER_ID, acknowledgement requested):
     'b' reason serial[4] version chunk_size
                                 -> announcement, sent from the device's id
                                    (255 if unprovisioned) while the
                                    bootloader waits without timeout: no
                                    application in flash, or the application
                                    did not confirm its start (boot guard);
                                    also when entered on request ('B'), so
                                    the sender can tell the bootloader from
                                    the application (whose PJON acknowledges
                                    bootloader commands too).
                                    Repeated every 5s, doubling up to 60s,
                                    with random jitter; postponed by any
                                    valid command.

   The flash page size depends on the target: 128 bytes (ATmega328P) or 256
   bytes (ATmega2560). The uploader must use the target's (the bootloader
   does not report it): tools/pjon_boot_upload.py --mcu atmega328p |
   atmega2560, PJON_BOOT_PAGE_SIZE in an uploader sketch.

   Writing a page: send its chunks, then a ping. The ping is not answered
   while the page is being written (PJON retries), and is answered only if
   the page is in flash and verified, otherwise the page must be resent.
   This keeps every acknowledgement fast, so senders can use the default
   SWBB_RESPONSE_OFFSET and PJON_PACKET_MAX_LENGTH (chunk size 32).

   Fresh install: the bootloader generates a random serial on its first
   start and saves it in EEPROM, announces itself from id 255, the master
   assigns an id with 'I' and flashes the application on that id.

   How the application enters the bootloader:
   The application writes a 3 bytes "mailbox" (magic + its own device id) at
   the top of SRAM and triggers a watchdog reset. SRAM survives a watchdog
   reset, so the bootloader finds the mailbox, clears it, and stays active
   using the same device id the application was using. If no command is
   received for TIMEOUT_MS (set when building the bootloader) the
   application is started again.

   Boot guard: after an update ('G' after pages were written) the
   bootloader marks the new application as "pending" in EEPROM and starts
   it with the watchdog enabled (BOOT_GUARD_S seconds, set when building
   the bootloader). The application must call pjon_boot_app_ok() within
   that time: it disables the watchdog and clears the mark (one EEPROM
   write per update). Otherwise the watchdog resets the device and the
   bootloader stays active and announces the failure, so the master can
   flash a working application. Once confirmed, the application starts
   normally, without watchdog. The mark is kept in EEPROM because SRAM is
   overwritten by the application's stack.
   ___________________________________________________________________________

   Licensed under the Apache License, Version 2.0 (the "License");
   you may not use this file except in compliance with the License.
   You may obtain a copy of the License at

       http://www.apache.org/licenses/LICENSE-2.0

   Unless required by applicable law or agreed to in writing, software
   distributed under the License is distributed on an "AS IS" BASIS,
   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
   See the License for the specific language governing permissions and
   limitations under the License. */

#pragma once

#include <stdint.h>

/* PJON port used by the bootloader protocol (0xB007) */
#ifndef PJON_BOOT_PORT
  #define PJON_BOOT_PORT         45063
#endif

/* PJON broadcast id (defined here for plain C compatibility) */
#ifndef PJON_BROADCAST
  #define PJON_BROADCAST         0
#endif

/* Device the bootloader announces itself to */
#ifndef PJON_BOOT_MASTER_ID
  #define PJON_BOOT_MASTER_ID    254
#endif

/* Id of a device that has not been provisioned yet */
#define PJON_BOOT_UNASSIGNED     255

/* Commands (first payload byte) */
#define PJON_BOOT_CMD_ENTER      'B'
#define PJON_BOOT_CMD_PING       'P'
#define PJON_BOOT_CMD_WRITE      'W'
#define PJON_BOOT_CMD_WRITE_FAR  'X'
#define PJON_BOOT_CMD_GO         'G'
#define PJON_BOOT_CMD_ASSIGN     'I'
#define PJON_BOOT_CMD_ANNOUNCE   'b'
#define PJON_BOOT_CMD_QUERY_SERIAL 'S'  // application command: query serial
#define PJON_BOOT_CMD_SERIAL_REPLY 's'  // 's' serial[4]
/* Suggested command for applications: show which device this is (e.g. blink
   a LED). Not handled by the bootloader. */
#define PJON_BOOT_CMD_IDENTIFY   'Y'

/* Announcement reasons */
#define PJON_BOOT_REASON_NO_APP      1  // no application in flash
#define PJON_BOOT_REASON_BOOT_FAILED 2  // application did not confirm
#define PJON_BOOT_REASON_REQUESTED   3  // entered on request ('B'), sent so
                                        // the sender knows the bootloader
                                        // (not the application) answers

/* Announcement payload: 'b' reason serial[4] version chunk_size */
#define PJON_BOOT_ANNOUNCE_LENGTH  8
#define PJON_BOOT_VERSION          2

/* Assign payload: 'I' serial[4] id */
#define PJON_BOOT_ASSIGN_LENGTH    6
/* Enter bootloader payload: 'B' serial[4] */
#define PJON_BOOT_ENTER_LENGTH     5
/* Query serial: 'S' */
#define PJON_BOOT_QUERY_SERIAL_LENGTH 1
/* Serial reply: 's' serial[4] */
#define PJON_BOOT_SERIAL_REPLY_LENGTH 5

/* EEPROM layout: boot guard flag (1 byte), device id (1 byte), serial
   (4 bytes). The default is the end of the 1kB EEPROM (1018-1023), the
   application must not use these bytes for other purposes. Bootloader and
   application must use the same address. 0xFF (erased) means not set. */
#ifndef PJON_BOOT_EEPROM_ID_ADDR
  #define PJON_BOOT_EEPROM_ID_ADDR     1019
#endif
#define PJON_BOOT_EEPROM_FLAG_ADDR     (PJON_BOOT_EEPROM_ID_ADDR - 1)
#define PJON_BOOT_EEPROM_SERIAL_ADDR   (PJON_BOOT_EEPROM_ID_ADDR + 1)
#define PJON_BOOT_FLAG_PENDING         0x5A  // new app not confirmed yet

/* Flash page size of the target in bytes: 128 on the ATmega328P, 256 on the
   ATmega2560. Defaults to the page size of the MCU the file is compiled for
   (avr/io.h included before this file, as the bootloader does), else 128.
   An uploader flashing a different MCU must define it. */
#ifndef PJON_BOOT_PAGE_SIZE
  #if defined(SPM_PAGESIZE)
    #define PJON_BOOT_PAGE_SIZE  SPM_PAGESIZE
  #else
    #define PJON_BOOT_PAGE_SIZE  128
  #endif
#endif

/* Bytes of flash carried by each write command: 16, 32, 64 or 128.
   Bootloader, uploader and pjon_boot_upload.py must use the same value.
   With 32 a write packet is at most 48 bytes long, 49 with 'X' (sender
   info, packet id, port and CRC32 included) so it fits the default
   PJON_PACKET_MAX_LENGTH (50). */
#ifndef PJON_BOOT_CHUNK_SIZE
  #define PJON_BOOT_CHUNK_SIZE   32
#endif

#if (PJON_BOOT_CHUNK_SIZE != 16) && (PJON_BOOT_CHUNK_SIZE != 32) && \
    (PJON_BOOT_CHUNK_SIZE != 64) && (PJON_BOOT_CHUNK_SIZE != 128)
  #error "PJON_BOOT_CHUNK_SIZE must be 16, 32, 64 or 128"
#endif

#define PJON_BOOT_CHUNKS_PER_PAGE (PJON_BOOT_PAGE_SIZE / PJON_BOOT_CHUNK_SIZE)

/* Length of a write command payload: command + 16 bits address + chunk */
#define PJON_BOOT_WRITE_LENGTH   (3 + PJON_BOOT_CHUNK_SIZE)
/* Length of a far write command payload: command + 24 bits address + chunk */
#define PJON_BOOT_WRITE_FAR_LENGTH (4 + PJON_BOOT_CHUNK_SIZE)

/* Worst case PJON overhead of a packet sent to the bootloader: id, header,
   length, CRC8, sender id, packet id (2), port (2), CRC32 (4) */
#define PJON_BOOT_MAX_OVERHEAD   13

/* Mailbox (3 bytes at the top of SRAM, survives a watchdog reset), written
   by pjon_boot_enter() right before the reset */
#define PJON_BOOT_MAGIC_0        0xB0
#define PJON_BOOT_MAGIC_ENTER    0x07  // [2] = device id
#define PJON_BOOT_MAILBOX_SIZE   3

#if defined(__AVR__)
  #include <avr/io.h>
  #include <avr/interrupt.h>
  #include <avr/wdt.h>
  #include <avr/eeprom.h>

  /* The mailbox lives in the last bytes of SRAM */
  #define PJON_BOOT_MAILBOX \
    ((volatile uint8_t *)(RAMEND - (PJON_BOOT_MAILBOX_SIZE - 1)))

  /* Call from the application once it works (e.g. at the end of setup(),
     or after its first successful exchange on the bus) to confirm its start
     after an update: disables the boot guard watchdog and clears the
     pending mark. Call it on every start, it writes the EEPROM only after
     an update. The application may enable the watchdog again for its own
     use afterwards. */
  static inline void pjon_boot_app_ok(void) {
    uint8_t *flag = (uint8_t *)PJON_BOOT_EEPROM_FLAG_ADDR;
    if(eeprom_read_byte(flag) == PJON_BOOT_FLAG_PENDING) {
      wdt_disable();
      eeprom_write_byte(flag, 0xFF);
    }
  };

  /* Device id saved in EEPROM by the bootloader ('I' command), or fallback
     if the device has not been provisioned. */
  static inline uint8_t pjon_boot_saved_id(uint8_t fallback) {
    uint8_t id = eeprom_read_byte((const uint8_t *)PJON_BOOT_EEPROM_ID_ADDR);
    return (id && (id < PJON_BOOT_UNASSIGNED - 1)) ? id : fallback;
  };

  /* Reads the device serial (4 bytes) generated by the bootloader */
  static inline void pjon_boot_serial(uint8_t serial[4]) {
    eeprom_read_block(
      serial, (const void *)PJON_BOOT_EEPROM_SERIAL_ADDR, 4
    );
  };

  /* Call from the application to restart into the bootloader.
     device_id is the id the bootloader will answer to (normally the id of
     the application). This function never returns. */
  static inline void pjon_boot_enter(uint8_t device_id)
    __attribute__((noreturn));

  static inline void pjon_boot_enter(uint8_t device_id) {
    cli();
    /* The top of SRAM is the bottom of the stack. Nothing is returned to
       from here on, so overwriting it is harmless. */
    PJON_BOOT_MAILBOX[0] = PJON_BOOT_MAGIC_0;
    PJON_BOOT_MAILBOX[1] = PJON_BOOT_MAGIC_ENTER;
    PJON_BOOT_MAILBOX[2] = device_id;
    wdt_enable(WDTO_15MS);
    for(;;);
  };

  /* Checks whether a packet is an 'S' (query serial) request. The
     application answers with 's' serial[4] to the sender. */
  static inline uint8_t pjon_boot_is_query_serial(
    const uint8_t *payload,
    uint16_t length,
    uint16_t port,
    uint8_t rx_id
  ) {
    return (port == PJON_BOOT_PORT) &&
      (length == PJON_BOOT_QUERY_SERIAL_LENGTH) &&
      (payload[0] == PJON_BOOT_CMD_QUERY_SERIAL) &&
      (rx_id != PJON_BROADCAST);
  };

  /* Convenience check to be used in the application's receiver function:

     void receiver_function(
       uint8_t *payload, uint16_t length, const PJON_Packet_Info &info
     ) {
       if(pjon_boot_is_query_serial(payload, length, info.port, info.rx.id)) {
         uint8_t reply[PJON_BOOT_SERIAL_REPLY_LENGTH];
         reply[0] = PJON_BOOT_CMD_SERIAL_REPLY;
         pjon_boot_serial(&reply[1]);
         bus.reply(reply, sizeof(reply));
         return;
       }
       if(pjon_boot_is_request(payload, length, info.port, info.rx.id))
         pjon_boot_enter(bus.device_id());
       ...
     }

     The application must be compiled with PJON_INCLUDE_PORT defined,
     otherwise PJON drops packets that contain a port. */
  static inline uint8_t pjon_boot_is_request(
    const uint8_t *payload,
    uint16_t length,
    uint16_t port,
    uint8_t rx_id
  ) {
    if((port != PJON_BOOT_PORT) ||
       (length != PJON_BOOT_ENTER_LENGTH) ||
       (payload[0] != PJON_BOOT_CMD_ENTER) ||
       (rx_id == PJON_BROADCAST))
      return 0;
    uint8_t serial[4];
    pjon_boot_serial(serial);
    return (payload[1] == serial[0]) && (payload[2] == serial[1]) &&
           (payload[3] == serial[2]) && (payload[4] == serial[3]);
  };
#endif
