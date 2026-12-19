# SPDX-License-Identifier: GPL-2.0-only
export WLAN_PLATFORM_ROOT := $(abspath $(srctree)/$(src))/wlan/platform
export WLAN_ROOT := $(abspath $(srctree)/$(src))/wlan/qcacld-3.0
export WLAN_COMMON_ROOT := cmn
export WLAN_COMMON_INC := $(WLAN_ROOT)/cmn
export WLAN_FW_API := $(abspath $(srctree)/$(src))/wlan/fw-api
export WLAN_PLATFORM_INC := $(WLAN_PLATFORM_ROOT)/inc
export MODNAME := wlan
export CONFIG_QCA_CLD_WLAN := m
export CONFIG_WLAN_CTRL_NAME := wlan

obj-$(CONFIG_QCOM_CNSS_WLAN) += wlan/platform/ wlan/qcacld-3.0/
