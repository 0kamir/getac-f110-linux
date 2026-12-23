// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * getac_f110.c - Platform driver for Getac F110G4 (ACPI\MTC0303)
 *
 * Exposes Getac BIOS/EC platform controls via sysfs and maps the 5 physical
 * bezel buttons (P1-P5 short/long press) to standard Linux input events.
 *
 * Reverse-engineered from Getac F110G4 Windows stack:
 *   GtcKmdfBs.sys, GuDrvi.dll, GmProfileSettings.xml, and raw DSDT.
 */
#include <linux/acpi.h>
#include <linux/delay.h>
#include <linux/input.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/pm.h>
#include <linux/sysfs.h>
#include <linux/types.h>
#include <linux/version.h>

#define GETAC_F110_DRV_NAME "getac_f110"

/* ACPI\MTC0303 methods */
#define MTC_GET_FEATURES         "G000"
#define MTC_GET_BL_STEPS         "G005"
#define MTC_GET_SUNLIGHT         "G006"
#define MTC_SET_SUNLIGHT         "S007"
#define MTC_GET_LIGHT_SENSOR     "G008"
#define MTC_SET_LIGHT_SENSOR     "S009"
#define MTC_GET_ECO              "G00A"
#define MTC_SET_ECO              "S00B"
#define MTC_GET_RF_STATUS        "G00C"
#define MTC_SET_RF_STATUS        "S00D"
#define MTC_GET_DOCK             "G00E"
#define MTC_GET_SLATE            "G012"
#define MTC_GET_DIMMER           "G018"
#define MTC_SET_DIMMER           "S019"
#define MTC_GET_TOUCHSCREEN      "G01A"
#define MTC_SET_TOUCHSCREEN      "S024"
#define MTC_GET_RF_SWITCH        "G01C"
#define MTC_GET_USB_CHARGING     "G042"
#define MTC_SET_USB_CHARGING     "S043"
#define MTC_SET_APP_CONNECT      "MFFF"

/* RF status bitmasks (G00C) */
#define RF_CONN_WWAN   BIT(0)  /* 0x0001 */
#define RF_CONN_WLAN   BIT(1)  /* 0x0002 */
#define RF_CONN_BT     BIT(2)  /* 0x0004 */
#define RF_CONN_GPS    BIT(3)  /* 0x0008 */
#define RF_CONN_NFC    BIT(8)  /* 0x0100 */

#define RF_ON_WWAN     BIT(4)  /* 0x0010 */
#define RF_ON_WLAN     BIT(5)  /* 0x0020 */
#define RF_ON_BT       BIT(6)  /* 0x0040 */
#define RF_ON_GPS      BIT(7)  /* 0x0080 */
#define RF_ON_NFC      BIT(12) /* 0x1000 */

#define RF_SET_WWAN    BIT(0)  /* 0x0001 */
#define RF_SET_WLAN    BIT(1)  /* 0x0002 */
#define RF_SET_BT      BIT(2)  /* 0x0004 */
#define RF_SET_GPS     BIT(3)  /* 0x0008 */
#define RF_SET_NFC     BIT(8)  /* 0x0100 */

/* Dimmer / Blackout bitmasks (G018 / S019) */
#define DIMMER_ACTIVE_MASK    0x00FFU
#define DIMMER_MODE_BLACKOUT  0x0100U
#define DIMMER_MODE_NV        0x0200U

/* USB PowerShare / battery charging bits (G042 / S043) */
#define USB_CHARGING_PRESERVE_MASK 0x30U /* EC0.BCB0 (bit 4) | EC0.BCB1 (bit 5) */
#define USB_CHARGING_ON_BIT        BIT(6) /* 0x40: EC0.BCON */

/* Secondary EC interface (EC2) for rear Flash LED (MCU1: cmd 0x45, subcmd 0x3C) */
#define GETAC_EC2_DATA_PORT      0x68
#define GETAC_EC2_CMD_PORT       0x6C
#define GETAC_EC2_STS_IBF        BIT(1)
#define GETAC_EC2_CMD_CASCADE    0x45
#define GETAC_EC2_SUBCMD_FLASH   0x3C
#define GETAC_FLASH_MODE_STROBE  3
#define GETAC_FLASH_MODE_TORCH   4
#define GETAC_FLASH_MAX_LEVEL    3

struct getac_f110_priv {
	struct device *dev;
	acpi_handle handle;
	struct input_dev *input;
	struct mutex lock;
	u8 flash_led_level;
};

static int getac_acpi_get_u32(struct getac_f110_priv *priv,
			      const char *method, u32 *out)
{
	unsigned long long val = 0;
	acpi_status status;

	mutex_lock(&priv->lock);
	status = acpi_evaluate_integer(priv->handle, (acpi_string)method, NULL, &val);
	mutex_unlock(&priv->lock);

	if (ACPI_FAILURE(status)) {
		dev_dbg(priv->dev, "ACPI %s failed: %s\n",
			method, acpi_format_exception(status));
		return -EIO;
	}
	*out = (u32)val;
	return 0;
}

static int getac_acpi_set_u32(struct getac_f110_priv *priv,
			      const char *method, u32 val)
{
	union acpi_object arg = {
		.integer = {
			.type = ACPI_TYPE_INTEGER,
			.value = val,
		},
	};
	struct acpi_object_list params = {
		.count = 1,
		.pointer = &arg,
	};
	unsigned long long ret = 0;
	acpi_status status;

	mutex_lock(&priv->lock);
	status = acpi_evaluate_integer(priv->handle, (acpi_string)method, &params, &ret);
	mutex_unlock(&priv->lock);

	if (ACPI_FAILURE(status)) {
		dev_dbg(priv->dev, "ACPI %s(0x%x) failed: %s\n",
			method, val, acpi_format_exception(status));
		return -EIO;
	}
	return 0;
}

static int getac_ec2_wait_ibf_clear(void)
{
	int i;

	for (i = 0; i < 10000; i++) {
		if (!(inb(GETAC_EC2_CMD_PORT) & GETAC_EC2_STS_IBF))
			return 0;
		udelay(5);
	}
	return -ETIMEDOUT;
}

static int getac_ec2_cascade_write(struct getac_f110_priv *priv, u8 cmd,
				   u8 subcmd, const u8 *data, u8 count)
{
	int i, ret;

	mutex_lock(&priv->lock);

	ret = getac_ec2_wait_ibf_clear();
	if (ret)
		goto out;
	outb(cmd, GETAC_EC2_CMD_PORT);

	ret = getac_ec2_wait_ibf_clear();
	if (ret)
		goto out;
	outb(subcmd, GETAC_EC2_DATA_PORT);

	for (i = 0; i < count; i++) {
		ret = getac_ec2_wait_ibf_clear();
		if (ret)
			goto out;
		outb(data[i], GETAC_EC2_DATA_PORT);
	}

out:
	mutex_unlock(&priv->lock);
	return ret;
}

static int getac_flash_led_set(struct getac_f110_priv *priv, u8 level,
			       u8 dur_div5, u8 mode)
{
	const u8 payload[3] = { level, dur_div5, mode };
	int ret;

	ret = getac_ec2_cascade_write(priv, GETAC_EC2_CMD_CASCADE,
				      GETAC_EC2_SUBCMD_FLASH, payload,
				      ARRAY_SIZE(payload));
	if (ret)
		dev_warn(priv->dev,
			 "EC2 flash LED write (lvl=%u dur=%u mode=%u) failed: %d\n",
			 level, dur_div5, mode, ret);
	return ret;
}

static int getac_rf_show_helper(struct device *dev, char *buf,
				u32 conn_mask, u32 on_mask)
{
	struct getac_f110_priv *priv = dev_get_drvdata(dev);
	u32 status = 0;
	int ret;

	ret = getac_acpi_get_u32(priv, MTC_GET_RF_STATUS, &status);
	if (ret)
		return ret;
	if (!(status & conn_mask))
		return -ENODEV;

	return sysfs_emit(buf, "%u\n", !!(status & on_mask));
}

static int getac_rf_store_helper(struct device *dev, const char *buf, size_t count,
				 u32 conn_mask, u32 set_mask)
{
	struct getac_f110_priv *priv = dev_get_drvdata(dev);
	u32 status = 0;
	u32 target;
	bool enable;
	int ret;

	ret = kstrtobool(buf, &enable);
	if (ret)
		return ret;

	ret = getac_acpi_get_u32(priv, MTC_GET_RF_STATUS, &status);
	if (ret)
		return ret;
	if (!(status & conn_mask))
		return -ENODEV;

	/* Exact GuDrvi.dll transform: (status & 0xF0F0) >> 4, then toggle set_mask */
	target = (status & 0xF0F0U) >> 4;
	if (enable)
		target |= set_mask;
	else
		target &= ~set_mask;

	ret = getac_acpi_set_u32(priv, MTC_SET_RF_STATUS, target);
	return ret ? ret : (int)count;
}

static int getac_bool_show_helper(struct device *dev, char *buf, const char *method)
{
	struct getac_f110_priv *priv = dev_get_drvdata(dev);
	u32 val = 0;
	int ret;

	ret = getac_acpi_get_u32(priv, method, &val);
	if (ret)
		return ret;
	return sysfs_emit(buf, "%u\n", val);
}

static int getac_bool_store_helper(struct device *dev, const char *buf, size_t count,
				   const char *method)
{
	struct getac_f110_priv *priv = dev_get_drvdata(dev);
	bool enable;
	int ret;

	ret = kstrtobool(buf, &enable);
	if (ret)
		return ret;

	ret = getac_acpi_set_u32(priv, method, enable ? 1U : 0U);
	return ret ? ret : (int)count;
}

/* Read-only attributes */
static ssize_t features_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct getac_f110_priv *priv = dev_get_drvdata(dev);
	u32 val = 0;
	int ret = getac_acpi_get_u32(priv, MTC_GET_FEATURES, &val);

	return ret ? ret : sysfs_emit(buf, "0x%08x\n", val);
}
static DEVICE_ATTR_RO(features);

static ssize_t rf_status_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct getac_f110_priv *priv = dev_get_drvdata(dev);
	u32 val = 0;
	int ret = getac_acpi_get_u32(priv, MTC_GET_RF_STATUS, &val);

	return ret ? ret : sysfs_emit(buf, "0x%04x\n", val);
}
static DEVICE_ATTR_RO(rf_status);

static ssize_t rf_switch_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return getac_bool_show_helper(dev, buf, MTC_GET_RF_SWITCH);
}
static DEVICE_ATTR_RO(rf_switch);

static ssize_t dock_state_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return getac_bool_show_helper(dev, buf, MTC_GET_DOCK);
}
static DEVICE_ATTR_RO(dock_state);

static ssize_t slate_mode_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return getac_bool_show_helper(dev, buf, MTC_GET_SLATE);
}
static DEVICE_ATTR_RO(slate_mode);

static ssize_t backlight_steps_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return getac_bool_show_helper(dev, buf, MTC_GET_BL_STEPS);
}
static DEVICE_ATTR_RO(backlight_steps);

/* Read-write RF power controls */
#define DEFINE_GETAC_RF_ATTR(_name, _conn, _on, _set) \
static ssize_t _name##_show(struct device *dev, struct device_attribute *attr, char *buf) \
{ return getac_rf_show_helper(dev, buf, _conn, _on); } \
static ssize_t _name##_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count) \
{ return getac_rf_store_helper(dev, buf, count, _conn, _set); } \
static DEVICE_ATTR_RW(_name)

DEFINE_GETAC_RF_ATTR(wlan_power, RF_CONN_WLAN, RF_ON_WLAN, RF_SET_WLAN);
DEFINE_GETAC_RF_ATTR(bt_power,   RF_CONN_BT,   RF_ON_BT,   RF_SET_BT);
DEFINE_GETAC_RF_ATTR(gps_power,  RF_CONN_GPS,  RF_ON_GPS,  RF_SET_GPS);
DEFINE_GETAC_RF_ATTR(nfc_power,  RF_CONN_NFC,  RF_ON_NFC,  RF_SET_NFC);
DEFINE_GETAC_RF_ATTR(wwan_power, RF_CONN_WWAN, RF_ON_WWAN, RF_SET_WWAN);

/* Read-write platform controls */
static ssize_t sunlight_mode_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return getac_bool_show_helper(dev, buf, MTC_GET_SUNLIGHT);
}
static ssize_t sunlight_mode_store(struct device *dev, struct device_attribute *attr,
				   const char *buf, size_t count)
{
	return getac_bool_store_helper(dev, buf, count, MTC_SET_SUNLIGHT);
}
static DEVICE_ATTR_RW(sunlight_mode);

static ssize_t light_sensor_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return getac_bool_show_helper(dev, buf, MTC_GET_LIGHT_SENSOR);
}
static ssize_t light_sensor_store(struct device *dev, struct device_attribute *attr,
				  const char *buf, size_t count)
{
	return getac_bool_store_helper(dev, buf, count, MTC_SET_LIGHT_SENSOR);
}
static DEVICE_ATTR_RW(light_sensor);

static ssize_t eco_mode_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return getac_bool_show_helper(dev, buf, MTC_GET_ECO);
}
static ssize_t eco_mode_store(struct device *dev, struct device_attribute *attr,
			      const char *buf, size_t count)
{
	return getac_bool_store_helper(dev, buf, count, MTC_SET_ECO);
}
static DEVICE_ATTR_RW(eco_mode);

static ssize_t blackout_mode_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct getac_f110_priv *priv = dev_get_drvdata(dev);
	u32 val = 0;
	int ret = getac_acpi_get_u32(priv, MTC_GET_DIMMER, &val);
	bool on;

	if (ret)
		return ret;
	on = (val & DIMMER_ACTIVE_MASK) && ((val & 0xFF00U) == DIMMER_MODE_BLACKOUT);
	return sysfs_emit(buf, "%u\n", on ? 1U : 0U);
}
static ssize_t blackout_mode_store(struct device *dev, struct device_attribute *attr,
				   const char *buf, size_t count)
{
	struct getac_f110_priv *priv = dev_get_drvdata(dev);
	u32 cur = 0, next;
	bool enable;
	int ret;

	ret = kstrtobool(buf, &enable);
	if (ret)
		return ret;

	ret = getac_acpi_get_u32(priv, MTC_GET_DIMMER, &cur);
	if (ret)
		return ret;

	/* Preserve high byte mode (default 0x0100 = Blackout) */
	next = (cur & 0xFF00U) ? (cur & 0xFF00U) : DIMMER_MODE_BLACKOUT;
	if (enable)
		next |= 1U;

	ret = getac_acpi_set_u32(priv, MTC_SET_DIMMER, next);
	return ret ? ret : (int)count;
}
static DEVICE_ATTR_RW(blackout_mode);

static ssize_t touchscreen_power_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return getac_bool_show_helper(dev, buf, MTC_GET_TOUCHSCREEN);
}
static ssize_t touchscreen_power_store(struct device *dev, struct device_attribute *attr,
				       const char *buf, size_t count)
{
	return getac_bool_store_helper(dev, buf, count, MTC_SET_TOUCHSCREEN);
}
static DEVICE_ATTR_RW(touchscreen_power);

static ssize_t usb_powershare_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct getac_f110_priv *priv = dev_get_drvdata(dev);
	u32 val = 0;
	int ret = getac_acpi_get_u32(priv, MTC_GET_USB_CHARGING, &val);

	if (ret)
		return ret;
	return sysfs_emit(buf, "%u\n", !!(val & USB_CHARGING_ON_BIT));
}
static ssize_t usb_powershare_store(struct device *dev, struct device_attribute *attr,
				    const char *buf, size_t count)
{
	struct getac_f110_priv *priv = dev_get_drvdata(dev);
	u32 cur = 0, next;
	bool enable;
	int ret;

	ret = kstrtobool(buf, &enable);
	if (ret)
		return ret;

	ret = getac_acpi_get_u32(priv, MTC_GET_USB_CHARGING, &cur);
	if (ret)
		return ret;

	next = cur & USB_CHARGING_PRESERVE_MASK;
	if (enable)
		next |= USB_CHARGING_ON_BIT;

	ret = getac_acpi_set_u32(priv, MTC_SET_USB_CHARGING, next);
	return ret ? ret : (int)count;
}
static DEVICE_ATTR_RW(usb_powershare);

static ssize_t flash_led_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct getac_f110_priv *priv = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%u\n", priv->flash_led_level);
}
static ssize_t flash_led_store(struct device *dev, struct device_attribute *attr,
			       const char *buf, size_t count)
{
	struct getac_f110_priv *priv = dev_get_drvdata(dev);
	unsigned int val = 0;
	int ret;

	ret = kstrtouint(buf, 0, &val);
	if (ret)
		return ret;

	if (val > GETAC_FLASH_MAX_LEVEL)
		val = GETAC_FLASH_MAX_LEVEL;

	ret = getac_flash_led_set(priv, (u8)val, 0, GETAC_FLASH_MODE_TORCH);
	if (ret)
		return ret;

	priv->flash_led_level = (u8)val;
	return (ssize_t)count;
}
static DEVICE_ATTR_RW(flash_led);

static ssize_t flash_strobe_store(struct device *dev, struct device_attribute *attr,
				  const char *buf, size_t count)
{
	struct getac_f110_priv *priv = dev_get_drvdata(dev);
	unsigned int level = 0;
	unsigned int ms = 350;
	char tmp[32];
	int parsed;
	int ret;
	u8 dur;

	strscpy(tmp, buf, sizeof(tmp));
	parsed = sscanf(tmp, "%u %u", &level, &ms);
	if (parsed < 1)
		return -EINVAL;

	if (level == 0) {
		ret = getac_flash_led_set(priv, 0, 0, GETAC_FLASH_MODE_TORCH);
		if (ret)
			return ret;
		priv->flash_led_level = 0;
		return (ssize_t)count;
	}

	if (level > GETAC_FLASH_MAX_LEVEL)
		level = GETAC_FLASH_MAX_LEVEL;
	ms = clamp_t(unsigned int, ms, 5U, 400U);
	dur = (u8)clamp_t(unsigned int, ms / 5U, 1U, 80U);

	ret = getac_flash_led_set(priv, (u8)level, dur, GETAC_FLASH_MODE_STROBE);
	if (ret)
		return ret;

	priv->flash_led_level = 0;
	return (ssize_t)count;
}
static DEVICE_ATTR_WO(flash_strobe);

static struct attribute *getac_f110_attrs[] = {
	&dev_attr_features.attr,
	&dev_attr_rf_status.attr,
	&dev_attr_rf_switch.attr,
	&dev_attr_dock_state.attr,
	&dev_attr_slate_mode.attr,
	&dev_attr_backlight_steps.attr,
	&dev_attr_wlan_power.attr,
	&dev_attr_bt_power.attr,
	&dev_attr_gps_power.attr,
	&dev_attr_nfc_power.attr,
	&dev_attr_wwan_power.attr,
	&dev_attr_sunlight_mode.attr,
	&dev_attr_light_sensor.attr,
	&dev_attr_eco_mode.attr,
	&dev_attr_blackout_mode.attr,
	&dev_attr_touchscreen_power.attr,
	&dev_attr_usb_powershare.attr,
	&dev_attr_flash_led.attr,
	&dev_attr_flash_strobe.attr,
	NULL,
};
ATTRIBUTE_GROUPS(getac_f110);

static void getac_report_key(struct input_dev *input, unsigned int keycode)
{
	input_report_key(input, keycode, 1);
	input_sync(input);
	input_report_key(input, keycode, 0);
	input_sync(input);
}

static void getac_acpi_notify(acpi_handle handle, u32 event, void *data)
{
	struct getac_f110_priv *priv = data;

	(void)handle;

	switch (event) {
	case 0x80: /* Extra button short */
	case 0x98:
		getac_report_key(priv->input, KEY_PROG1);
		break;
	case 0xB0: /* 3-dot button long (_Q83 = 0xC2) */
	case 0x99:
	case 0xC2:
		getac_report_key(priv->input, KEY_PROG2);
		break;
	case 0x8C: /* 3-dot button short (_Q70 = 0x96) */
	case 0x96:
		getac_report_key(priv->input, KEY_PROG3);
		break;
	case 0xBC: /* Bezel P1 (_Q71 = 0x97) */
	case 0x97:
		getac_report_key(priv->input, KEY_PROG4);
		break;
	case 0x82: /* P3 WinKey short */
		getac_report_key(priv->input, KEY_LEFTMETA);
		break;
	case 0xB2: /* P3 WinKey long */
		getac_report_key(priv->input, KEY_ROTATE_DISPLAY);
		break;
	case 0x84: /* P4 Volume Up short */
	case 0xB4: /* P4 Volume Up long */
		getac_report_key(priv->input, KEY_VOLUMEUP);
		break;
	case 0x8A: /* P5 Volume Down short */
	case 0xBA: /* P5 Volume Down long */
		getac_report_key(priv->input, KEY_VOLUMEDOWN);
		break;
	default:
		dev_info(priv->dev, "unhandled ACPI notify event: 0x%02x\n", event);
		break;
	}
}

static const unsigned int getac_keymap[] = {
	KEY_PROG1,
	KEY_PROG2,
	KEY_PROG3,
	KEY_PROG4,
	KEY_LEFTMETA,
	KEY_ROTATE_DISPLAY,
	KEY_VOLUMEUP,
	KEY_VOLUMEDOWN,
};

static int getac_f110_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct getac_f110_priv *priv;
	acpi_status status;
	size_t i;
	int ret;

	priv = devm_kzalloc(dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	priv->dev = dev;
	priv->handle = ACPI_HANDLE(dev);
	if (!priv->handle)
		return -ENODEV;

	mutex_init(&priv->lock);
	platform_set_drvdata(pdev, priv);

	/* Notify BIOS/EC that OS platform driver is connected */
	ret = getac_acpi_set_u32(priv, MTC_SET_APP_CONNECT, 1);
	if (ret)
		dev_warn(dev, "MFFF(1) failed (%d); continuing anyway\n", ret);

	priv->input = devm_input_allocate_device(dev);
	if (!priv->input)
		return -ENOMEM;

	priv->input->name = "Getac F110G4 Platform Buttons";
	priv->input->phys = "getac_f110/input0";
	priv->input->id.bustype = BUS_HOST;
	priv->input->dev.parent = dev;

	for (i = 0; i < ARRAY_SIZE(getac_keymap); i++)
		input_set_capability(priv->input, EV_KEY, getac_keymap[i]);

	ret = input_register_device(priv->input);
	if (ret)
		return ret;

	status = acpi_install_notify_handler(priv->handle, ACPI_DEVICE_NOTIFY,
					     getac_acpi_notify, priv);
	if (ACPI_FAILURE(status)) {
		dev_err(dev, "failed to install ACPI notify handler: %s\n",
			acpi_format_exception(status));
		return -EIO;
	}

	dev_info(dev, "Getac F110G4 MTC0303 platform driver loaded\n");
	return 0;
}

static void getac_f110_remove_common(struct platform_device *pdev)
{
	struct getac_f110_priv *priv = platform_get_drvdata(pdev);

	if (!priv)
		return;
	if (priv->flash_led_level) {
		getac_flash_led_set(priv, 0, 0, GETAC_FLASH_MODE_TORCH);
		priv->flash_led_level = 0;
	}
	acpi_remove_notify_handler(priv->handle, ACPI_DEVICE_NOTIFY,
				   getac_acpi_notify);
	getac_acpi_set_u32(priv, MTC_SET_APP_CONNECT, 0);
}

#if LINUX_VERSION_CODE < KERNEL_VERSION(6, 11, 0)
static int getac_f110_remove(struct platform_device *pdev)
{
	getac_f110_remove_common(pdev);
	return 0;
}
#else
static void getac_f110_remove(struct platform_device *pdev)
{
	getac_f110_remove_common(pdev);
}
#endif

static int getac_f110_suspend(struct device *dev)
{
	struct getac_f110_priv *priv = dev_get_drvdata(dev);

	if (priv) {
		if (priv->flash_led_level) {
			getac_flash_led_set(priv, 0, 0, GETAC_FLASH_MODE_TORCH);
			priv->flash_led_level = 0;
		}
		getac_acpi_set_u32(priv, MTC_SET_APP_CONNECT, 0);
	}
	return 0;
}

static int getac_f110_resume(struct device *dev)
{
	struct getac_f110_priv *priv = dev_get_drvdata(dev);

	if (priv)
		getac_acpi_set_u32(priv, MTC_SET_APP_CONNECT, 1);
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(getac_f110_pm_ops,
				getac_f110_suspend, getac_f110_resume);

static const struct acpi_device_id getac_acpi_ids[] = {
	{ "MTC0303", 0 },
	{ "", 0 },
};
MODULE_DEVICE_TABLE(acpi, getac_acpi_ids);

static struct platform_driver getac_f110_driver = {
	.probe = getac_f110_probe,
	.remove = getac_f110_remove,
	.driver = {
		.name = GETAC_F110_DRV_NAME,
		.acpi_match_table = getac_acpi_ids,
		.dev_groups = getac_f110_groups,
		.pm = pm_sleep_ptr(&getac_f110_pm_ops),
	},
};

module_platform_driver(getac_f110_driver);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Getac F110G4 Linux Port");
MODULE_DESCRIPTION("Platform driver for Getac F110G4 (ACPI\\MTC0303) controls and bezel buttons");
MODULE_VERSION("1.0.0");
