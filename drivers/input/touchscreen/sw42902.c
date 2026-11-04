// SPDX-License-Identifier: GPL-2.0-only
/*
 * Silicon Works SW42902 touchscreen controller (I2C).
 *
 * Registers are 32 bits wide and addressed in 32-bit words. A transfer
 * starts with a two-byte header: flags and address bits 11:8, then address
 * bits 7:0.
 */

#include <linux/bits.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/input.h>
#include <linux/input/mt.h>
#include <linux/input/touchscreen.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/property.h>
#include <linux/soc/qcom/panel_event_notifier.h>
#include <linux/workqueue.h>
#include <asm/unaligned.h>
#include <drm/drm_panel.h>

#define SW42902_RD		0x00
#define SW42902_RD_BURST	0x20
#define SW42902_WR		0x40
#define SW42902_WR_BURST	0x60

#define SW42902_BUS_TEST	0x024
#define SW42902_REPORT		0x600
#define SW42902_CHIP_INFO	0x642
#define SW42902_DEVICE_CTL	0xc00
#define SW42902_INTERRUPT_CTL	0xc01
#define SW42902_DRIVING_CTL	0xc03
#define SW42902_SERIAL_SPI_EN	0xfe4

#define SW42902_DRIVE_STOP	0x0004
#define SW42902_DRIVE_U3	0x8303

/* ic_status and tc_status bits that need a reset when they differ from normal */
#define SW42902_IC_NORMAL	0x00000006
#define SW42902_IC_RESET	0x00000028
#define SW42902_TC_NORMAL	0x005080e0
#define SW42902_TC_RESET	0x000006e0

#define SW42902_IRQ_TYPE(tc)	(((tc) >> 16) & 0xf)
#define SW42902_IRQ_REPORT	5

#define SW42902_MAX_CONTACTS	10
#define SW42902_PALM_ID		15
#define SW42902_EVENT_DOWN	1
#define SW42902_EVENT_MOVE	2

/* ic_status, tc_status, counts, 24 bytes of pen data, then 12 bytes per contact */
#define SW42902_HDR_SIZE	36
#define SW42902_CONTACT_SIZE	12
#define SW42902_REPORT_SIZE	(SW42902_HDR_SIZE + \
				 SW42902_MAX_CONTACTS * SW42902_CONTACT_SIZE)

#define SW42902_RESET_MS	90
#define SW42902_STOP_MS		30

struct sw42902 {
	struct i2c_client *client;
	struct input_dev *input;
	struct touchscreen_properties prop;
	struct gpio_desc *reset;
	struct gpio_desc *vdd;
	struct gpio_desc *vcl;
	struct drm_panel *panel;
	void *notifier;
	struct work_struct pm_work;
	struct mutex lock;
	bool want_on;
	bool need_reset;
	bool on;
	u32 drive_u3;
	u8 buf[SW42902_REPORT_SIZE];
};

static int sw42902_read(struct sw42902 *ts, u16 addr, void *data, u16 len)
{
	u8 hdr[2] = {
		(len > 4 ? SW42902_RD_BURST : SW42902_RD) | ((addr >> 8) & 0xf),
		addr & 0xff,
	};
	struct i2c_msg msg[] = {
		{ .addr = ts->client->addr, .len = sizeof(hdr), .buf = hdr },
		{ .addr = ts->client->addr, .flags = I2C_M_RD, .len = len, .buf = data },
	};
	int ret;

	ret = i2c_transfer(ts->client->adapter, msg, ARRAY_SIZE(msg));
	return ret == ARRAY_SIZE(msg) ? 0 : ret < 0 ? ret : -EIO;
}

static int sw42902_write(struct sw42902 *ts, u16 addr, u32 val)
{
	u8 buf[6] = { SW42902_WR | ((addr >> 8) & 0xf), addr & 0xff };
	int ret;

	put_unaligned_le32(val, buf + 2);
	ret = i2c_master_send(ts->client, buf, sizeof(buf));
	return ret == sizeof(buf) ? 0 : ret < 0 ? ret : -EIO;
}

static void sw42902_release_all(struct sw42902 *ts)
{
	int i;

	for (i = 0; i < SW42902_MAX_CONTACTS; i++) {
		input_mt_slot(ts->input, i);
		input_mt_report_slot_inactive(ts->input);
	}
	input_mt_sync_frame(ts->input);
	input_sync(ts->input);
}

static void sw42902_report(struct sw42902 *ts, int count)
{
	const u8 *c = ts->buf + SW42902_HDR_SIZE;
	u32 w0, w1, w2;
	int i, id;

	for (i = 0; i < count; i++, c += SW42902_CONTACT_SIZE) {
		w0 = get_unaligned_le32(c);
		w1 = get_unaligned_le32(c + 4);
		w2 = get_unaligned_le32(c + 8);

		id = w0 & 0x1f;
		if (id == SW42902_PALM_ID) {
			sw42902_release_all(ts);
			return;
		}
		if (id >= SW42902_MAX_CONTACTS)
			continue;
		if (((w0 >> 16) & 0x3) != SW42902_EVENT_DOWN &&
		    ((w0 >> 16) & 0x3) != SW42902_EVENT_MOVE)
			continue;

		input_mt_slot(ts->input, id);
		input_mt_report_slot_state(ts->input, MT_TOOL_FINGER, true);
		touchscreen_report_pos(ts->input, &ts->prop,
				       w0 >> 18, w1 & 0x3fff, true);
		input_report_abs(ts->input, ABS_MT_PRESSURE, (w1 >> 14) & 0xff);
		input_report_abs(ts->input, ABS_MT_TOUCH_MAJOR, (w2 >> 4) & 0x3fff);
		input_report_abs(ts->input, ABS_MT_TOUCH_MINOR, w2 >> 18);
	}

	input_mt_sync_frame(ts->input);
	input_sync(ts->input);
}

static irqreturn_t sw42902_irq(int irq, void *data)
{
	struct sw42902 *ts = data;
	u32 ic, tc, counts;
	int count, ret;

	ret = sw42902_read(ts, SW42902_REPORT, ts->buf,
			   SW42902_HDR_SIZE + SW42902_CONTACT_SIZE);
	if (ret)
		return IRQ_HANDLED;

	ic = get_unaligned_le32(ts->buf);
	tc = get_unaligned_le32(ts->buf + 4);
	counts = get_unaligned_le32(ts->buf + 8);

	if (((ic ^ SW42902_IC_NORMAL) & SW42902_IC_RESET) ||
	    ((tc ^ SW42902_TC_NORMAL) & SW42902_TC_RESET)) {
		dev_warn(&ts->client->dev, "status %08x %08x, resetting\n", ic, tc);
		WRITE_ONCE(ts->need_reset, true);
		schedule_work(&ts->pm_work);
		return IRQ_HANDLED;
	}

	/* the low byte is the wakeup type, 0 while reporting contacts */
	if (SW42902_IRQ_TYPE(tc) != SW42902_IRQ_REPORT || (counts & 0xff))
		return IRQ_HANDLED;

	count = (counts >> 8) & 0x1f;
	if (count > SW42902_MAX_CONTACTS)
		return IRQ_HANDLED;

	if (count > 1) {
		ret = sw42902_read(ts, SW42902_REPORT +
				   (SW42902_HDR_SIZE + SW42902_CONTACT_SIZE) / 4,
				   ts->buf + SW42902_HDR_SIZE + SW42902_CONTACT_SIZE,
				   (count - 1) * SW42902_CONTACT_SIZE);
		if (ret)
			return IRQ_HANDLED;
	}

	sw42902_report(ts, count);
	return IRQ_HANDLED;
}

static int sw42902_drive(struct sw42902 *ts, u32 mode)
{
	int ret;

	ret = sw42902_write(ts, SW42902_DRIVING_CTL, SW42902_DRIVE_STOP);
	msleep(SW42902_STOP_MS);
	if (ret || mode == SW42902_DRIVE_STOP)
		return ret;

	return sw42902_write(ts, SW42902_DRIVING_CTL, mode);
}

static int sw42902_start(struct sw42902 *ts)
{
	int ret;

	gpiod_set_value_cansleep(ts->reset, 1);
	usleep_range(1000, 1100);
	gpiod_set_value_cansleep(ts->reset, 0);
	msleep(SW42902_RESET_MS);

	ret = sw42902_write(ts, SW42902_SERIAL_SPI_EN, 0);
	if (!ret)
		ret = sw42902_write(ts, SW42902_DEVICE_CTL, 1);
	if (!ret)
		ret = sw42902_write(ts, SW42902_INTERRUPT_CTL, 1);
	if (!ret)
		ret = sw42902_drive(ts, ts->drive_u3);
	if (ret) {
		dev_err(&ts->client->dev, "init failed: %d\n", ret);
		gpiod_set_value_cansleep(ts->reset, 1);
		return ret;
	}

	enable_irq(ts->client->irq);
	return 0;
}

static void sw42902_stop(struct sw42902 *ts)
{
	disable_irq(ts->client->irq);
	sw42902_drive(ts, SW42902_DRIVE_STOP);
	gpiod_set_value_cansleep(ts->reset, 1);
	sw42902_release_all(ts);
}

static void sw42902_pm_work(struct work_struct *work)
{
	struct sw42902 *ts = container_of(work, struct sw42902, pm_work);
	bool want_on = READ_ONCE(ts->want_on);

	mutex_lock(&ts->lock);
	if (ts->on && (!want_on || READ_ONCE(ts->need_reset))) {
		sw42902_stop(ts);
		ts->on = false;
	}
	WRITE_ONCE(ts->need_reset, false);
	if (!ts->on && want_on)
		ts->on = !sw42902_start(ts);
	mutex_unlock(&ts->lock);
}

static void sw42902_panel_event(enum panel_event_notifier_tag tag,
				struct panel_event_notification *event,
				void *data)
{
	struct sw42902 *ts = data;

	switch (event->notif_type) {
	case DRM_PANEL_EVENT_UNBLANK:
		if (event->notif_data.early_trigger)
			return;
		WRITE_ONCE(ts->want_on, true);
		break;
	case DRM_PANEL_EVENT_BLANK:
	case DRM_PANEL_EVENT_BLANK_LP:
		if (!event->notif_data.early_trigger)
			return;
		WRITE_ONCE(ts->want_on, false);
		break;
	default:
		return;
	}

	schedule_work(&ts->pm_work);
}

static int sw42902_find_panel(struct sw42902 *ts)
{
	struct device_node *np;

	np = of_parse_phandle(ts->client->dev.of_node, "panel", 0);
	if (!np)
		return 0;

	ts->panel = of_drm_find_panel(np);
	of_node_put(np);
	return PTR_ERR_OR_ZERO(ts->panel);
}

static void sw42902_cleanup(void *data)
{
	struct sw42902 *ts = data;

	if (!IS_ERR_OR_NULL(ts->notifier))
		panel_event_notifier_unregister(ts->notifier);
	cancel_work_sync(&ts->pm_work);
}

static int sw42902_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct sw42902 *ts;
	__le32 val;
	int ret;

	ts = devm_kzalloc(dev, sizeof(*ts), GFP_KERNEL);
	if (!ts)
		return -ENOMEM;

	ts->client = client;
	ts->drive_u3 = SW42902_DRIVE_U3;
	device_property_read_u32(dev, "lg,drive-u3", &ts->drive_u3);
	mutex_init(&ts->lock);
	INIT_WORK(&ts->pm_work, sw42902_pm_work);

	ret = sw42902_find_panel(ts);
	if (ret)
		return dev_err_probe(dev, ret, "panel not found\n");

	ts->reset = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(ts->reset))
		return dev_err_probe(dev, PTR_ERR(ts->reset), "reset gpio\n");
	ts->vcl = devm_gpiod_get(dev, "vcl", GPIOD_OUT_HIGH);
	if (IS_ERR(ts->vcl))
		return dev_err_probe(dev, PTR_ERR(ts->vcl), "vcl gpio\n");
	usleep_range(1000, 1100);
	ts->vdd = devm_gpiod_get(dev, "vdd", GPIOD_OUT_HIGH);
	if (IS_ERR(ts->vdd))
		return dev_err_probe(dev, PTR_ERR(ts->vdd), "vdd gpio\n");
	usleep_range(10000, 11000);
	gpiod_set_value_cansleep(ts->reset, 0);
	msleep(SW42902_RESET_MS);

	ret = sw42902_write(ts, SW42902_BUS_TEST, 0x5a5a5a5a);
	if (!ret)
		ret = sw42902_read(ts, SW42902_BUS_TEST, &val, sizeof(val));
	if (!ret && le32_to_cpu(val) != 0x5a5a5a5a)
		ret = -ENODEV;
	if (ret)
		return dev_err_probe(dev, ret, "bus test failed\n");

	if (!sw42902_read(ts, SW42902_CHIP_INFO, &val, sizeof(val)))
		dev_info(dev, "firmware version %08x\n",
			 le32_to_cpu(val));

	ts->input = devm_input_allocate_device(dev);
	if (!ts->input)
		return -ENOMEM;

	ts->input->name = "sw42902";
	ts->input->id.bustype = BUS_I2C;
	input_set_capability(ts->input, EV_ABS, ABS_MT_POSITION_X);
	input_set_capability(ts->input, EV_ABS, ABS_MT_POSITION_Y);
	input_set_abs_params(ts->input, ABS_MT_PRESSURE, 0, 255, 0, 0);
	touchscreen_parse_properties(ts->input, true, &ts->prop);
	if (!ts->prop.max_x || !ts->prop.max_y)
		return dev_err_probe(dev, -EINVAL, "touchscreen size missing\n");
	input_set_abs_params(ts->input, ABS_MT_TOUCH_MAJOR, 0, ts->prop.max_y, 0, 0);
	input_set_abs_params(ts->input, ABS_MT_TOUCH_MINOR, 0, ts->prop.max_y, 0, 0);

	ret = input_mt_init_slots(ts->input, SW42902_MAX_CONTACTS,
				  INPUT_MT_DIRECT | INPUT_MT_DROP_UNUSED);
	if (ret)
		return ret;

	ret = input_register_device(ts->input);
	if (ret)
		return ret;

	ret = devm_request_threaded_irq(dev, client->irq, NULL, sw42902_irq,
					IRQF_ONESHOT | IRQF_NO_AUTOEN,
					"sw42902", ts);
	if (ret)
		return ret;

	ret = devm_add_action_or_reset(dev, sw42902_cleanup, ts);
	if (ret)
		return ret;

	/* with a panel, start on the first unblank: the IC drives in step with it */
	if (ts->panel) {
		gpiod_set_value_cansleep(ts->reset, 1);
		ts->notifier = panel_event_notifier_register(PANEL_EVENT_NOTIFICATION_PRIMARY,
				PANEL_EVENT_NOTIFIER_CLIENT_PRIMARY_TOUCH,
				ts->panel, sw42902_panel_event, ts);
		if (IS_ERR(ts->notifier))
			return dev_err_probe(dev, PTR_ERR(ts->notifier),
					     "panel notifier\n");
		return 0;
	}

	WRITE_ONCE(ts->want_on, true);
	schedule_work(&ts->pm_work);
	return 0;
}

static const struct of_device_id sw42902_of_match[] = {
	{ .compatible = "lg,sw42902" },
	{ }
};
MODULE_DEVICE_TABLE(of, sw42902_of_match);

static struct i2c_driver sw42902_driver = {
	.driver = {
		.name = "sw42902",
		.of_match_table = sw42902_of_match,
	},
	.probe_new = sw42902_probe,
};
module_i2c_driver(sw42902_driver);

MODULE_DESCRIPTION("Silicon Works SW42902 touchscreen driver");
MODULE_LICENSE("GPL");
