// SPDX-License-Identifier: GPL-2.0-only

#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/idr.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/remoteproc.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/qcom_subsys_compat.h>

#define QCOM_SUBSYS_MAX	8

struct qcom_subsys {
	struct device dev;
	struct cdev cdev;
	struct device *char_dev;
	struct rproc *rproc;
	char name[32];
	char restart_level[16];
	int id;
};

static DEFINE_IDA(qcom_subsys_ida);
static dev_t qcom_subsys_devt;
static struct class *qcom_subsys_class;

#define to_qcom_subsys(d) container_of(d, struct qcom_subsys, dev)

static ssize_t name_show(struct device *dev, struct device_attribute *attr,
			 char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%s\n", to_qcom_subsys(dev)->name);
}
static DEVICE_ATTR_RO(name);

static ssize_t state_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct qcom_subsys *ss = to_qcom_subsys(dev);
	bool online = ss->rproc->state == RPROC_RUNNING ||
		      ss->rproc->state == RPROC_ATTACHED;

	return scnprintf(buf, PAGE_SIZE, "%s\n", online ? "ONLINE" : "OFFLINE");
}
static DEVICE_ATTR_RO(state);

static ssize_t crash_count_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "0\n");
}
static DEVICE_ATTR_RO(crash_count);

static ssize_t restart_level_show(struct device *dev,
				  struct device_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%s\n",
			 to_qcom_subsys(dev)->restart_level);
}

static ssize_t restart_level_store(struct device *dev,
				   struct device_attribute *attr,
				   const char *buf, size_t count)
{
	struct qcom_subsys *ss = to_qcom_subsys(dev);

	if (sysfs_streq(buf, "SYSTEM"))
		strscpy(ss->restart_level, "SYSTEM", sizeof(ss->restart_level));
	else if (sysfs_streq(buf, "RELATED"))
		strscpy(ss->restart_level, "RELATED", sizeof(ss->restart_level));
	else
		return -EPERM;
	return count;
}
static DEVICE_ATTR_RW(restart_level);

static ssize_t firmware_name_show(struct device *dev,
				  struct device_attribute *attr, char *buf)
{
	struct rproc *rproc = to_qcom_subsys(dev)->rproc;

	return scnprintf(buf, PAGE_SIZE, "%s\n",
			 rproc->firmware ? rproc->firmware : "");
}
static DEVICE_ATTR_RO(firmware_name);

static struct attribute *qcom_subsys_attrs[] = {
	&dev_attr_name.attr,
	&dev_attr_state.attr,
	&dev_attr_crash_count.attr,
	&dev_attr_restart_level.attr,
	&dev_attr_firmware_name.attr,
	NULL,
};
ATTRIBUTE_GROUPS(qcom_subsys);

static struct bus_type qcom_subsys_bus = {
	.name = "msm_subsys",
	.dev_groups = qcom_subsys_groups,
};

static int qcom_subsys_open(struct inode *inode, struct file *file)
{
	struct qcom_subsys *ss = container_of(inode->i_cdev,
						struct qcom_subsys, cdev);
	int ret;

	dev_info(&ss->dev, "%s: %s opens, booting %s\n", ss->name,
		 current->comm, dev_name(&ss->rproc->dev));
	ret = rproc_boot(ss->rproc);
	if (ret) {
		dev_err(&ss->dev, "%s: rproc_boot failed: %d\n", ss->name, ret);
		return ret;
	}
	file->private_data = ss;
	return 0;
}

static int qcom_subsys_release(struct inode *inode, struct file *file)
{
	struct qcom_subsys *ss = file->private_data;

	dev_info(&ss->dev, "%s: %s closes, shutting down\n", ss->name,
		 current->comm);
	rproc_shutdown(ss->rproc);
	return 0;
}

static const struct file_operations qcom_subsys_fops = {
	.owner = THIS_MODULE,
	.open = qcom_subsys_open,
	.release = qcom_subsys_release,
};

static void qcom_subsys_dev_release(struct device *dev)
{
	struct qcom_subsys *ss = to_qcom_subsys(dev);

	ida_free(&qcom_subsys_ida, ss->id);
	kfree(ss);
}

int qcom_subsys_compat_add(struct rproc *rproc, const char *name)
{
	struct qcom_subsys *ss;
	dev_t devt;
	int ret;

	if (!qcom_subsys_class)
		return -EPROBE_DEFER;

	ss = kzalloc(sizeof(*ss), GFP_KERNEL);
	if (!ss)
		return -ENOMEM;

	ss->id = ida_alloc_max(&qcom_subsys_ida, QCOM_SUBSYS_MAX - 1,
			       GFP_KERNEL);
	if (ss->id < 0) {
		ret = ss->id;
		kfree(ss);
		return ret;
	}
	ss->rproc = rproc;
	strscpy(ss->name, name, sizeof(ss->name));
	strscpy(ss->restart_level, "RELATED", sizeof(ss->restart_level));

	ss->dev.bus = &qcom_subsys_bus;
	ss->dev.parent = &rproc->dev;
	ss->dev.release = qcom_subsys_dev_release;
	dev_set_name(&ss->dev, "subsys%d", ss->id);
	ret = device_register(&ss->dev);
	if (ret) {
		put_device(&ss->dev);
		return ret;
	}

	devt = MKDEV(MAJOR(qcom_subsys_devt), ss->id);
	cdev_init(&ss->cdev, &qcom_subsys_fops);
	ss->cdev.owner = THIS_MODULE;
	ret = cdev_add(&ss->cdev, devt, 1);
	if (ret)
		goto err_unregister;

	ss->char_dev = device_create(qcom_subsys_class, &ss->dev, devt, ss,
				     "subsys_%s", ss->name);
	if (IS_ERR(ss->char_dev)) {
		ret = PTR_ERR(ss->char_dev);
		goto err_cdev;
	}

	dev_info(&ss->dev, "%s -> %s, /dev/subsys_%s\n", ss->name,
		 dev_name(&rproc->dev), ss->name);
	return 0;

err_cdev:
	cdev_del(&ss->cdev);
err_unregister:
	device_unregister(&ss->dev);
	return ret;
}
EXPORT_SYMBOL(qcom_subsys_compat_add);

static int __init qcom_subsys_compat_init(void)
{
	int ret;

	ret = bus_register(&qcom_subsys_bus);
	if (ret)
		return ret;

	ret = alloc_chrdev_region(&qcom_subsys_devt, 0, QCOM_SUBSYS_MAX,
				  "subsys");
	if (ret)
		goto err_bus;

	qcom_subsys_class = class_create(THIS_MODULE, "subsys");
	if (IS_ERR(qcom_subsys_class)) {
		ret = PTR_ERR(qcom_subsys_class);
		qcom_subsys_class = NULL;
		goto err_region;
	}
	return 0;

err_region:
	unregister_chrdev_region(qcom_subsys_devt, QCOM_SUBSYS_MAX);
err_bus:
	bus_unregister(&qcom_subsys_bus);
	return ret;
}
postcore_initcall(qcom_subsys_compat_init);

MODULE_DESCRIPTION("msm-4.19 subsystem-restart userspace ABI on remoteproc");
MODULE_LICENSE("GPL");
