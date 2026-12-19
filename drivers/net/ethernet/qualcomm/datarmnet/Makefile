# SPDX-License-Identifier: GPL-2.0-only
export RMNET_LL_MHI := y
export RMNET_CTL_MHI := y

subdir-ccflags-y += -DRMNET_TRACE_INCLUDE_PATH=../../drivers/net/ethernet/qualcomm/datarmnet/core

obj-$(CONFIG_QCOM_DATARMNET) += core/ mem/
