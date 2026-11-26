/* PJON SoftwareBitBang bootloader - Standalone uploader

   Flashes devices running the PJON SoftwareBitBang bootloader
   (bootloader/SoftwareBitBang/ATmega328P) with an image stored in this
   board's own flash. No PC is needed: an ATmega328P can update another
   ATmega328P.

   The image is image.h, made from any application's .hex by hex2image.py:
     python3 hex2image.py AppWithBootloaderHook.ino.hex
   The application must include the bootloader hook (see the
   AppWithBootloaderHook example), otherwise it cannot be updated again over
   the bus, and it must call pjon_boot_app_ok() or the boot guard rejects it.

   Flash budget on an ATmega328P host: this sketch is about 7kB, so an image
   of up to about 24kB fits (32kB minus this sketch and the host's own
   bootloader). Targets with the bundled 3kB PJON bootloader take at most
   29696 bytes of application. A larger image needs a bigger host (ATmega2560) or external
   storage (I2C EEPROM, SD card): replace image_byte() below.

   What it does:
   - A device waiting in its bootloader announces itself ('b'), every 5s
     and then less often. The uploader flashes it:
     - from id 255 (never provisioned): assigns it NEW_DEVICE_ID first ('I',
       selected by its serial), then flashes it on that id
     - from its own id (no application, or the new one failed to confirm
       its start): flashes it on that id
   - Serial monitor (115200 baud), one command per line:
       u<id>   update a running device: queries its serial with 'S', then
               'B' serial[4] restarts its application into the bootloader
               on the same id, then the image is written
       y<id>   identify: the device blinks (if its application handles 'Y')
       a0/a1   automatic update of announcing devices off / on (default on)

   How an image is written, page by page (PJON_BOOT_PAGE_SIZE bytes):
     'W' addrH addrL data[PJON_BOOT_CHUNK_SIZE]   for every chunk of the page
     'P'                                          acknowledged once the page
                                                  is written and verified
   then 'G' starts the application. A page whose ping fails is resent.

   Target bootloader: bootloader/pjon_swbb_bootloader_328p_m3_pin12.hex (bus
   on pin 12, SoftwareBitBang mode 3), burned with bootloader/burn.sh and an
   ISP programmer. Uploader, bootloader and application must use the same
   SWBB_MODE; this example, AppWithBootloaderHook and the bundled
   bootloader use 3. To rebuild the bootloader for another pin or mode:
   bootloader/SoftwareBitBang/ATmega328P in the PJON repository,
   make MODE=<mode> PJON_PIN=<pin>.

   Test: burn the bootloader on a target, make image.h from
   AppWithBootloaderHook (mode 3) with hex2image.py, upload this sketch to a
   second Arduino, wire the buses and open the serial monitor. The fresh
   target announces from 255, gets id 44 and is flashed; it then blinks.
   "u44" updates it again.

   Wiring: pin 12 of this board to the bus pin of the target(s), GND to GND,
   pull-down resistor on the bus (see the SoftwareBitBang README). */

#include <utils/bootloader/PJON_Bootloader.h>

#ifndef SWBB_MODE
  #define SWBB_MODE 3       // Must match the bootloader and the application
#endif
#define PJON_MAX_PACKETS 1  // Only blocking sends
#define PJON_INCLUDE_PORT   // The bootloader protocol uses PJON_BOOT_PORT

#include <PJONSoftwareBitBang.h>
#include "image.h"

#ifndef BUS_PIN
  #define BUS_PIN 12
#endif
// Id given to a device announcing from 255 (never provisioned)
#ifndef NEW_DEVICE_ID
  #define NEW_DEVICE_ID 44
#endif
// Largest application the bundled 3kB bootloader accepts (0x0000-0x73FF)
#ifndef TARGET_APP_MAX
  #define TARGET_APP_MAX 29696UL
#endif
#define PAGE_ATTEMPTS 3   // writes of one page before giving up
#define PING_ATTEMPTS 10  // pings while the bootloader starts / writes a page

#if IMAGE_SIZE > TARGET_APP_MAX
  #error "image.h is larger than the target's application section"
#endif
#if IMAGE_SIZE > 0xFFFFUL
  #error "Images above 64kB need the far write command 'w' (ATmega2560 targets)"
#endif

PJONSoftwareBitBang bus(PJON_BOOT_MASTER_ID);

// Announcement seen by the receiver, handled in loop()
volatile bool announced = false;
uint8_t announce_id = 0, announce_reason = 0, announce_serial[4];
bool auto_update = true;
// Serial reply seen by the receiver
volatile bool serial_received = false;
uint8_t queried_serial[4];

uint8_t image_byte(uint16_t address) {
  return (address < IMAGE_SIZE) ? pgm_read_byte(image + address) : 0xFF;
};

bool send_command(uint8_t id, const uint8_t *payload, uint8_t length) {
  return bus.send_packet_blocking(
    id, payload, length, PJON_NO_HEADER, 0, PJON_BOOT_PORT
  ) == PJON_ACK;
};

bool send_byte(uint8_t id, uint8_t command) {
  return send_command(id, &command, 1);
};

/* Queries the serial from a running application with 'S', waits for the
   reply 's' serial[4]. Returns true if the serial was read. */
bool query_serial(uint8_t id, uint8_t serial[4]) {
  serial_received = false;
  if(!send_byte(id, PJON_BOOT_CMD_QUERY_SERIAL)) return false;
  uint32_t start = millis();
  while((millis() - start) < 1000) {
    bus.receive();
    if(serial_received) {
      memcpy(serial, queried_serial, 4);
      return true;
    }
  }
  return false;  // Timeout or no valid reply
};

/* Acknowledged when the bootloader answers and the last page is in flash */
bool ping(uint8_t id) {
  for(uint8_t i = 0; i < PING_ATTEMPTS; i++)
    if(send_byte(id, PJON_BOOT_CMD_PING)) return true;
  return false;
};

bool write_page(uint8_t id, uint16_t page) {
  uint8_t command[PJON_BOOT_WRITE_LENGTH];
  for(uint8_t attempt = 0; attempt < PAGE_ATTEMPTS; attempt++) {
    bool sent = true;
    for(uint16_t a = page; sent && (a < page + PJON_BOOT_PAGE_SIZE);
        a += PJON_BOOT_CHUNK_SIZE) {
      command[0] = PJON_BOOT_CMD_WRITE;
      command[1] = a >> 8;
      command[2] = a & 0xFF;
      for(uint8_t i = 0; i < PJON_BOOT_CHUNK_SIZE; i++)
        command[3 + i] = image_byte(a + i);
      sent = send_command(id, command, sizeof(command));
    }
    if(sent && ping(id)) return true;
  }
  return false;
};

/* Writes the image to a device waiting in its bootloader on id, then starts it */
bool flash(uint8_t id) {
  Serial.print(F("Flashing device "));
  Serial.print(id);
  Serial.print(F(", "));
  Serial.print(IMAGE_SIZE);
  Serial.println(F(" bytes"));
  if(!ping(id)) {
    Serial.println(F("No bootloader answers"));
    return false;
  }
  uint32_t start = millis();
  for(uint32_t page = 0; page < IMAGE_SIZE; page += PJON_BOOT_PAGE_SIZE) {
    if(!write_page(id, page)) {
      Serial.print(F("Page failed at 0x"));
      Serial.println(page, HEX);
      return false;
    }
    if(!(page % 1024)) Serial.print('.');
  }
  Serial.println();
  if(!send_byte(id, PJON_BOOT_CMD_GO)) {
    Serial.println(F("Start refused: last page not verified"));
    return false;
  }
  Serial.print(F("Done in "));
  Serial.print(millis() - start);
  Serial.println(F(" ms"));
  return true;
};

/* Gives a device that never was provisioned an id */
bool assign(const uint8_t serial[4], uint8_t id) {
  uint8_t command[PJON_BOOT_ASSIGN_LENGTH] = {
    PJON_BOOT_CMD_ASSIGN, serial[0], serial[1], serial[2], serial[3], id
  };
  return send_command(PJON_BOOT_UNASSIGNED, command, sizeof(command));
};

/* Restarts a running application into its bootloader and updates it */
bool update(uint8_t id) {
  // Query the device's serial first
  uint8_t serial[4];
  Serial.print(F("Querying serial of device "));
  Serial.print(id);
  Serial.println(F("..."));
  if(!query_serial(id, serial)) {
    Serial.println(F("Serial query failed or no reply"));
    return false;
  }
  Serial.print(F("Serial: "));
  for(uint8_t i = 0; i < 4; i++) {
    if(serial[i] < 0x10) Serial.print('0');
    Serial.print(serial[i], HEX);
  }
  Serial.println();
  // Send 'B' with the serial
  uint8_t enter_cmd[PJON_BOOT_ENTER_LENGTH] = {
    PJON_BOOT_CMD_ENTER, serial[0], serial[1], serial[2], serial[3]
  };
  if(!send_command(id, enter_cmd, sizeof(enter_cmd))) {
    Serial.println(F("Device does not answer 'B'"));
    return false;
  }
  delay(100); // Watchdog reset into the bootloader
  return flash(id);
};

/* Announcements and serial replies */
void receiver_function(
  uint8_t *payload,
  uint16_t length,
  const PJON_Packet_Info &info
) {
  if(info.port != PJON_BOOT_PORT) return;
  // Serial reply: 's' serial[4]
  if((length == PJON_BOOT_SERIAL_REPLY_LENGTH) &&
     (payload[0] == PJON_BOOT_CMD_SERIAL_REPLY)) {
    memcpy(queried_serial, payload + 1, 4);
    serial_received = true;
    return;
  }
  // Announcements: 'b' reason serial[4] version chunk_size ...
  if(length < 8) return;
  if(payload[0] != PJON_BOOT_CMD_ANNOUNCE) return;
  if(payload[7] != PJON_BOOT_CHUNK_SIZE) return; // Built for another chunk size
  announce_id = info.tx.id;
  announce_reason = payload[1];
  memcpy(announce_serial, payload + 2, 4);
  announced = true;
};

void handle_announcement() {
  announced = false;
  Serial.print(F("Bootloader of device "));
  Serial.print(announce_id);
  Serial.print(F(" waiting, reason "));
  Serial.println(announce_reason);
  if(!auto_update) return;
  uint8_t id = announce_id;
  if(id == PJON_BOOT_UNASSIGNED) {
    if(!assign(announce_serial, NEW_DEVICE_ID)) {
      Serial.println(F("Id assignment failed"));
      return;
    }
    id = NEW_DEVICE_ID;
  }
  flash(id);
};

void handle_serial() {
  static char line[8];
  static uint8_t length = 0;
  while(Serial.available()) {
    char c = Serial.read();
    if((c != '\n') && (c != '\r')) {
      if(length < sizeof(line) - 1) line[length++] = c;
      continue;
    }
    if(!length) continue;
    line[length] = 0;
    length = 0;
    uint8_t value = atoi(line + 1);
    switch(line[0]) {
      case 'u': update(value); break;
      case 'y': send_byte(value, PJON_BOOT_CMD_IDENTIFY); break;
      case 'a':
        auto_update = value;
        Serial.println(auto_update ? F("Auto update on") : F("Auto update off"));
        break;
      default: Serial.println(F("u<id> update, y<id> identify, a0/a1 auto"));
    }
  }
};

void setup() {
  Serial.begin(115200);
  bus.strategy.set_pin(BUS_PIN);
  bus.set_crc_32(true); // The bootloader accepts only CRC32
  bus.set_receiver(receiver_function);
  bus.begin();
  Serial.print(F("Standalone uploader, image "));
  Serial.print(IMAGE_SIZE);
  Serial.println(F(" bytes"));
};

void loop() {
  bus.receive(1000);
  if(announced) handle_announcement();
  handle_serial();
};
