/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * getac_touch_proto.c - Packet builders, parsers, and HID report descriptor matcher
 */
#include "getac_touch_proto.h"

#include <ctype.h>
#include <string.h>

void eeti_build_mode_query(uint8_t out[EETI_REPORT_LEN])
{
	memset(out, 0, EETI_REPORT_LEN);
	out[0] = EETI_REPORT_ID;
	out[1] = 0x04;
	out[2] = EETI_CMD_PREFIX_EXT;
	out[3] = EETI_CMD_TOUCH_MODE;
	out[4] = EETI_OP_GET;
	out[5] = 0x00;
}

void eeti_build_mode_set(uint8_t out[EETI_REPORT_LEN], enum eeti_touch_mode mode)
{
	memset(out, 0, EETI_REPORT_LEN);
	out[0] = EETI_REPORT_ID;
	out[1] = 0x04;
	out[2] = EETI_CMD_PREFIX_EXT;
	out[3] = EETI_CMD_TOUCH_MODE;
	out[4] = EETI_OP_SET;
	out[5] = (uint8_t)mode;
}

void eeti_build_rain_query(uint8_t out[EETI_REPORT_LEN])
{
	memset(out, 0, EETI_REPORT_LEN);
	out[0] = EETI_REPORT_ID;
	out[1] = 0x04;
	out[2] = EETI_CMD_PREFIX_EXT;
	out[3] = EETI_CMD_WATERPROOF;
	out[4] = EETI_OP_GET;
	out[5] = 0x00;
}

void eeti_build_rain_set(uint8_t out[EETI_REPORT_LEN], uint8_t enable)
{
	memset(out, 0, EETI_REPORT_LEN);
	out[0] = EETI_REPORT_ID;
	out[1] = 0x04;
	out[2] = EETI_CMD_PREFIX_EXT;
	out[3] = EETI_CMD_WATERPROOF;
	out[4] = EETI_OP_SET;
	out[5] = enable ? 0x01 : 0x00;
}

void eeti_build_touch_state_query(uint8_t out[EETI_REPORT_LEN])
{
	memset(out, 0, EETI_REPORT_LEN);
	out[0] = EETI_REPORT_ID;
	out[1] = 0x03;
	out[2] = EETI_CMD_PREFIX_PCAP;
	out[3] = EETI_CMD_GET_STATE;
	out[4] = EETI_FUNC_TOUCH_MODE;
}

void eeti_build_touch_state_set(uint8_t out[EETI_REPORT_LEN], uint8_t enable)
{
	memset(out, 0, EETI_REPORT_LEN);
	out[0] = EETI_REPORT_ID;
	out[1] = 0x04;
	out[2] = EETI_CMD_PREFIX_PCAP;
	out[3] = EETI_CMD_SET_STATE;
	out[4] = EETI_FUNC_TOUCH_MODE;
	out[5] = enable ? 0x01 : 0x00;
}

bool eeti_parse_mode_resp(const uint8_t in[EETI_REPORT_LEN], uint8_t *mode_out)
{
	if (!in || in[0] != EETI_REPORT_ID ||
	    in[2] != EETI_CMD_PREFIX_EXT || in[3] != EETI_CMD_TOUCH_MODE)
		return false;
	if (mode_out)
		*mode_out = in[5];
	return true;
}

bool eeti_parse_rain_resp(const uint8_t in[EETI_REPORT_LEN], uint8_t *rain_out)
{
	if (!in || in[0] != EETI_REPORT_ID ||
	    in[2] != EETI_CMD_PREFIX_EXT || in[3] != EETI_CMD_WATERPROOF)
		return false;
	if (rain_out)
		*rain_out = in[5];
	return true;
}

bool eeti_parse_touch_state_resp(const uint8_t in[EETI_REPORT_LEN], uint8_t *enabled_out)
{
	if (!in || in[0] != EETI_REPORT_ID ||
	    in[2] != EETI_CMD_PREFIX_PCAP || in[3] != EETI_CMD_GET_STATE)
		return false;
	if (enabled_out)
		*enabled_out = in[5];
	return true;
}

bool eeti_parse_touch_state_ack(const uint8_t in[EETI_REPORT_LEN])
{
	if (!in || in[0] != EETI_REPORT_ID ||
	    in[2] != EETI_CMD_PREFIX_PCAP || in[3] != EETI_CMD_SET_STATE)
		return false;
	return true;
}

/*
 * Walk HID Report Descriptor items (HID 1.11 §6.2.2.2) and return true iff
 * there is a top-level collection (depth 0 -> 1) whose active Usage Page is
 * 0xFF00 and which declares Report ID 0x03.
 */
bool eeti_rdesc_is_vendor_col02(const uint8_t *rdesc, size_t len)
{
	size_t i = 0;
	int depth = 0;
	uint32_t usage_page = 0;
	bool in_vendor_tlc = false;
	bool has_report_id_03 = false;

	if (!rdesc || len == 0)
		return false;

	while (i < len) {
		uint8_t prefix = rdesc[i++];

		/* Long item (0xFE): 1 byte data size, 1 byte tag, N bytes data */
		if (prefix == 0xFE) {
			if (i + 2 > len)
				break;
			uint8_t dsize = rdesc[i];
			i += 2 + (size_t)dsize;
			continue;
		}

		/* Short item */
		uint8_t size_code = prefix & 0x03;
		uint8_t data_len = (size_code == 3) ? 4 : size_code;
		uint8_t type = (prefix >> 2) & 0x03;
		uint8_t tag = (prefix >> 4) & 0x0F;

		if (i + data_len > len)
			break;

		uint32_t val = 0;
		for (uint8_t b = 0; b < data_len; b++)
			val |= ((uint32_t)rdesc[i + b]) << (8u * b);
		i += data_len;

		if (type == 1) { /* Global */
			if (tag == 0x0) { /* Usage Page */
				usage_page = val;
			} else if (tag == 0x8) { /* Report ID */
				if (in_vendor_tlc && val == EETI_REPORT_ID)
					has_report_id_03 = true;
			}
		} else if (type == 0) { /* Main */
			if (tag == 0xA) { /* Collection */
				if (depth == 0) {
					in_vendor_tlc = (usage_page == 0xFF00);
					has_report_id_03 = false;
				}
				depth++;
			} else if (tag == 0xC) { /* End Collection */
				if (depth > 0)
					depth--;
				if (depth == 0) {
					if (in_vendor_tlc && has_report_id_03)
						return true;
					in_vendor_tlc = false;
					has_report_id_03 = false;
				}
			}
		}
	}

	return in_vendor_tlc && has_report_id_03;
}

const char *eeti_mode_to_str(enum eeti_touch_mode mode)
{
	switch (mode) {
	case EETI_MODE_TOUCH: return "touch";
	case EETI_MODE_PEN:   return "pen";
	case EETI_MODE_GLOVE: return "glove";
	default:              return "unknown";
	}
}

static bool streq_ci(const char *a, const char *b)
{
	while (*a && *b) {
		if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
			return false;
		a++;
		b++;
	}
	return *a == '\0' && *b == '\0';
}

bool eeti_str_to_mode(const char *s, enum eeti_touch_mode *mode_out)
{
	if (!s || !mode_out)
		return false;

	if (streq_ci(s, "touch") || streq_ci(s, "finger") || streq_ci(s, "dedo") || streq_ci(s, "0")) {
		*mode_out = EETI_MODE_TOUCH;
		return true;
	}
	if (streq_ci(s, "pen") || streq_ci(s, "stylus") || streq_ci(s, "lapiz") || streq_ci(s, "1")) {
		*mode_out = EETI_MODE_PEN;
		return true;
	}
	if (streq_ci(s, "glove") || streq_ci(s, "guante") || streq_ci(s, "2")) {
		*mode_out = EETI_MODE_GLOVE;
		return true;
	}
	return false;
}

enum eeti_touch_mode eeti_mode_next(enum eeti_touch_mode cur)
{
	switch (cur) {
	case EETI_MODE_TOUCH: return EETI_MODE_PEN;
	case EETI_MODE_PEN:   return EETI_MODE_GLOVE;
	case EETI_MODE_GLOVE: return EETI_MODE_TOUCH;
	default:              return EETI_MODE_TOUCH;
	}
}
