# SPDX-License-Identifier: GPL-2.0-only
export AUDIO_ROOT := $(abspath $(srctree)/$(src))/audio-kernel-elite
export MODNAME := audio

subdir-ccflags-y += -I$(AUDIO_ROOT)/include/uapi -I$(srctree)/$(src)/include \
	-I$(srctree)/drivers/pinctrl

aud := audio-kernel-elite
obj-$(CONFIG_QCOM_ELITE_AUDIO) += $(aud)/soc/ $(aud)/dsp/ \
	$(aud)/ipc/ $(aud)/asoc/ $(aud)/asoc/codecs/ \
	$(aud)/asoc/codecs/bolero/ $(aud)/asoc/codecs/wcd938x/
