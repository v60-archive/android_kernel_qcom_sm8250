# SPDX-License-Identifier: GPL-2.0-only
ssg := $(srctree)/$(src)/securemsm-kernel
ccflags-y += -I$(ssg) -I$(ssg)/linux -I$(ssg)/include/linux \
	     -I$(ssg)/include/uapi -I$(ssg)/include/uapi/linux
# the uapi headers announce their own deprecation; the vendor HALs still use them
ccflags-y += -Wno-\#pragma-messages

obj-$(CONFIG_QSEECOM) += qseecom_qti.o
qseecom_qti-y := securemsm-kernel/qseecom/qseecom.o
qseecom_qti-$(CONFIG_COMPAT) += securemsm-kernel/qseecom/qseecom_32bit_impl.o

obj-$(CONFIG_QCOM_SMCINVOKE) += smcinvoke_qti.o
smcinvoke_qti-y := securemsm-kernel/smcinvoke/compat/smcinvoke_kernel.o \
		   securemsm-kernel/smcinvoke/compat/smcinvoke.o \
		   securemsm-kernel/smcinvoke/compat/smci_kernel.o

obj-$(CONFIG_CRYPTO_DEV_QCEDEV) += qcedev_qti.o
qcedev_qti-y := securemsm-kernel/crypto-qti/qce50.o \
		securemsm-kernel/crypto-qti/qcedev.o \
		securemsm-kernel/crypto-qti/qcedev_smmu.o

obj-$(CONFIG_HW_RANDOM_MSM_LEGACY) += qrng_qti.o
qrng_qti-y := securemsm-kernel/qrng/msm_rng.o
