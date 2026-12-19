# SPDX-License-Identifier: GPL-2.0-only
ipa_trace_dir := ../../drivers/platform/msm/dataipa/msm
subdir-ccflags-y += -DGSI_TRACE_INCLUDE_PATH=$(ipa_trace_dir)/gsi \
		    -DIPA_TRACE_INCLUDE_PATH=$(ipa_trace_dir)/ipa/ipa_v3 \
		    -DNCM_TRACE_INCLUDE_PATH=$(ipa_trace_dir)/ipa/ipa_clients \
		    -DRNDIS_TRACE_INCLUDE_PATH=$(ipa_trace_dir)/ipa/ipa_clients

obj-$(CONFIG_IPA3) += msm/
