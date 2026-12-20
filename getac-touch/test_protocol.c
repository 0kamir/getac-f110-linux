/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "getac_touch_proto.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void assert_all_zero(const uint8_t *buf, size_t start, size_t end)
{
	for (size_t i = start; i < end; i++)
		assert(buf[i] == 0x00);
}

static void test_builders(void)
{
	uint8_t pkt[EETI_REPORT_LEN];

	eeti_build_mode_query(pkt);
	assert(pkt[0] == 0x03 && pkt[1] == 0x04 && pkt[2] == 0x3F && pkt[3] == 0x65);
	assert(pkt[4] == 0x00 && pkt[5] == 0x00);
	assert_all_zero(pkt, 6, EETI_REPORT_LEN);

	eeti_build_mode_set(pkt, EETI_MODE_PEN);
	assert(pkt[0] == 0x03 && pkt[1] == 0x04 && pkt[2] == 0x3F && pkt[3] == 0x65);
	assert(pkt[4] == 0x01 && pkt[5] == 0x01);
	assert_all_zero(pkt, 6, EETI_REPORT_LEN);

	eeti_build_mode_set(pkt, EETI_MODE_GLOVE);
	assert(pkt[4] == 0x01 && pkt[5] == 0x02);
	assert_all_zero(pkt, 6, EETI_REPORT_LEN);

	eeti_build_rain_query(pkt);
	assert(pkt[0] == 0x03 && pkt[1] == 0x04 && pkt[2] == 0x3F && pkt[3] == 0x6C);
	assert(pkt[4] == 0x00 && pkt[5] == 0x00);
	assert_all_zero(pkt, 6, EETI_REPORT_LEN);

	eeti_build_rain_set(pkt, 1);
	assert(pkt[0] == 0x03 && pkt[1] == 0x04 && pkt[2] == 0x3F && pkt[3] == 0x6C);
	assert(pkt[4] == 0x01 && pkt[5] == 0x01);
	assert_all_zero(pkt, 6, EETI_REPORT_LEN);

	eeti_build_touch_state_query(pkt);
	assert(pkt[0] == 0x03 && pkt[1] == 0x03 && pkt[2] == 0x36 && pkt[3] == 0x7F && pkt[4] == 0x02);
	assert_all_zero(pkt, 5, EETI_REPORT_LEN);

	eeti_build_touch_state_set(pkt, 0);
	assert(pkt[0] == 0x03 && pkt[1] == 0x04 && pkt[2] == 0x36 && pkt[3] == 0x67 && pkt[4] == 0x02 && pkt[5] == 0x00);
	assert_all_zero(pkt, 6, EETI_REPORT_LEN);

	eeti_build_touch_state_set(pkt, 5);
	assert(pkt[5] == 0x01);
}

static void test_parsers(void)
{
	uint8_t resp[EETI_REPORT_LEN];
	uint8_t val = 0xFF;

	memset(resp, 0, sizeof(resp));
	resp[0] = 0x03; resp[1] = 0x04; resp[2] = 0x3F; resp[3] = 0x65; resp[4] = 0x00; resp[5] = 0x01;
	assert(eeti_parse_mode_resp(resp, &val) && val == 1);
	assert(!eeti_parse_rain_resp(resp, &val));
	assert(!eeti_parse_touch_state_resp(resp, &val));
	assert(!eeti_parse_touch_state_ack(resp));

	resp[3] = 0x6C; resp[5] = 0x01;
	assert(eeti_parse_rain_resp(resp, &val) && val == 1);
	assert(!eeti_parse_mode_resp(resp, &val));

	resp[2] = 0x36; resp[3] = 0x7F; resp[5] = 0x00;
	assert(eeti_parse_touch_state_resp(resp, &val) && val == 0);
	assert(!eeti_parse_touch_state_ack(resp));

	resp[3] = 0x67;
	assert(eeti_parse_touch_state_ack(resp));

	/* Wrong Report ID must be rejected */
	resp[0] = 0x06;
	assert(!eeti_parse_touch_state_ack(resp));
	assert(!eeti_parse_mode_resp(NULL, &val));
}

static void test_mode_helpers(void)
{
	enum eeti_touch_mode m;

	assert(strcmp(eeti_mode_to_str(EETI_MODE_TOUCH), "touch") == 0);
	assert(strcmp(eeti_mode_to_str(EETI_MODE_PEN), "pen") == 0);
	assert(strcmp(eeti_mode_to_str(EETI_MODE_GLOVE), "glove") == 0);

	assert(eeti_str_to_mode("touch", &m) && m == EETI_MODE_TOUCH);
	assert(eeti_str_to_mode("Dedo", &m) && m == EETI_MODE_TOUCH);
	assert(eeti_str_to_mode("FINGER", &m) && m == EETI_MODE_TOUCH);
	assert(eeti_str_to_mode("pen", &m) && m == EETI_MODE_PEN);
	assert(eeti_str_to_mode("Stylus", &m) && m == EETI_MODE_PEN);
	assert(eeti_str_to_mode("lapiz", &m) && m == EETI_MODE_PEN);
	assert(eeti_str_to_mode("glove", &m) && m == EETI_MODE_GLOVE);
	assert(eeti_str_to_mode("GUANTE", &m) && m == EETI_MODE_GLOVE);
	assert(!eeti_str_to_mode("invalid", &m));

	assert(eeti_mode_next(EETI_MODE_TOUCH) == EETI_MODE_PEN);
	assert(eeti_mode_next(EETI_MODE_PEN) == EETI_MODE_GLOVE);
	assert(eeti_mode_next(EETI_MODE_GLOVE) == EETI_MODE_TOUCH);
}

static void test_rdesc_matcher(void)
{
	/* Synthetic COL01: Digitizer Touch Screen (UP=0x000D, ReportID=0x06) + Feature FF00 */
	const uint8_t col01[] = {
		0x05, 0x0D,       /* Usage Page (Digitizers) */
		0x09, 0x04,       /* Usage (Touch Screen) */
		0xA1, 0x01,       /* Collection (Application) */
		0x85, 0x06,       /*   Report ID (6) */
		0x06, 0x00, 0xFF, /*   Usage Page (Vendor 0xFF00) */
		0x85, 0x07,       /*   Report ID (7) */
		0xC0              /* End Collection */
	};
	/* Synthetic COL02: Vendor-defined (UP=0xFF00, U=0x01, ReportID=0x03) */
	const uint8_t col02[] = {
		0x06, 0x00, 0xFF, /* Usage Page (Vendor 0xFF00) */
		0x09, 0x01,       /* Usage (Vendor Usage 1) */
		0xA1, 0x01,       /* Collection (Application) */
		0x85, 0x03,       /*   Report ID (3) */
		0x09, 0x01,       /*   Usage (1) */
		0x95, 0x3F,       /*   Report Count (63) */
		0x81, 0x02,       /*   Input (Data,Var,Abs) */
		0x91, 0x02,       /*   Output (Data,Var,Abs) */
		0xC0              /* End Collection */
	};
	/* Synthetic COL03: MS Input Config (UP=0x000D, ReportID=0x05) */
	const uint8_t col03[] = {
		0x05, 0x0D, 0x09, 0x0E, 0xA1, 0x01, 0x85, 0x05, 0xC0
	};
	/* Synthetic COL04: Mouse (UP=0x0001, ReportID=0x01) */
	const uint8_t col04[] = {
		0x05, 0x01, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x01, 0xC0
	};
	/* Vendor TLC with wrong Report ID (0x04) must fail */
	const uint8_t wrong_rid[] = {
		0x06, 0x00, 0xFF, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x04, 0xC0
	};
	/* COL01 followed by COL02 in a combined descriptor must match */
	uint8_t combined[sizeof(col01) + sizeof(col02)];
	memcpy(combined, col01, sizeof(col01));
	memcpy(combined + sizeof(col01), col02, sizeof(col02));

	assert(!eeti_rdesc_is_vendor_col02(col01, sizeof(col01)));
	assert(eeti_rdesc_is_vendor_col02(col02, sizeof(col02)));
	assert(!eeti_rdesc_is_vendor_col02(col03, sizeof(col03)));
	assert(!eeti_rdesc_is_vendor_col02(col04, sizeof(col04)));
	assert(!eeti_rdesc_is_vendor_col02(wrong_rid, sizeof(wrong_rid)));
	assert(eeti_rdesc_is_vendor_col02(combined, sizeof(combined)));
	assert(!eeti_rdesc_is_vendor_col02(NULL, 0));
}

int main(void)
{
	test_builders();
	test_parsers();
	test_mode_helpers();
	test_rdesc_matcher();
	printf("All getac-touch protocol unit tests passed!\n");
	return 0;
}
