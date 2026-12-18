# SPDX-License-Identifier: GPL-2.0-only
dsp := $(abspath $(srctree)/$(src))/dsp-kernel
ccflags-y += -I$(dsp)/include/linux -I$(dsp)/include/uapi \
	     -DDSP_TRACE_INCLUDE_PATH=$(dsp)/dsp

obj-$(CONFIG_MSM_ADSPRPC) += frpc_adsprpc.o
frpc_adsprpc-y := dsp-kernel/dsp/adsprpc.o dsp-kernel/dsp/adsprpc_rpmsg.o
frpc_adsprpc-$(CONFIG_COMPAT) += dsp-kernel/dsp/adsprpc_compat.o

obj-$(CONFIG_MSM_CDSP_LOADER) += cdsp_loader.o
cdsp_loader-y := dsp-kernel/dsp/cdsp-loader.o
