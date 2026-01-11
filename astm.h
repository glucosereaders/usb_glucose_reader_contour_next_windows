//
// Created by tom on Thu 08/01/2026.
//

#ifndef READ_DATA_FROM_CONTOUR_NEXT_HID_ASTM_H
#define READ_DATA_FROM_CONTOUR_NEXT_HID_ASTM_H

// ASTM E1381-95 / ANSI X3.4-1986 Control Characters
#define SOH 0x01 // Start of Heading
#define STX 0x02 // Start of Text
#define ETX 0x03 // End of Text
#define EOT 0x04 // End of Transmission
#define ENQ 0x05 // Enquiry
#define ACK 0x06 // Acknowledge
#define DLE 0x10 // Data Link Escape
#define NAK 0x15 // Negative Acknowledge
#define SYN 0x16 // Synchronous Idle
#define ETB 0x17 // End of Transmission Block

// Format Effectors
#define LF  0x0A // Line Feed
#define CR  0x0D // Carriage Return

#endif //READ_DATA_FROM_CONTOUR_NEXT_HID_ASTM_H