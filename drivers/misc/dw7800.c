// SPDX-License-Identifier: GPL-2.0-only
/*
 * Dongwoon DW7800 haptic driver.
 *
 * The DW7800 plays 8-bit signed samples at 8 kHz from an internal FIFO.
 * Userspace streams them through the TouchSense /dev/tspdrv interface.
 */

#include <linux/delay.h>
#include <linux/fs.h>
#include <linux/i2c.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/pm_wakeup.h>
#include <linux/property.h>
#include <linux/uaccess.h>
#include <uapi/linux/tspdrv.h>

#define DW7800_INFO		0x00
#define DW7800_FIFO_LEVEL	0x03
#define DW7800_DATA		0x04
#define DW7800_SWRESET		0x05
#define DW7800_TIMING		0x06
#define DW7800_LDO		0x07
#define DW7800_HWRESET		0x08

#define DW7800_INFO_ID		0xf8
#define DW7800_TIMING_10MS_8KHZ	0x20
#define DW7800_LDO_3V0		0x09

#define DW7800_FIFO_TARGET	80
#define DW7800_FIFO_POLLS	20
#define DW7800_POLL_US		5000
#define DW7800_IDLE_MS		50
#define DW7800_QUIET_SAMPLES	40

struct dw7800 {
	struct i2c_client *client;
	struct miscdevice misc;
	struct mutex lock;
	struct wakeup_source *ws;
};

static void dw7800_wait_fifo(struct dw7800 *dw)
{
	int i, level;

	for (i = 0; i < DW7800_FIFO_POLLS; i++) {
		level = i2c_smbus_read_byte_data(dw->client, DW7800_FIFO_LEVEL);
		if (level >= 0 && level <= DW7800_FIFO_TARGET)
			return;
		usleep_range(DW7800_POLL_US, DW7800_POLL_US + 500);
	}
}

static int dw7800_send(struct dw7800 *dw, const u8 *samples, size_t count)
{
	size_t len;
	int ret;

	for (; count; count -= len, samples += len) {
		len = min_t(size_t, count, I2C_SMBUS_BLOCK_MAX - 1);
		ret = i2c_smbus_write_i2c_block_data(dw->client, DW7800_DATA,
						     len, samples);
		if (ret)
			return ret;
	}

	return 0;
}

static ssize_t dw7800_write(struct file *file, const char __user *ubuf,
			    size_t count, loff_t *ppos)
{
	struct dw7800 *dw = container_of(file->private_data, struct dw7800, misc);
	static const u8 quiet[DW7800_QUIET_SAMPLES];
	u8 buf[SPI_HEADER_SIZE + VIBE_OUTPUT_SAMPLE_SIZE];
	const u8 *samples = buf + SPI_HEADER_SIZE;
	size_t n;
	int ret;

	if (count < SPI_HEADER_SIZE || count > sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, count))
		return -EFAULT;

	n = min_t(size_t, buf[2], count - SPI_HEADER_SIZE);
	/* an empty packet keeps the FIFO from running dry between effects */
	if (buf[0] || !n) {
		samples = quiet;
		n = sizeof(quiet);
	}

	mutex_lock(&dw->lock);
	pm_wakeup_ws_event(dw->ws, DW7800_IDLE_MS, true);
	dw7800_wait_fifo(dw);
	ret = dw7800_send(dw, samples, n);
	mutex_unlock(&dw->lock);

	return ret ? ret : count;
}

static long dw7800_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct dw7800 *dw = container_of(file->private_data, struct dw7800, misc);

	switch (cmd) {
	case TSPDRV_SET_MAGIC_NUMBER:
	case TSPDRV_ENABLE_AMP:
	case TSPDRV_SET_DEVICE_PARAMETER:
		return 0;
	case TSPDRV_DISABLE_AMP:
		__pm_relax(dw->ws);
		return 0;
	case TSPDRV_GET_NUM_ACTUATORS:
		return 1;
	default:
		return -ENOTTY;
	}
}

static int dw7800_release(struct inode *inode, struct file *file)
{
	struct dw7800 *dw = container_of(file->private_data, struct dw7800, misc);

	__pm_relax(dw->ws);
	return 0;
}

static const struct file_operations dw7800_fops = {
	.owner		= THIS_MODULE,
	.write		= dw7800_write,
	.unlocked_ioctl	= dw7800_ioctl,
	.compat_ioctl	= compat_ptr_ioctl,
	.release	= dw7800_release,
	.llseek		= noop_llseek,
};

static int dw7800_hw_init(struct i2c_client *client)
{
	u32 timing = DW7800_TIMING_10MS_8KHZ, ldo = DW7800_LDO_3V0;
	u8 seq[][2] = {
		{ DW7800_SWRESET, 0x01 },
		{ DW7800_TIMING, 0 },
		{ DW7800_LDO, 0 },
		{ DW7800_HWRESET, 0x00 },
	};
	int i, ret;

	device_property_read_u32(&client->dev, "dongwoon,timing", &timing);
	device_property_read_u32(&client->dev, "dongwoon,ldo", &ldo);
	if (timing > 0xff || ldo > 0xf)
		return -EINVAL;
	seq[1][1] = timing;
	seq[2][1] = ldo;

	ret = i2c_smbus_read_byte_data(client, DW7800_INFO);
	if (ret < 0)
		return ret;
	if (ret != DW7800_INFO_ID)
		dev_warn(&client->dev, "unexpected chip info 0x%02x\n", ret);

	for (i = 0; i < ARRAY_SIZE(seq); i++) {
		ret = i2c_smbus_write_byte_data(client, seq[i][0], seq[i][1]);
		if (ret)
			return ret;
		usleep_range(1000, 1100);
	}

	return 0;
}

static void dw7800_wakeup_unregister(void *ws)
{
	wakeup_source_unregister(ws);
}

static void dw7800_misc_deregister(void *misc)
{
	misc_deregister(misc);
}

static int dw7800_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct dw7800 *dw;
	int ret;

	ret = dw7800_hw_init(client);
	if (ret)
		return dev_err_probe(dev, ret, "chip init failed\n");

	dw = devm_kzalloc(dev, sizeof(*dw), GFP_KERNEL);
	if (!dw)
		return -ENOMEM;

	dw->client = client;
	mutex_init(&dw->lock);

	dw->ws = wakeup_source_register(dev, "tspdrv");
	if (!dw->ws)
		return -ENOMEM;
	ret = devm_add_action_or_reset(dev, dw7800_wakeup_unregister, dw->ws);
	if (ret)
		return ret;

	dw->misc.minor = MISC_DYNAMIC_MINOR;
	dw->misc.name = "tspdrv";
	dw->misc.fops = &dw7800_fops;
	dw->misc.parent = dev;

	ret = misc_register(&dw->misc);
	if (ret)
		return ret;

	return devm_add_action_or_reset(dev, dw7800_misc_deregister, &dw->misc);
}

static const struct of_device_id dw7800_of_match[] = {
	{ .compatible = "dongwoon,dw7800" },
	{ }
};
MODULE_DEVICE_TABLE(of, dw7800_of_match);

static struct i2c_driver dw7800_driver = {
	.driver = {
		.name = "dw7800",
		.of_match_table = dw7800_of_match,
	},
	.probe_new = dw7800_probe,
};
module_i2c_driver(dw7800_driver);

MODULE_DESCRIPTION("Dongwoon DW7800 haptic driver");
MODULE_LICENSE("GPL");
