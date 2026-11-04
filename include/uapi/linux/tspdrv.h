/* SPDX-License-Identifier: GPL-2.0-only WITH Linux-syscall-note */
#ifndef _UAPI_LINUX_TSPDRV_H
#define _UAPI_LINUX_TSPDRV_H

#include <linux/ioctl.h>
#include <linux/types.h>

#define TSPDRV				"/dev/tspdrv"
#define TSPDRV_MAGIC_NUMBER		0x494D4D52

#define TSPDRV_IOCTL_GROUP		0x52
#define TSPDRV_SET_MAGIC_NUMBER		_IO(TSPDRV_IOCTL_GROUP, 2)
#define TSPDRV_ENABLE_AMP		_IO(TSPDRV_IOCTL_GROUP, 3)
#define TSPDRV_DISABLE_AMP		_IO(TSPDRV_IOCTL_GROUP, 4)
#define TSPDRV_GET_NUM_ACTUATORS	_IO(TSPDRV_IOCTL_GROUP, 5)
#define TSPDRV_SET_DEVICE_PARAMETER	_IO(TSPDRV_IOCTL_GROUP, 6)

#define VIBE_KP_CFG_FREQUENCY_PARAM1	85
#define VIBE_KP_CFG_FREQUENCY_PARAM2	86
#define VIBE_KP_CFG_FREQUENCY_PARAM3	87
#define VIBE_KP_CFG_FREQUENCY_PARAM4	88
#define VIBE_KP_CFG_FREQUENCY_PARAM5	89
#define VIBE_KP_CFG_FREQUENCY_PARAM6	90
#define VIBE_KP_CFG_UPDATE_RATE_MS	95

/* a write() is one packet: actuator index, bit depth (8), sample count, samples */
#define SPI_HEADER_SIZE			3
#define VIBE_OUTPUT_SAMPLE_SIZE		50

typedef struct {
	__s32 nDeviceIndex;
	__s32 nDeviceParamID;
	__s32 nDeviceParamValue;
} device_parameter;

#endif /* _UAPI_LINUX_TSPDRV_H */
