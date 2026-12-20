/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * main.c - CLI utility to control Getac F110G4 eGalaxTouch EXC3188 (0EEF:C07A)
 *          Touch / Pen (Lápiz) / Glove / Waterproof (Rain) / Enable modes.
 */
#define _POSIX_C_SOURCE 200809L

#include "getac_touch_proto.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/hidraw.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_HIDRAW 64
#define MAX_RETRIES 3

struct opts {
	const char *dev_path;
	const char *state_file;
	bool json;
	bool verbose;
};

static void dump_hex(const char *label, const uint8_t *buf, size_t len)
{
	fprintf(stderr, "%s (%zuB):", label, len);
	for (size_t i = 0; i < len; i++) {
		if (i % 16 == 0)
			fprintf(stderr, "\n ");
		fprintf(stderr, " %02X", buf[i]);
	}
	fprintf(stderr, "\n");
}

static bool mkdir_p(const char *dir)
{
	char tmp[512];
	size_t len = strlen(dir);

	if (len == 0 || len >= sizeof(tmp))
		return false;
	memcpy(tmp, dir, len + 1);
	if (len > 1 && tmp[len - 1] == '/')
		tmp[len - 1] = '\0';

	for (char *p = tmp + 1; *p; p++) {
		if (*p == '/') {
			*p = '\0';
			if (mkdir(tmp, 0755) != 0 && errno != EEXIST)
				return false;
			*p = '/';
		}
	}
	if (mkdir(tmp, 0755) != 0 && errno != EEXIST)
		return false;
	return true;
}

static void get_default_state_file(char *buf, size_t bufsz)
{
	if (geteuid() == 0) {
		snprintf(buf, bufsz, "/var/lib/getac-f110/touch_mode");
		return;
	}
	const char *xdg = getenv("XDG_STATE_HOME");
	if (xdg && xdg[0] != '\0') {
		snprintf(buf, bufsz, "%s/getac-touch/mode", xdg);
		return;
	}
	const char *home = getenv("HOME");
	if (home && home[0] != '\0') {
		snprintf(buf, bufsz, "%s/.local/state/getac-touch/mode", home);
		return;
	}
	snprintf(buf, bufsz, "/tmp/getac-touch-mode");
}

static void save_mode_state(const struct opts *o, enum eeti_touch_mode mode)
{
	char path[512];
	if (o->state_file)
		snprintf(path, sizeof(path), "%s", o->state_file);
	else
		get_default_state_file(path, sizeof(path));

	char dir[512];
	snprintf(dir, sizeof(dir), "%s", path);
	char *slash = strrchr(dir, '/');
	if (slash && slash != dir) {
		*slash = '\0';
		if (!mkdir_p(dir)) {
			if (o->verbose)
				fprintf(stderr, "warn: cannot create state dir %s: %s\n",
					dir, strerror(errno));
			return;
		}
	}

	FILE *f = fopen(path, "w");
	if (!f) {
		if (o->verbose)
			fprintf(stderr, "warn: cannot write state file %s: %s\n",
				path, strerror(errno));
		return;
	}
	fprintf(f, "%s\n", eeti_mode_to_str(mode));
	fclose(f);
}

static bool load_mode_state(const struct opts *o, enum eeti_touch_mode *mode_out)
{
	char path[512];
	if (o->state_file)
		snprintf(path, sizeof(path), "%s", o->state_file);
	else
		get_default_state_file(path, sizeof(path));

	FILE *f = fopen(path, "r");
	if (!f)
		return false;

	char line[64] = {0};
	bool ok = false;
	if (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n \t")] = '\0';
		ok = eeti_str_to_mode(line, mode_out);
	}
	fclose(f);
	return ok;
}

static bool check_hidraw_col02(const char *path, bool verbose)
{
	int fd = open(path, O_RDONLY | O_NONBLOCK);
	if (fd < 0) {
		if (verbose && errno != ENOENT)
			fprintf(stderr, "skip %s: open failed: %s\n", path, strerror(errno));
		return false;
	}

	bool match = false;
	struct hidraw_devinfo info;
	memset(&info, 0, sizeof(info));
	if (ioctl(fd, HIDIOCGRAWINFO, &info) == 0 &&
	    (uint16_t)info.vendor == EETI_VID &&
	    (uint16_t)info.product == EETI_PID_EXC3188) {
		int desc_size = 0;
		if (ioctl(fd, HIDIOCGRDESCSIZE, &desc_size) == 0 &&
		    desc_size > 0 && desc_size <= HID_MAX_DESCRIPTOR_SIZE) {
			struct hidraw_report_descriptor rdesc;
			memset(&rdesc, 0, sizeof(rdesc));
			rdesc.size = (unsigned int)desc_size;
			if (ioctl(fd, HIDIOCGRDESC, &rdesc) == 0) {
				match = eeti_rdesc_is_vendor_col02(rdesc.value, rdesc.size);
				if (verbose)
					fprintf(stderr, "probe %s: VID=%04X PID=%04X rdesc=%uB col02=%s\n",
						path, (uint16_t)info.vendor, (uint16_t)info.product,
						rdesc.size, match ? "YES" : "no");
			}
		}
	}

	close(fd);
	return match;
}

static int find_col02_device(char *out_path, size_t out_sz, bool verbose)
{
	for (int i = 0; i < MAX_HIDRAW; i++) {
		char cand[32];
		snprintf(cand, sizeof(cand), "/dev/hidraw%d", i);
		if (check_hidraw_col02(cand, verbose)) {
			snprintf(out_path, out_sz, "%s", cand);
			return 0;
		}
	}
	return -ENODEV;
}

static void drain_pending(int fd)
{
	struct pollfd pfd = { .fd = fd, .events = POLLIN };
	uint8_t junk[EETI_REPORT_LEN];
	while (poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLIN)) {
		if (read(fd, junk, sizeof(junk)) <= 0)
			break;
	}
}

static int hid_exchange(int fd,
			const uint8_t tx[EETI_REPORT_LEN],
			uint8_t rx[EETI_REPORT_LEN],
			bool (*validator)(const uint8_t in[EETI_REPORT_LEN], void *ctx),
			void *ctx,
			int timeout_ms,
			bool verbose)
{
	for (int attempt = 1; attempt <= MAX_RETRIES; attempt++) {
		drain_pending(fd);

		if (verbose) {
			fprintf(stderr, "[attempt %d/%d]\n", attempt, MAX_RETRIES);
			dump_hex("TX", tx, EETI_REPORT_LEN);
		}

		ssize_t nw = write(fd, tx, EETI_REPORT_LEN);
		if (nw != EETI_REPORT_LEN) {
			if (verbose)
				fprintf(stderr, "write returned %zd: %s\n", nw, strerror(errno));
			continue;
		}

		int remaining = timeout_ms;
		while (remaining > 0) {
			struct pollfd pfd = { .fd = fd, .events = POLLIN };
			int pr = poll(&pfd, 1, remaining);
			if (pr < 0) {
				if (errno == EINTR)
					continue;
				return -errno;
			}
			if (pr == 0)
				break; /* timeout */
			if (!(pfd.revents & POLLIN))
				break;

			memset(rx, 0, EETI_REPORT_LEN);
			ssize_t nr = read(fd, rx, EETI_REPORT_LEN);
			if (nr < 0) {
				if (errno == EAGAIN || errno == EINTR)
					continue;
				return -errno;
			}
			if (verbose)
				dump_hex("RX", rx, (size_t)nr);

			if (nr >= 6 && validator(rx, ctx))
				return 0;

			/* Unrelated packet; keep waiting briefly */
			remaining -= 50;
		}
	}
	return -ETIMEDOUT;
}

static bool val_mode(const uint8_t in[EETI_REPORT_LEN], void *ctx)
{
	return eeti_parse_mode_resp(in, (uint8_t *)ctx);
}

static bool val_rain(const uint8_t in[EETI_REPORT_LEN], void *ctx)
{
	return eeti_parse_rain_resp(in, (uint8_t *)ctx);
}

static bool val_tstate(const uint8_t in[EETI_REPORT_LEN], void *ctx)
{
	return eeti_parse_touch_state_resp(in, (uint8_t *)ctx);
}

static bool val_tstate_ack(const uint8_t in[EETI_REPORT_LEN], void *ctx)
{
	(void)ctx;
	return eeti_parse_touch_state_ack(in);
}

static int query_mode(int fd, uint8_t *mode_out, bool verbose)
{
	uint8_t tx[EETI_REPORT_LEN], rx[EETI_REPORT_LEN];
	eeti_build_mode_query(tx);
	return hid_exchange(fd, tx, rx, val_mode, mode_out, 500, verbose);
}

static int set_mode(int fd, enum eeti_touch_mode mode, uint8_t *mode_out, bool verbose)
{
	uint8_t tx[EETI_REPORT_LEN], rx[EETI_REPORT_LEN];
	eeti_build_mode_set(tx, mode);
	return hid_exchange(fd, tx, rx, val_mode, mode_out, 500, verbose);
}

static int query_rain(int fd, uint8_t *rain_out, bool verbose)
{
	uint8_t tx[EETI_REPORT_LEN], rx[EETI_REPORT_LEN];
	eeti_build_rain_query(tx);
	return hid_exchange(fd, tx, rx, val_rain, rain_out, 500, verbose);
}

static int set_rain(int fd, uint8_t enable, uint8_t *rain_out, bool verbose)
{
	uint8_t tx[EETI_REPORT_LEN], rx[EETI_REPORT_LEN];
	eeti_build_rain_set(tx, enable);
	return hid_exchange(fd, tx, rx, val_rain, rain_out, 500, verbose);
}

static int query_touch_enabled(int fd, uint8_t *enabled_out, bool verbose)
{
	uint8_t tx[EETI_REPORT_LEN], rx[EETI_REPORT_LEN];
	eeti_build_touch_state_query(tx);
	return hid_exchange(fd, tx, rx, val_tstate, enabled_out, 1500, verbose);
}

static int set_touch_enabled(int fd, uint8_t enable, bool verbose)
{
	uint8_t tx[EETI_REPORT_LEN], rx[EETI_REPORT_LEN];
	eeti_build_touch_state_set(tx, enable);
	return hid_exchange(fd, tx, rx, val_tstate_ack, NULL, 1500, verbose);
}

static void print_usage(const char *prog)
{
	printf("Usage: %s [options] <command> [arg]\n"
	       "\n"
	       "Control Getac F110G4 eGalaxTouch EXC3188-1515 (0EEF:C07A) modes.\n"
	       "\n"
	       "Options:\n"
	       "  -d, --device <path>     Use specific /dev/hidrawX node\n"
	       "      --state-file <path> Override persisted mode state file\n"
	       "      --json              Print output as JSON (status/mode/rain)\n"
	       "  -v, --verbose           Dump TX/RX hex packets to stderr\n"
	       "  -h, --help              Show this help and exit\n"
	       "\n"
	       "Commands:\n"
	       "  status                  Query mode, rain/waterproof, and enabled state\n"
	       "  mode <touch|pen|glove|next>\n"
	       "                          Switch touch mode (also accepts finger/dedo, stylus/lapiz, guante)\n"
	       "  rain <on|off|toggle>    Set waterproof/rain enhancement mode\n"
	       "  enable                  Enable touch panel input\n"
	       "  disable                 Disable touch panel input\n"
	       "  restore                 Restore last saved mode from state file\n"
	       "  list                    List matching 0EEF:C07A vendor COL02 hidraw nodes\n",
	       prog);
}

int main(int argc, char **argv)
{
	struct opts o = {0};
	int idx = 1;

	while (idx < argc && argv[idx][0] == '-') {
		const char *a = argv[idx];
		if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) {
			print_usage(argv[0]);
			return 0;
		} else if (strcmp(a, "-v") == 0 || strcmp(a, "--verbose") == 0) {
			o.verbose = true;
			idx++;
		} else if (strcmp(a, "--json") == 0) {
			o.json = true;
			idx++;
		} else if ((strcmp(a, "-d") == 0 || strcmp(a, "--device") == 0) && idx + 1 < argc) {
			o.dev_path = argv[idx + 1];
			idx += 2;
		} else if (strcmp(a, "--state-file") == 0 && idx + 1 < argc) {
			o.state_file = argv[idx + 1];
			idx += 2;
		} else {
			fprintf(stderr, "Unknown or incomplete option: %s\n", a);
			print_usage(argv[0]);
			return 2;
		}
	}

	if (idx >= argc) {
		print_usage(argv[0]);
		return 2;
	}

	const char *cmd = argv[idx++];

	if (strcmp(cmd, "list") == 0) {
		int found = 0;
		for (int i = 0; i < MAX_HIDRAW; i++) {
			char cand[32];
			snprintf(cand, sizeof(cand), "/dev/hidraw%d", i);
			if (check_hidraw_col02(cand, o.verbose)) {
				printf("%s\n", cand);
				found++;
			}
		}
		return found > 0 ? 0 : 1;
	}

	char path_buf[64];
	const char *dev = o.dev_path;
	if (!dev) {
		if (find_col02_device(path_buf, sizeof(path_buf), o.verbose) != 0) {
			fprintf(stderr, "error: eGalaxTouch EXC3188 (0EEF:C07A) vendor COL02 hidraw device not found.\n"
					"       Check permissions (udev rule 99-getac-f110-touch.rules) or run with sudo.\n");
			return 1;
		}
		dev = path_buf;
	}

	int fd = open(dev, O_RDWR);
	if (fd < 0) {
		fprintf(stderr, "error: cannot open %s: %s\n", dev, strerror(errno));
		return 1;
	}

	int rc = 0;

	if (strcmp(cmd, "status") == 0) {
		uint8_t mode = 0, rain = 0, enabled = 0;
		int r1 = query_mode(fd, &mode, o.verbose);
		int r2 = query_rain(fd, &rain, o.verbose);
		int r3 = query_touch_enabled(fd, &enabled, o.verbose);

		if (o.json) {
			printf("{\"device\":\"%s\",\"mode\":%s,\"mode_raw\":%d,\"rain\":%s,\"enabled\":%s}\n",
			       dev,
			       r1 == 0 ? (mode == 0 ? "\"touch\"" : mode == 1 ? "\"pen\"" : mode == 2 ? "\"glove\"" : "\"unknown\"") : "null",
			       r1 == 0 ? (int)mode : -1,
			       r2 == 0 ? (rain ? "true" : "false") : "null",
			       r3 == 0 ? (enabled ? "true" : "false") : "null");
		} else {
			printf("device:  %s\n", dev);
			if (r1 == 0)
				printf("mode:    %s (%u)\n", eeti_mode_to_str((enum eeti_touch_mode)mode), mode);
			else
				printf("mode:    ERROR (%s)\n", strerror(-r1));
			if (r2 == 0)
				printf("rain:    %s (%u)\n", rain ? "on" : "off", rain);
			else
				printf("rain:    ERROR (%s)\n", strerror(-r2));
			if (r3 == 0)
				printf("enabled: %s (%u)\n", enabled ? "yes" : "no", enabled);
			else
				printf("enabled: ERROR (%s)\n", strerror(-r3));
		}
		if (r1 != 0 || r2 != 0 || r3 != 0)
			rc = 1;
	} else if (strcmp(cmd, "mode") == 0) {
		if (idx >= argc) {
			fprintf(stderr, "error: missing mode argument (touch|pen|glove|next)\n");
			rc = 2;
		} else {
			enum eeti_touch_mode target = EETI_MODE_TOUCH;
			if (strcmp(argv[idx], "next") == 0) {
				uint8_t cur = 0;
				int qr = query_mode(fd, &cur, o.verbose);
				if (qr != 0) {
					fprintf(stderr, "error: failed to query current mode: %s\n", strerror(-qr));
					rc = 1;
				} else {
					target = eeti_mode_next((enum eeti_touch_mode)cur);
				}
			} else if (!eeti_str_to_mode(argv[idx], &target)) {
				fprintf(stderr, "error: invalid mode '%s' (expected touch|pen|glove|next)\n", argv[idx]);
				rc = 2;
			}

			if (rc == 0) {
				uint8_t actual = 0;
				int sr = set_mode(fd, target, &actual, o.verbose);
				if (sr != 0) {
					fprintf(stderr, "error: failed to set mode: %s\n", strerror(-sr));
					rc = 1;
				} else {
					save_mode_state(&o, (enum eeti_touch_mode)actual);
					if (o.json)
						printf("{\"mode\":\"%s\",\"mode_raw\":%u}\n",
						       eeti_mode_to_str((enum eeti_touch_mode)actual), actual);
					else
						printf("%s (%u)\n",
						       eeti_mode_to_str((enum eeti_touch_mode)actual), actual);
				}
			}
		}
	} else if (strcmp(cmd, "rain") == 0) {
		if (idx >= argc) {
			fprintf(stderr, "error: missing rain argument (on|off|toggle)\n");
			rc = 2;
		} else {
			uint8_t en = 0;
			if (strcmp(argv[idx], "on") == 0 || strcmp(argv[idx], "1") == 0) {
				en = 1;
			} else if (strcmp(argv[idx], "off") == 0 || strcmp(argv[idx], "0") == 0) {
				en = 0;
			} else if (strcmp(argv[idx], "toggle") == 0) {
				uint8_t cur = 0;
				int qr = query_rain(fd, &cur, o.verbose);
				if (qr != 0) {
					fprintf(stderr, "error: failed to query rain mode: %s\n", strerror(-qr));
					rc = 1;
				} else {
					en = cur ? 0 : 1;
				}
			} else {
				fprintf(stderr, "error: invalid rain argument '%s' (expected on|off|toggle)\n", argv[idx]);
				rc = 2;
			}

			if (rc == 0) {
				uint8_t actual = 0;
				int sr = set_rain(fd, en, &actual, o.verbose);
				if (sr != 0) {
					fprintf(stderr, "error: failed to set rain mode: %s\n", strerror(-sr));
					rc = 1;
				} else if (o.json) {
					printf("{\"rain\":%s,\"rain_raw\":%u}\n", actual ? "true" : "false", actual);
				} else {
					printf("%s (%u)\n", actual ? "on" : "off", actual);
				}
			}
		}
	} else if (strcmp(cmd, "enable") == 0 || strcmp(cmd, "disable") == 0) {
		uint8_t en = (strcmp(cmd, "enable") == 0) ? 1 : 0;
		int sr = set_touch_enabled(fd, en, o.verbose);
		if (sr != 0) {
			fprintf(stderr, "error: failed to %s touch: %s\n", cmd, strerror(-sr));
			rc = 1;
		} else {
			printf("touch %s\n", en ? "enabled" : "disabled");
		}
	} else if (strcmp(cmd, "restore") == 0) {
		enum eeti_touch_mode saved = EETI_MODE_TOUCH;
		if (!load_mode_state(&o, &saved)) {
			if (o.verbose)
				fprintf(stderr, "no saved mode state found; defaulting to touch\n");
			saved = EETI_MODE_TOUCH;
		}
		uint8_t actual = 0;
		int sr = set_mode(fd, saved, &actual, o.verbose);
		if (sr != 0) {
			fprintf(stderr, "error: failed to restore mode '%s': %s\n",
				eeti_mode_to_str(saved), strerror(-sr));
			rc = 1;
		} else {
			printf("restored: %s (%u)\n",
			       eeti_mode_to_str((enum eeti_touch_mode)actual), actual);
		}
	} else {
		fprintf(stderr, "error: unknown command '%s'\n", cmd);
		print_usage(argv[0]);
		rc = 2;
	}

	close(fd);
	return rc;
}
