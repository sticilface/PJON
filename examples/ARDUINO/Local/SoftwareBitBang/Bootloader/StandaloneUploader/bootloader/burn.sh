#!/bin/sh
# Burns the bundled PJON SoftwareBitBang bootloader on an ATmega328P (Arduino
# Uno / Nano / Pro Mini 16 MHz) with an ISP programmer. Erases the chip.
#
#   ./burn.sh                       usbasp
#   ISP=arduino PORT=/dev/ttyACM0 AVRDUDE_FLAGS="-b 19200" ./burn.sh   ArduinoISP
#
# The bootloader (pjon_swbb_bootloader_328p_m3_pin12.hex):
#   bus on pin 12, SoftwareBitBang mode 3, chunk size 32, 16 MHz
#   3 kB (0x7400-0x7FFF): applications up to 29696 bytes
#   boot guard 8 s, 5 s in the bootloader after a 'B' request,
#   1 s after the reset button, Optiboot compatible serial upload
#   (Arduino IDE board "Arduino Uno") at 115200 baud
#   The device makes a random serial on its first start and announces itself
#   from id 255 until an id is assigned.
# Built from github.com/sticilface/PJON develop fdec022,
# bootloader/SoftwareBitBang/ATmega328P:  make MODE=3 PJON_PIN=12
#
# Fuses: lfuse 0xFF (crystal), hfuse 0xD2 (3 kB boot, boot reset vector,
# EEPROM kept on erase), efuse 0xFD (brown-out 2.7 V). Old avrdude versions
# may want efuse 0x05.
set -e
cd "$(dirname "$0")"
avrdude -c "${ISP:-usbasp}" -P "${PORT:-usb}" ${AVRDUDE_FLAGS} -p atmega328p -e \
  -U lfuse:w:0xFF:m -U hfuse:w:0xD2:m -U efuse:w:0xFD:m \
  -U flash:w:pjon_swbb_bootloader_328p_m3_pin12.hex:i
