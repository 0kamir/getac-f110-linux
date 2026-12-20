/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * getac_touch_proto.h - eGalaxTouch EXC3188-1515 (0EEF:C07A) vendor HID protocol
 *
 * Reverse-engineered from Getac F110G4 Windows stack:
 *   EetiHg64.dll, GueGeM.dll, GManager.exe
 */
#ifndef GETAC_TOUCH_PROTO_H
#define GETAC_TOUCH_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define EETI_VID              0x0EEF
#define EETI_PID_EXC3188      0xC07A
#define EETI_REPORT_LEN       64
#define EETI_REPORT_ID        0x03

#define EETI_CMD_PREFIX_EXT   0x3F
#define EETI_CMD_TOUCH_MODE   0x65 /* 'e' - FingerGloveMode */
#define EETI_CMD_WATERPROOF   0x6C /* 'l' - EnhanceWaterproofMode */
#define EETI_CMD_EX5960_MODE  0x48 /* 'H' - EX5960SetWorkingMode (legacy) */

#define EETI_CMD_PREFIX_PCAP  0x36 /* '6' */
#define EETI_CMD_GET_STATE    0x7F /* PCAPGetTouchState */
#define EETI_CMD_SET_STATE    0x67 /* 'g' - PCAPSetTouchState */

#define EETI_FUNC_TOUCH_MODE  0x02 /* TOUCH_STATE_TOUCH_MODE */

#define EETI_OP_GET           0x00
#define EETI_OP_SET           0x01

enum eeti_touch_mode {
	EETI_MODE_TOUCH = 0, /* Finger / Dedo */
	EETI_MODE_PEN   = 1, /* Hard-tip capacitive stylus / Lápiz */
	EETI_MODE_GLOVE = 2, /* Glove / Guante */
};

/* 64-byte HID output report builders (Report ID 0x03, zero-padded) */
void eeti_build_mode_query(uint8_t out[EETI_REPORT_LEN]);
void eeti_build_mode_set(uint8_t out[EETI_REPORT_LEN], enum eeti_touch_mode mode);
void eeti_build_rain_query(uint8_t out[EETI_REPORT_LEN]);
void eeti_build_rain_set(uint8_t out[EETI_REPORT_LEN], uint8_t enable);
void eeti_build_touch_state_query(uint8_t out[EETI_REPORT_LEN]);
void eeti_build_touch_state_set(uint8_t out[EETI_REPORT_LEN], uint8_t enable);

/* Response validators/parsers (return true if response matches command) */
bool eeti_parse_mode_resp(const uint8_t in[EETI_REPORT_LEN], uint8_t *mode_out);
bool eeti_parse_rain_resp(const uint8_t in[EETI_REPORT_LEN], uint8_t *rain_out);
bool eeti_parse_touch_state_resp(const uint8_t in[EETI_REPORT_LEN], uint8_t *enabled_out);
bool eeti_parse_touch_state_ack(const uint8_t in[EETI_REPORT_LEN]);

/* Proper HID Report Descriptor parser for vendor COL02 (UP=0xFF00, Report ID=0x03) */
bool eeti_rdesc_is_vendor_col02(const uint8_t *rdesc, size_t len);

/* Mode string/cycle helpers */
const char *eeti_mode_to_str(enum eeti_touch_mode mode);
bool eeti_str_to_mode(const char *s, enum eeti_touch_mode *mode_out);
enum eeti_touch_mode eeti_mode_next(enum eeti_touch_mode cur);

#endif /* GETAC_TOUCH_PROTO_H */
