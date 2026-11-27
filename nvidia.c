/*
 * NVIDIA GPU driver (open-gpu-kernel-modules 590.48.01) ioctl decoding.
 *
 * NVIDIA is a proprietary module, so strace has no ioctlent entries for it and
 * its encodings are deliberately non-uniform:
 *
 *   /dev/nvidiactl, /dev/nvidiaN, /dev/nvidia-uvm
 *     The request number carries no information without the target device.
 *     nv.c dispatches RM escapes on _IOC_NR(cmd) alone ("arg_cmd =
 *     _IOC_NR(cmd)", kernel-open/nvidia/nv.c) with NV_IOCTL_MAGIC == 'F';
 *     uvm.c switches on the bare command value because "UVM_IOCTL_BASE(i) i"
 *     leaves type and size at zero, so UVM requests are plain small integers
 *     that collide with unrelated type-0 requests such as FIBMAP.  Decoding
 *     has to branch on the fd's path, and for UVM the _IOC_SIZE bits are not
 *     an argument size at all.
 *
 *   /dev/nvidia-modeset
 *     A single entry point, _IOWR('m', 0, NvKmsIoctlParams), whose payload
 *     carries the real NVKMS command.
 *
 * Output contract: any symbolic name printed in the command-argument position
 * must evaluate in the trace converters.  Both look the name up in the
 * syzkaller target's constant map and abort the whole trace when it is absent
 * (trace2syz parser: "Failed to eval flag"; moonshine panics).  Names are
 * therefore limited to the commands modelled by
 * syzkaller/sys/linux/dev_nvidia.txt, whose spellings match nv_escape.h,
 * nv-ioctl-numbers.h, nv-ioctl-numa.h and uvm_ioctl.h; every other request
 * keeps the generic _IOC(...) rendering.  Both converter lexers strip C
 * comments, so supplementary detail goes there rather than in the token
 * stream.
 *
 * Struct layouts come from nv-ioctl.h, nv-ioctl-numa.h, uvm_ioctl.h and
 * nvkms-ioctl.h.  scripts/nvidia_abi_check.c is the oracle for their sizes and
 * for every request value; RM structs are printed only when the traced size
 * matches, so a size mismatch keeps the raw pointer instead of misparsing.
 *
 * The brace nesting has to mirror the description's struct nesting, because
 * evalFields()/Parse_StructType() bind printed fields by position and the
 * converters discard comments: a flat rendering of
 * nv_ioctl_nvos02_parameters_with_fd is read as {h_root, h_object_parent} and
 * the rest is dropped.  Requests whose description wraps a struct (the two
 * *_with_fd forms) are printed nested for that reason.
 */

#include "defs.h"

#include <sys/param.h>
#include <linux/ioctl.h>

#include "xlat/nv_esc_rm.h"
#include "xlat/uvm_ioctl.h"

#define NVKMS_IOCTL_MAGIC	'm'
#define NVKMS_IOCTL_CMD		0

/* Request numbers inside nv_esc_rm, keyed by _IOC_NR(). */
#define NV_ESC_NR_RM_ALLOC_MEMORY		0x27
#define NV_ESC_NR_RM_FREE			0x29
#define NV_ESC_NR_RM_CONTROL			0x2a
#define NV_ESC_NR_RM_ALLOC			0x2b
#define NV_ESC_NR_RM_MAP_MEMORY			0x4e
#define NV_ESC_NR_RM_UNMAP_MEMORY		0x4f
#define NV_ESC_NR_RM_SHARE			0x35
#define NV_ESC_NR_RM_UPDATE_DEVICE_MAPPING_INFO	0x5e
#define NV_ESC_NR_CARD_INFO			0xc8
#define NV_ESC_NR_REGISTER_FD			0xc9
#define NV_ESC_NR_ALLOC_OS_EVENT		0xce
#define NV_ESC_NR_FREE_OS_EVENT			0xcf
#define NV_ESC_NR_STATUS_CODE			0xd1
#define NV_ESC_NR_CHECK_VERSION_STR		0xd2
#define NV_ESC_NR_IOCTL_XFER_CMD		0xd3
#define NV_ESC_NR_ATTACH_GPUS_TO_FD		0xd4
#define NV_ESC_NR_QUERY_DEVICE_INTR		0xd5
#define NV_ESC_NR_SYS_PARAMS			0xd6
#define NV_ESC_NR_NUMA_INFO			0xd7
#define NV_ESC_NR_SET_NUMA_STATUS		0xd8
#define NV_ESC_NR_EXPORT_TO_DMABUF_FD		0xd9
#define NV_ESC_NR_WAIT_OPEN_COMPLETE		0xda

/* UVM command values (bare integers, no _IOC encoding). */
#define UVM_NR_CREATE_RANGE_GROUP		23
#define UVM_NR_DESTROY_RANGE_GROUP		24
#define UVM_NR_UNREGISTER_GPU_VASPACE		26
#define UVM_NR_UNREGISTER_CHANNEL		28
#define UVM_NR_SET_RANGE_GROUP			31
#define UVM_NR_MAP_EXTERNAL_ALLOCATION		33
#define UVM_NR_FREE				34
#define UVM_NR_PAGEABLE_MEM_ACCESS		39
#define UVM_NR_SET_PREFERRED_LOCATION		42
#define UVM_NR_UNSET_PREFERRED_LOCATION		43
#define UVM_NR_ENABLE_READ_DUPLICATION		44
#define UVM_NR_DISABLE_READ_DUPLICATION		45
#define UVM_NR_SET_ACCESSED_BY			46
#define UVM_NR_UNSET_ACCESSED_BY		47
#define UVM_NR_MIGRATE				51
#define UVM_NR_MIGRATE_RANGE_GROUP		53
#define UVM_NR_MAP_DYNAMIC_PARALLELISM_REGION	65
#define UVM_NR_UNMAP_EXTERNAL			66
#define UVM_NR_ALLOC_SEMAPHORE_POOL		68
#define UVM_NR_VALIDATE_VA_RANGE		72
#define UVM_NR_CREATE_EXTERNAL_RANGE		73
#define UVM_NR_MM_INITIALIZE			75
#define UVM_NR_INITIALIZE			0x30000001

/* RM_CONTROL sub-command values (src/common/sdk/nvidia/inc/ctrl/ctrl*.h). */
#define NV0000_CTRL_CMD_CLIENT_GET_ADDR_SPACE_TYPE		0x00000d01
#define NV906F_CTRL_GET_CLASS_ENGINEID				0x906f0101
#define NVC36F_CTRL_CMD_GPFIFO_GET_WORK_SUBMIT_TOKEN		0xc36f0108
#define NV0080_CTRL_CMD_FIFO_GET_CHANNELLIST			0x0080170d
#define NV2080_CTRL_CMD_GR_GET_CTX_BUFFER_SIZE			0x20801218

/* nv-ioctl.h */
struct nv_ioctl_register_fd {
	int32_t ctl_fd;
};

struct nv_ioctl_alloc_os_event {
	uint32_t hClient;
	uint32_t hDevice;
	uint32_t fd;
	uint32_t status;
};

/* nv-ioctl.h: nv_ioctl_free_os_event_t has the same layout. */
struct nv_ioctl_status_code {
	uint32_t domain;
	uint8_t bus;
	uint8_t slot;
	uint32_t status;
};

struct nv_ioctl_rm_api_version {
	uint32_t cmd;
	uint32_t reply;
	char versionString[64];
};

struct nv_ioctl_xfer {
	uint32_t cmd;
	uint32_t size;
	uint64_t ptr;
};

struct nv_ioctl_query_device_intr {
	uint32_t intrStatus;
	uint32_t status;
};

struct nv_ioctl_sys_params {
	uint64_t memblock_size;
};

struct nv_ioctl_set_numa_status {
	int32_t status;
};

struct nv_ioctl_wait_open_complete {
	int32_t rc;
	uint32_t adapterStatus;
};

struct nv_ioctl_export_to_dma_buf_fd {
	int32_t fd;
	uint32_t hClient;
	uint32_t totalObjects;
	uint32_t numObjects;
	uint32_t index;
	uint64_t totalSize;
	uint8_t mappingType;
	uint8_t bAllowMmap;
	uint32_t handles[128];
	uint64_t offsets[128];
	uint64_t sizes[128];
	uint32_t status;
};

struct nv_pci_info {
	uint32_t domain;
	uint8_t bus;
	uint8_t slot;
	uint8_t function;
	uint16_t vendor_id;
	uint16_t device_id;
};

struct nv_ioctl_card_info {
	uint32_t valid;
	struct nv_pci_info pci_info;
	uint32_t gpu_id;
	uint16_t interrupt_line;
	uint64_t reg_address;
	uint64_t reg_size;
	uint64_t fb_address;
	uint64_t fb_size;
	uint32_t minor_number;
	uint8_t dev_name[10];
};

/* nv-ioctl-numa.h: 64 addresses plus numEntries, 560 bytes. */
struct nv_offline_addresses {
	uint64_t addresses[64];
	uint32_t numEntries;
};

struct nv_ioctl_numa_info {
	int32_t nid;
	int32_t status;
	uint64_t memblock_size;
	uint64_t numa_mem_addr;
	uint64_t numa_mem_size;
	uint8_t use_auto_online;
	struct nv_offline_addresses offline_addresses;
};

/* nvos.h */
struct nvos00 {
	uint32_t hRoot;
	uint32_t hObjectParent;
	uint32_t hObjectOld;
	int32_t status;
};

/* nvos.h: NVOS34_PARAMETERS (NV_ESC_RM_UNMAP_MEMORY). */
struct nvos34 {
	uint32_t hClient;
	uint32_t hDevice;
	uint32_t hMemory;
	uint64_t pLinearAddress;
	int32_t status;
	uint32_t flags;
};

/* rs_access.h: RS_SHARE_POLICY. */
struct nvos57_share_policy {
	uint32_t target;
	uint32_t accessMask;
	uint16_t type;
	uint8_t action;
};

/* nvos.h: NVOS57_PARAMETERS (NV_ESC_RM_SHARE). */
struct nvos57 {
	uint32_t hClient;
	uint32_t hObject;
	struct nvos57_share_policy sharePolicy;
	int32_t status;
};

struct nvos02 {
	uint32_t hRoot;
	uint32_t hObjectParent;
	uint32_t hObjectNew;
	int32_t hClass;
	int32_t flags;
	uint64_t pMemory;
	uint64_t limit;
	int32_t status;
};

struct nvos33 {
	uint32_t hClient;
	uint32_t hDevice;
	uint32_t hMemory;
	uint64_t offset;
	uint64_t length;
	uint64_t pLinearAddress;
	int32_t status;
	uint32_t flags;
};

struct nvos54 {
	uint32_t hClient;
	uint32_t hObject;
	int32_t cmd;
	uint32_t flags;
	uint64_t params;
	uint32_t paramsSize;
	int32_t status;
};

/*
 * NVOS54::params blocks for the five hottest RM_CONTROL sub-commands.  They
 * are printed nested only when paramsSize equals sizeof() below, so a trace
 * from a different command keeps the raw pointer instead of misparsing.
 */
struct nv0000_ctrl_client_get_addr_space_type_params {
	uint32_t hObject;
	uint32_t mapFlags;
	uint32_t addrSpaceType;
};

struct nv906f_ctrl_get_class_engineid_params {
	uint32_t hObject;
	uint32_t classEngineID;
	uint32_t classID;
	uint32_t engineID;
};

struct nvc36f_ctrl_cmd_gpfifo_get_work_submit_token_params {
	uint32_t workSubmitToken;
};

struct nv0080_ctrl_fifo_get_channellist_params {
	uint32_t numChannels;
	uint64_t pChannelHandleList;
	uint64_t pChannelList;
};

struct nv2080_ctrl_gr_get_ctx_buffer_size_params {
	uint32_t hChannel;
	uint64_t totalBufferSize;
};

struct nvos56 {
	uint32_t hClient;
	uint32_t hDevice;
	uint32_t hMemory;
	uint64_t pOldCpuAddress;
	uint64_t pNewCpuAddress;
	int32_t status;
};

struct nvos64 {
	uint32_t hRoot;
	uint32_t hObjectParent;
	uint32_t hObjectNew;
	int32_t hClass;
	uint64_t pAllocParms;
	uint64_t pRightsRequested;
	uint32_t paramsSize;
	uint32_t flags;
	int32_t status;
};

/*
 * nv-unix-nvos-params-wrappers.h appends an int fd to NVOS02 and NVOS33, so
 * NV_ESC_RM_ALLOC_MEMORY and NV_ESC_RM_MAP_MEMORY carry 56 bytes rather than
 * the 48 of the bare structures.
 */
struct nvos02_with_fd {
	struct nvos02 params;
	int32_t fd;
};

struct nvos33_with_fd {
	struct nvos33 params;
	int32_t fd;
};

/* uvm_linux_ioctl.h and uvm_ioctl.h */
struct uvm_initialize_params {
	uint64_t flags;
	int32_t rmStatus;
};

struct uvm_mm_initialize_params {
	int32_t uvmFd;
	int32_t rmStatus;
};

struct uvm_create_range_group_params {
	uint64_t rangeGroupId;
	int32_t rmStatus;
};

struct uvm_range_params {
	uint64_t base;
	uint64_t length;
};

/* UVM_FREE_PARAMS: a range command's base, then the status. */
struct uvm_free_params {
	uint64_t base;
	int32_t rmStatus;
};

struct uvm_pageable_mem_access_params {
	uint8_t pageableMemAccess;
	int32_t rmStatus;
};

/*
 * C5 structs (uvm_ioctl.h).  NvProcessorUuid is NvU8[16] with alignment 1
 * (nvCpuUuid.h: NV_UUID_LEN 16); any NvU64 field keeps the usual 8-byte
 * alignment, matching the descriptions' [size[N]] and the ABI oracle.
 */
struct uvm_unregister_gpu_va_space_params {
	uint8_t gpuUuid[16];
	int32_t rmStatus;
};

struct uvm_unregister_channel_params {
	uint32_t hClient;
	uint32_t hChannel;
	int32_t rmStatus;
};

struct uvm_set_range_group_params {
	uint64_t rangeGroupId;
	uint64_t requestedBase;
	uint64_t length;
	int32_t rmStatus;
};

struct uvm_set_preferred_location_params {
	uint64_t requestedBase;
	uint64_t length;
	uint8_t preferredLocation[16];
	int32_t preferredCpuNumaNode;
	int32_t rmStatus;
};

/* UVM_UNSET_PREFERRED_LOCATION, UVM_ENABLE/DISABLE_READ_DUPLICATION. */
struct uvm_range_status_params {
	uint64_t requestedBase;
	uint64_t length;
	int32_t rmStatus;
};

/* UVM_SET_ACCESSED_BY and UVM_UNSET_ACCESSED_BY. */
struct uvm_accessed_by_params {
	uint64_t requestedBase;
	uint64_t length;
	uint8_t accessedByUuid[16];
	int32_t rmStatus;
};

struct uvm_migrate_params {
	uint64_t base;
	uint64_t length;
	uint8_t destinationUuid[16];
	uint32_t flags;
	uint64_t semaphoreAddress;
	uint32_t semaphorePayload;
	int32_t cpuNumaNode;
	uint64_t userSpaceStart;
	uint64_t userSpaceLength;
	int32_t rmStatus;
};

struct uvm_migrate_range_group_params {
	uint64_t rangeGroupId;
	uint8_t destinationUuid[16];
	int32_t rmStatus;
};

struct uvm_unmap_external_params {
	uint64_t base;
	uint64_t length;
	uint8_t gpuUuid[16];
	int32_t rmStatus;
};

static int
nv_is_prefix(const char *string, const char *prefix)
{
	return !strncmp(string, prefix, strlen(prefix));
}

/*
 * The layout of every struct below is generated from
 * scripts/nvidia_abi_check.c; a wrong size means the printed fields would be
 * read from the wrong offsets, so it is caught at compile time rather than in
 * the output.
 */
#define NV_STATIC_ASSERT(cond) \
	extern char nv_static_assert_failed[(cond) ? 1 : -1]
#define NV_ASSERT_SIZE(type, size) \
	NV_STATIC_ASSERT(sizeof(struct type) == (size))

NV_ASSERT_SIZE(nvos00, 16);
NV_ASSERT_SIZE(nvos34, 32);
NV_ASSERT_SIZE(nvos57, 24);
NV_ASSERT_SIZE(nvos57_share_policy, 12);
NV_ASSERT_SIZE(nvos02, 48);
NV_ASSERT_SIZE(nvos02_with_fd, 56);
NV_ASSERT_SIZE(nvos33, 48);
NV_ASSERT_SIZE(nvos33_with_fd, 56);
NV_ASSERT_SIZE(nvos54, 32);
NV_ASSERT_SIZE(nv0000_ctrl_client_get_addr_space_type_params, 12);
NV_ASSERT_SIZE(nv906f_ctrl_get_class_engineid_params, 16);
NV_ASSERT_SIZE(nvc36f_ctrl_cmd_gpfifo_get_work_submit_token_params, 4);
NV_ASSERT_SIZE(nv0080_ctrl_fifo_get_channellist_params, 24);
NV_ASSERT_SIZE(nv2080_ctrl_gr_get_ctx_buffer_size_params, 16);
NV_ASSERT_SIZE(nvos56, 40);
NV_ASSERT_SIZE(nvos64, 48);
NV_ASSERT_SIZE(nv_ioctl_register_fd, 4);
NV_ASSERT_SIZE(nv_ioctl_alloc_os_event, 16);
NV_ASSERT_SIZE(nv_ioctl_status_code, 12);
NV_ASSERT_SIZE(nv_ioctl_rm_api_version, 72);
NV_ASSERT_SIZE(nv_ioctl_xfer, 16);
NV_ASSERT_SIZE(nv_ioctl_query_device_intr, 8);
NV_ASSERT_SIZE(nv_ioctl_sys_params, 8);
NV_ASSERT_SIZE(nv_ioctl_set_numa_status, 4);
NV_ASSERT_SIZE(nv_ioctl_wait_open_complete, 8);
NV_ASSERT_SIZE(nv_ioctl_export_to_dma_buf_fd, 2608);
NV_ASSERT_SIZE(nv_ioctl_card_info, 72);
NV_ASSERT_SIZE(nv_ioctl_numa_info, 560);
NV_ASSERT_SIZE(nv_ioctl_xfer, 16);
NV_ASSERT_SIZE(uvm_initialize_params, 16);
NV_ASSERT_SIZE(uvm_mm_initialize_params, 8);
NV_ASSERT_SIZE(uvm_create_range_group_params, 16);
NV_ASSERT_SIZE(uvm_range_params, 16);
NV_ASSERT_SIZE(uvm_free_params, 16);
NV_ASSERT_SIZE(uvm_pageable_mem_access_params, 8);
NV_ASSERT_SIZE(uvm_unregister_gpu_va_space_params, 20);
NV_ASSERT_SIZE(uvm_unregister_channel_params, 12);
NV_ASSERT_SIZE(uvm_set_range_group_params, 32);
NV_ASSERT_SIZE(uvm_set_preferred_location_params, 40);
NV_ASSERT_SIZE(uvm_range_status_params, 24);
NV_ASSERT_SIZE(uvm_accessed_by_params, 40);
NV_ASSERT_SIZE(uvm_migrate_params, 80);
NV_ASSERT_SIZE(uvm_migrate_range_group_params, 32);
NV_ASSERT_SIZE(uvm_unmap_external_params, 40);

/* Print "<name>=0x..." with the target's kernel-word width. */
#define PRINT_KLX(name, val) \
	tprintf("%s=%#" PRI_klx, name, (kernel_ulong_t) (val))

static int
print_nvos00(struct tcb *const tcp, const kernel_ulong_t addr,
	     const unsigned int size)
{
	struct nvos00 a;

	if (size != sizeof(a))
		return 0;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprintf("{h_root=0x%x, h_object_parent=0x%x, h_object_old=0x%x, status=%d}",
		a.hRoot, a.hObjectParent, a.hObjectOld, (int) a.status);
	return RVAL_DECODED;
}

static int
print_nvos02_with_fd(struct tcb *const tcp, const kernel_ulong_t addr,
		     const unsigned int size)
{
	struct nvos02_with_fd a;

	if (size != sizeof(a))
		return 0;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	/*
	 * The request is nv_ioctl_nvos02_parameters_with_fd, which the
	 * description models as {nvos02 params; int fd}, so the parameters are
	 * nested one level deep.  The trace converters drop C comments and
	 * bind fields by position, so a flattened rendering would put
	 * h_object_parent into the fd slot and discard every other field.
	 */
	tprints("{{");
	PRINT_KLX("h_root", a.params.hRoot);
	tprints(", ");
	PRINT_KLX("h_object_parent", a.params.hObjectParent);
	tprints(", ");
	PRINT_KLX("h_object_new", a.params.hObjectNew);
	tprints(", ");
	PRINT_KLX("h_class", (uint32_t) a.params.hClass);
	tprints(", ");
	PRINT_KLX("flags", (uint32_t) a.params.flags);
	tprints(", ");
	PRINT_KLX("p_memory", a.params.pMemory);
	tprints(", ");
	PRINT_KLX("limit", a.params.limit);
	tprintf(", status=%d}, ", (int) a.params.status);
	printfd(tcp, a.fd);
	tprints("}");
	return RVAL_DECODED;
}

static int
print_nvos33_with_fd(struct tcb *const tcp, const kernel_ulong_t addr,
		     const unsigned int size)
{
	struct nvos33_with_fd a;

	if (size != sizeof(a))
		return 0;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	/* nv_ioctl_nvos33_parameters_with_fd: same nesting as nvos02, see above. */
	tprints("{{");
	PRINT_KLX("h_client", a.params.hClient);
	tprints(", ");
	PRINT_KLX("h_device", a.params.hDevice);
	tprints(", ");
	PRINT_KLX("h_memory", a.params.hMemory);
	tprints(", ");
	PRINT_KLX("offset", a.params.offset);
	tprints(", ");
	PRINT_KLX("length", a.params.length);
	tprints(", ");
	PRINT_KLX("p_linear_address", a.params.pLinearAddress);
	tprintf(", status=%d", (int) a.params.status);
	tprints(", ");
	PRINT_KLX("flags", (uint32_t) a.params.flags);
	tprints("}, ");
	printfd(tcp, a.fd);
	tprints("}");
	return RVAL_DECODED;
}

/*
 * Prints NVOS54::params for the five typed RM_CONTROL slices and returns true
 * when it did.  Every branch requires paramsSize to equal the SDK struct size;
 * otherwise the caller falls back to printing the raw pointer.  The field
 * order mirrors dev_nvidia.txt (padding is not printed; the converters bind by
 * position and skip pad fields).
 */
static bool
print_nvos54_params(struct tcb *const tcp, const uint32_t cmd,
		    const kernel_ulong_t addr, const uint32_t size)
{
	if (!addr || !verbose(tcp))
		return false;

	switch (cmd) {
	case NV0000_CTRL_CMD_CLIENT_GET_ADDR_SPACE_TYPE: {
		struct nv0000_ctrl_client_get_addr_space_type_params p;
		if (size != sizeof(p) || umoven(tcp, addr, sizeof(p), &p) < 0)
			return false;
		tprints("params={");
		PRINT_KLX("h_object", p.hObject);
		tprints(", ");
		PRINT_KLX("map_flags", p.mapFlags);
		tprints(", ");
		PRINT_KLX("addr_space_type", p.addrSpaceType);
		tprints("}");
		return true;
	}
	case NV906F_CTRL_GET_CLASS_ENGINEID: {
		struct nv906f_ctrl_get_class_engineid_params p;
		if (size != sizeof(p) || umoven(tcp, addr, sizeof(p), &p) < 0)
			return false;
		tprints("params={");
		PRINT_KLX("h_object", p.hObject);
		tprints(", ");
		PRINT_KLX("class_engine_id", p.classEngineID);
		tprints(", ");
		PRINT_KLX("class_id", p.classID);
		tprints(", ");
		PRINT_KLX("engine_id", p.engineID);
		tprints("}");
		return true;
	}
	case NVC36F_CTRL_CMD_GPFIFO_GET_WORK_SUBMIT_TOKEN: {
		struct nvc36f_ctrl_cmd_gpfifo_get_work_submit_token_params p;
		if (size != sizeof(p) || umoven(tcp, addr, sizeof(p), &p) < 0)
			return false;
		tprints("params={");
		PRINT_KLX("work_submit_token", p.workSubmitToken);
		tprints("}");
		return true;
	}
	case NV0080_CTRL_CMD_FIFO_GET_CHANNELLIST: {
		struct nv0080_ctrl_fifo_get_channellist_params p;
		if (size != sizeof(p) || umoven(tcp, addr, sizeof(p), &p) < 0)
			return false;
		tprints("params={");
		PRINT_KLX("num_channels", p.numChannels);
		tprints(", ");
		PRINT_KLX("p_channel_handle_list", p.pChannelHandleList);
		tprints(", ");
		PRINT_KLX("p_channel_list", p.pChannelList);
		tprints("}");
		return true;
	}
	case NV2080_CTRL_CMD_GR_GET_CTX_BUFFER_SIZE: {
		struct nv2080_ctrl_gr_get_ctx_buffer_size_params p;
		if (size != sizeof(p) || umoven(tcp, addr, sizeof(p), &p) < 0)
			return false;
		tprints("params={");
		PRINT_KLX("h_channel", p.hChannel);
		tprints(", ");
		PRINT_KLX("total_buffer_size", p.totalBufferSize);
		tprints("}");
		return true;
	}
	}
	return false;
}

static int
print_nvos54(struct tcb *const tcp, const kernel_ulong_t addr,
	     const unsigned int size)
{
	struct nvos54 a;

	if (size != sizeof(a))
		return 0;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprints("{");
	PRINT_KLX("h_client", a.hClient);
	tprints(", ");
	PRINT_KLX("h_object", a.hObject);
	tprints(", ");
	PRINT_KLX("cmd", (uint32_t) a.cmd);
	tprints(", ");
	PRINT_KLX("flags", a.flags);
	tprints(", ");
	/* Typed sub-command blocks; unmodelled cmds keep the raw pointer. */
	if (!print_nvos54_params(tcp, (uint32_t) a.cmd, a.params, a.paramsSize))
		PRINT_KLX("params", a.params);
	tprintf(", params_size=%u, status=%d}", a.paramsSize, (int) a.status);
	return RVAL_DECODED;
}

static int
print_nvos56(struct tcb *const tcp, const kernel_ulong_t addr,
	     const unsigned int size)
{
	struct nvos56 a;

	if (size != sizeof(a))
		return 0;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprints("{");
	PRINT_KLX("h_client", a.hClient);
	tprints(", ");
	PRINT_KLX("h_device", a.hDevice);
	tprints(", ");
	PRINT_KLX("h_memory", a.hMemory);
	tprints(", ");
	PRINT_KLX("p_old_cpu_address", a.pOldCpuAddress);
	tprints(", ");
	PRINT_KLX("p_new_cpu_address", a.pNewCpuAddress);
	tprintf(", status=%d}", (int) a.status);
	return RVAL_DECODED;
}

static int
print_nvos64(struct tcb *const tcp, const kernel_ulong_t addr,
	     const unsigned int size)
{
	struct nvos64 a;

	if (size != sizeof(a))
		return 0;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	/* a.pAllocParms contents are chosen by a.hClass; pointer only. */
	tprints("{");
	PRINT_KLX("h_root", a.hRoot);
	tprints(", ");
	PRINT_KLX("h_object_parent", a.hObjectParent);
	tprints(", ");
	PRINT_KLX("h_object_new", a.hObjectNew);
	tprints(", ");
	PRINT_KLX("h_class", (uint32_t) a.hClass);
	tprints(", ");
	PRINT_KLX("p_alloc_parms", a.pAllocParms);
	tprints(", ");
	PRINT_KLX("p_rights_requested", a.pRightsRequested);
	tprintf(", params_size=%u, flags=%u, status=%d}",
		a.paramsSize, a.flags, (int) a.status);
	return RVAL_DECODED;
}

static int
print_card_info(struct tcb *const tcp, const kernel_ulong_t addr,
		const unsigned int size)
{
	struct nv_ioctl_card_info a;

	/*
	 * The request carries an array of up to 32 entries and nv.c decodes
	 * _IOC_SIZE / sizeof(entry) of them; the first entry is the only one
	 * that ends up populated, so it is the one printed.
	 */
	if (size < sizeof(a))
		return 0;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprintf("{valid=%u, pci_info={domain=%#" PRIx32 ", bus=%#x, slot=%#x"
		", function=%#x, vendor_id=%#" PRIx16 ", device_id=%#" PRIx16 "}"
		", gpu_id=%#" PRIx32 ", interrupt_line=%#" PRIx16
		", reg_address=%#" PRI_klx ", reg_size=%#" PRI_klx
		", fb_address=%#" PRI_klx ", fb_size=%#" PRI_klx
		", minor_number=%" PRIu32 "}",
		a.valid, a.pci_info.domain, a.pci_info.bus, a.pci_info.slot,
		a.pci_info.function, a.pci_info.vendor_id, a.pci_info.device_id,
		a.gpu_id, a.interrupt_line,
		(kernel_ulong_t) a.reg_address, (kernel_ulong_t) a.reg_size,
		(kernel_ulong_t) a.fb_address, (kernel_ulong_t) a.fb_size,
		a.minor_number);
	return RVAL_DECODED;
}

static int
print_register_fd(struct tcb *const tcp, const kernel_ulong_t addr,
		  const unsigned int size)
{
	struct nv_ioctl_register_fd a;

	if (size != sizeof(a))
		return 0;

	tprints(", {ctl_fd=");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	printfd(tcp, a.ctl_fd);
	tprints("}");
	return RVAL_DECODED;
}

static int
print_alloc_os_event(struct tcb *const tcp, const kernel_ulong_t addr,
		     const unsigned int size)
{
	struct nv_ioctl_alloc_os_event a;

	if (size != sizeof(a))
		return 0;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprintf("{h_client=0x%x, h_device=0x%x, fd=",
		a.hClient, a.hDevice);
	printfd(tcp, (int) a.fd);
	tprintf(", status=%d}", (int) a.status);
	return RVAL_DECODED;
}

static int
print_numa_info(struct tcb *const tcp, const kernel_ulong_t addr,
		const unsigned int size)
{
	struct nv_ioctl_numa_info a;

	if (size != sizeof(a))
		return 0;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	/*
	 * Only the leading scalar fields are printed: the description puts a
	 * 64-entry address array between use_auto_online and num_entries, and
	 * strace cannot render that array, so printing the count here would
	 * make it bind positionally to the array field.
	 */
	tprintf("{nid=%d, status=%d, memblock_size=%#" PRI_klx
		", numa_mem_addr=%#" PRI_klx ", numa_mem_size=%#" PRI_klx
		", use_auto_online=%u}",
		a.nid, a.status, (kernel_ulong_t) a.memblock_size,
		(kernel_ulong_t) a.numa_mem_addr,
		(kernel_ulong_t) a.numa_mem_size,
		a.use_auto_online);
	return RVAL_DECODED;
}

static int
print_status_code(struct tcb *const tcp, const kernel_ulong_t addr,
		  const unsigned int size)
{
	struct nv_ioctl_status_code a;

	if (size != sizeof(a))
		return 0;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprintf("{domain=%#" PRIx32 ", bus=%#x, slot=%#x, status=%d}",
		a.domain, a.bus, a.slot, (int) a.status);
	return RVAL_DECODED;
}

static int
print_rm_api_version(struct tcb *const tcp, const kernel_ulong_t addr,
		     const unsigned int size)
{
	struct nv_ioctl_rm_api_version a;

	if (size != sizeof(a))
		return 0;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	/*
	 * versionString is a 64-byte NUL-padded buffer (the handler compares
	 * every byte up to NV_RM_API_VERSION_STRING_LENGTH).  The description
	 * models it as array[int8, 64]; leaving it out here makes the
	 * converters default it to zero instead of binding a short C string
	 * to a fixed-size array.
	 */
	tprintf("{cmd=%#" PRIx32 ", reply=%#" PRIx32 "}", a.cmd, a.reply);
	return RVAL_DECODED;
}

static int
print_xfer(struct tcb *const tcp, const kernel_ulong_t addr,
	   const unsigned int size)
{
	struct nv_ioctl_xfer a;

	if (size != sizeof(a))
		return 0;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprintf("{cmd=%#" PRIx32 ", size=%u, ", a.cmd, a.size);
	PRINT_KLX("ptr", a.ptr);
	tprints("}");
	return RVAL_DECODED;
}

static int
print_attach_gpus(struct tcb *const tcp, const kernel_ulong_t addr,
		  const unsigned int size)
{
	uint32_t gpus[8];
	const unsigned int n = size / sizeof(uint32_t);
	unsigned int i;

	if (size % sizeof(uint32_t) != 0 || n < 1 || n > ARRAY_SIZE(gpus))
		return 0;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, size, gpus))
		return RVAL_DECODED;

	tprints("[");
	for (i = 0; i < n; ++i) {
		if (i)
			tprints(", ");
		tprintf("%#x", gpus[i]);
	}
	tprints("]");
	return RVAL_DECODED;
}

static int
print_query_device_intr(struct tcb *const tcp, const kernel_ulong_t addr,
			const unsigned int size)
{
	struct nv_ioctl_query_device_intr a;

	if (size != sizeof(a))
		return 0;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprintf("{intr_status=%#" PRIx32 ", status=%d}",
		a.intrStatus, (int) a.status);
	return RVAL_DECODED;
}

static int
print_sys_params(struct tcb *const tcp, const kernel_ulong_t addr,
		 const unsigned int size)
{
	struct nv_ioctl_sys_params a;

	if (size != sizeof(a))
		return 0;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprints("{");
	PRINT_KLX("memblock_size", a.memblock_size);
	tprints("}");
	return RVAL_DECODED;
}

static int
print_set_numa_status(struct tcb *const tcp, const kernel_ulong_t addr,
		      const unsigned int size)
{
	struct nv_ioctl_set_numa_status a;

	if (size != sizeof(a))
		return 0;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprintf("{status=%d}", (int) a.status);
	return RVAL_DECODED;
}

static int
print_wait_open_complete(struct tcb *const tcp, const kernel_ulong_t addr,
			 const unsigned int size)
{
	struct nv_ioctl_wait_open_complete a;

	if (size != sizeof(a))
		return 0;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprintf("{rc=%d, adapter_status=%u}", (int) a.rc, a.adapterStatus);
	return RVAL_DECODED;
}

static int
print_export_to_dma_buf_fd(struct tcb *const tcp, const kernel_ulong_t addr,
			   const unsigned int size)
{
	struct nv_ioctl_export_to_dma_buf_fd a;

	if (size != sizeof(a))
		return 0;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	/*
	 * The three 128-entry arrays and the trailing status are left to the
	 * description's defaults; printing them would bind positionally to the
	 * scalar fields when the trace is short and is too noisy for a seed.
	 */
	tprintf("{fd=%d, h_client=0x%x, total_objects=%u, num_objects=%u"
		", index=%u, total_size=%#" PRI_klx
		", mapping_type=%u, b_allow_mmap=%u}",
		a.fd, a.hClient, a.totalObjects, a.numObjects, a.index,
		(kernel_ulong_t) a.totalSize, a.mappingType, a.bAllowMmap);
	return RVAL_DECODED;
}

static int
print_nvos34(struct tcb *const tcp, const kernel_ulong_t addr,
	     const unsigned int size)
{
	struct nvos34 a;

	if (size != sizeof(a))
		return 0;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprints("{");
	PRINT_KLX("h_client", a.hClient);
	tprints(", ");
	PRINT_KLX("h_device", a.hDevice);
	tprints(", ");
	PRINT_KLX("h_memory", a.hMemory);
	tprints(", ");
	PRINT_KLX("p_linear_address", a.pLinearAddress);
	tprintf(", status=%d, flags=0x%x}",
		(int) a.status, a.flags);
	return RVAL_DECODED;
}

static int
print_nvos57(struct tcb *const tcp, const kernel_ulong_t addr,
	     const unsigned int size)
{
	struct nvos57 a;

	if (size != sizeof(a))
		return 0;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprints("{");
	PRINT_KLX("h_client", a.hClient);
	tprints(", ");
	PRINT_KLX("h_object", a.hObject);
	tprintf(", share_policy={target=0x%x, access_mask=0x%x"
		", share_type=%u, action=0x%x}, status=%d}",
		a.sharePolicy.target, a.sharePolicy.accessMask,
		(unsigned) a.sharePolicy.type, a.sharePolicy.action,
		(int) a.status);
	return RVAL_DECODED;
}

/*
 * The UVM print functions below are not given a size to validate against: a
 * UVM command word is a bare integer, so _IOC_SIZE() over it is not an
 * argument size.  They print the leading fields that the syzkaller
 * description models.
 */
static int
print_uvm_initialize(struct tcb *const tcp, const kernel_ulong_t addr)
{
	struct uvm_initialize_params a;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprints("{");
	PRINT_KLX("flags", a.flags);
	tprintf(", rm_status=%d}", (int) a.rmStatus);
	return RVAL_DECODED;
}

static int
print_uvm_mm_initialize(struct tcb *const tcp, const kernel_ulong_t addr)
{
	struct uvm_mm_initialize_params a;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprints("{uvm_fd=");
	printfd(tcp, a.uvmFd);
	tprintf(", rm_status=%d}", (int) a.rmStatus);
	return RVAL_DECODED;
}

/* UVM_CREATE_RANGE_GROUP and UVM_DESTROY_RANGE_GROUP share this layout. */
static int
print_uvm_range_group(struct tcb *const tcp, const kernel_ulong_t addr)
{
	struct uvm_create_range_group_params a;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprints("{");
	PRINT_KLX("range_group_handle", a.rangeGroupId);
	tprintf(", rm_status=%d}", (int) a.rmStatus);
	return RVAL_DECODED;
}

static int
print_uvm_range(struct tcb *const tcp, const kernel_ulong_t addr)
{
	struct uvm_range_params a;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprints("{");
	PRINT_KLX("base", a.base);
	tprints(", ");
	PRINT_KLX("length", a.length);
	tprints("}");
	return RVAL_DECODED;
}

/*
 * UVM_FREE_PARAMS is {NvU64 base; NV_STATUS rmStatus}, not the {base, length}
 * pair the sibling range commands use, so reading it as uvm_range_params would
 * fold rmStatus and its padding into a bogus 64-bit length.
 */
static int
print_uvm_free(struct tcb *const tcp, const kernel_ulong_t addr)
{
	struct uvm_free_params a;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprints("{");
	PRINT_KLX("base", a.base);
	tprintf(", rm_status=%d}", (int) a.rmStatus);
	return RVAL_DECODED;
}

static int
print_uvm_pageable_mem_access(struct tcb *const tcp, const kernel_ulong_t addr)
{
	struct uvm_pageable_mem_access_params a;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprintf("{pageable_mem_access=%u, rm_status=%d}",
		a.pageableMemAccess, (int) a.rmStatus);
	return RVAL_DECODED;
}

/*
 * NvProcessorUuid is a 16-byte array (nvCpuUuid.h: NV_UUID_LEN 16).  Print it
 * as an array literal so the converters bind it positionally to the
 * description's array[int8, 16] instead of treating it as a scalar.
 */
static void
print_uvm_uuid(const char *name, const uint8_t uuid[16])
{
	size_t i;

	tprintf("%s=[", name);
	for (i = 0; i < 16; ++i)
		tprintf("%s0x%02x", i ? ", " : "", uuid[i]);
	tprints("]");
}

static int
print_uvm_unregister_gpu_va_space(struct tcb *const tcp,
				  const kernel_ulong_t addr)
{
	struct uvm_unregister_gpu_va_space_params a;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprints("{");
	print_uvm_uuid("gpu_uuid", a.gpuUuid);
	tprintf(", rm_status=%d}", (int) a.rmStatus);
	return RVAL_DECODED;
}

static int
print_uvm_unregister_channel(struct tcb *const tcp,
			     const kernel_ulong_t addr)
{
	struct uvm_unregister_channel_params a;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprintf("{h_client=0x%x, h_channel=0x%x, rm_status=%d}",
		a.hClient, a.hChannel, (int) a.rmStatus);
	return RVAL_DECODED;
}

static int
print_uvm_set_range_group(struct tcb *const tcp, const kernel_ulong_t addr)
{
	struct uvm_set_range_group_params a;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprints("{");
	PRINT_KLX("range_group_id", a.rangeGroupId);
	tprints(", ");
	PRINT_KLX("requested_base", a.requestedBase);
	tprints(", ");
	PRINT_KLX("length", a.length);
	tprintf(", rm_status=%d}", (int) a.rmStatus);
	return RVAL_DECODED;
}

static int
print_uvm_set_preferred_location(struct tcb *const tcp,
				 const kernel_ulong_t addr)
{
	struct uvm_set_preferred_location_params a;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprints("{");
	PRINT_KLX("requested_base", a.requestedBase);
	tprints(", ");
	PRINT_KLX("length", a.length);
	tprints(", ");
	print_uvm_uuid("preferred_location", a.preferredLocation);
	tprintf(", preferred_cpu_numa_node=%d, rm_status=%d}",
		(int) a.preferredCpuNumaNode, (int) a.rmStatus);
	return RVAL_DECODED;
}

/* UVM_UNSET_PREFERRED_LOCATION, UVM_ENABLE/DISABLE_READ_DUPLICATION. */
static int
print_uvm_range_status(struct tcb *const tcp, const kernel_ulong_t addr)
{
	struct uvm_range_status_params a;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprints("{");
	PRINT_KLX("requested_base", a.requestedBase);
	tprints(", ");
	PRINT_KLX("length", a.length);
	tprintf(", rm_status=%d}", (int) a.rmStatus);
	return RVAL_DECODED;
}

/* UVM_SET_ACCESSED_BY and UVM_UNSET_ACCESSED_BY. */
static int
print_uvm_accessed_by(struct tcb *const tcp, const kernel_ulong_t addr)
{
	struct uvm_accessed_by_params a;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprints("{");
	PRINT_KLX("requested_base", a.requestedBase);
	tprints(", ");
	PRINT_KLX("length", a.length);
	tprints(", ");
	print_uvm_uuid("accessed_by_uuid", a.accessedByUuid);
	tprintf(", rm_status=%d}", (int) a.rmStatus);
	return RVAL_DECODED;
}

static int
print_uvm_migrate(struct tcb *const tcp, const kernel_ulong_t addr)
{
	struct uvm_migrate_params a;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprints("{");
	PRINT_KLX("base", a.base);
	tprints(", ");
	PRINT_KLX("length", a.length);
	tprints(", ");
	print_uvm_uuid("destination_uuid", a.destinationUuid);
	tprintf(", flags=0x%x, ", a.flags);
	PRINT_KLX("semaphore_address", a.semaphoreAddress);
	tprintf(", semaphore_payload=0x%x, cpu_numa_node=%d, ",
		a.semaphorePayload, (int) a.cpuNumaNode);
	PRINT_KLX("user_space_start", a.userSpaceStart);
	tprints(", ");
	PRINT_KLX("user_space_length", a.userSpaceLength);
	tprintf(", rm_status=%d}", (int) a.rmStatus);
	return RVAL_DECODED;
}

static int
print_uvm_migrate_range_group(struct tcb *const tcp,
			      const kernel_ulong_t addr)
{
	struct uvm_migrate_range_group_params a;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprints("{");
	PRINT_KLX("range_group_id", a.rangeGroupId);
	tprints(", ");
	print_uvm_uuid("destination_uuid", a.destinationUuid);
	tprintf(", rm_status=%d}", (int) a.rmStatus);
	return RVAL_DECODED;
}

static int
print_uvm_unmap_external(struct tcb *const tcp, const kernel_ulong_t addr)
{
	struct uvm_unmap_external_params a;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, addr, sizeof(a), &a))
		return RVAL_DECODED;

	tprints("{");
	PRINT_KLX("base", a.base);
	tprints(", ");
	PRINT_KLX("length", a.length);
	tprints(", ");
	print_uvm_uuid("gpu_uuid", a.gpuUuid);
	tprintf(", rm_status=%d}", (int) a.rmStatus);
	return RVAL_DECODED;
}

/*
 * Commands are keyed by request number.  Commands that the description models
 * but whose layout this file does not walk are deliberately absent from the
 * table (UVM_REGISTER_GPU, UVM_REGISTER_GPU_VASPACE, UVM_REGISTER_CHANNEL and
 * UVM_ALLOC_SEMAPHORE_POOL): their request is still named, and the argument
 * stays the raw pointer.  The C5 slice walks every command whose struct is a
 * flat scalar/UUID layout.
 */
struct nvidia_decoder {
	uint64_t cmd;
	int (*print)(struct tcb *, kernel_ulong_t);
};

static const struct nvidia_decoder uvm_decoders[] = {
	{ UVM_NR_INITIALIZE,			print_uvm_initialize },
	{ UVM_NR_MM_INITIALIZE,			print_uvm_mm_initialize },
	{ UVM_NR_CREATE_RANGE_GROUP,		print_uvm_range_group },
	{ UVM_NR_DESTROY_RANGE_GROUP,		print_uvm_range_group },
	{ UVM_NR_UNREGISTER_GPU_VASPACE,	print_uvm_unregister_gpu_va_space },
	{ UVM_NR_UNREGISTER_CHANNEL,		print_uvm_unregister_channel },
	{ UVM_NR_SET_RANGE_GROUP,		print_uvm_set_range_group },
	{ UVM_NR_MAP_EXTERNAL_ALLOCATION,	print_uvm_range },
	{ UVM_NR_FREE,				print_uvm_free },
	{ UVM_NR_PAGEABLE_MEM_ACCESS,		print_uvm_pageable_mem_access },
	{ UVM_NR_SET_PREFERRED_LOCATION,	print_uvm_set_preferred_location },
	{ UVM_NR_UNSET_PREFERRED_LOCATION,	print_uvm_range_status },
	{ UVM_NR_ENABLE_READ_DUPLICATION,	print_uvm_range_status },
	{ UVM_NR_DISABLE_READ_DUPLICATION,	print_uvm_range_status },
	{ UVM_NR_SET_ACCESSED_BY,		print_uvm_accessed_by },
	{ UVM_NR_UNSET_ACCESSED_BY,		print_uvm_accessed_by },
	{ UVM_NR_MIGRATE,			print_uvm_migrate },
	{ UVM_NR_MIGRATE_RANGE_GROUP,		print_uvm_migrate_range_group },
	{ UVM_NR_MAP_DYNAMIC_PARALLELISM_REGION, print_uvm_range },
	{ UVM_NR_UNMAP_EXTERNAL,		print_uvm_unmap_external },
	{ UVM_NR_VALIDATE_VA_RANGE,		print_uvm_range },
	{ UVM_NR_CREATE_EXTERNAL_RANGE,		print_uvm_range },
};

struct nvidia_rm_decoder {
	uint64_t cmd;
	int (*print)(struct tcb *, kernel_ulong_t, unsigned int);
};

static const struct nvidia_rm_decoder rm_decoders[] = {
	{ NV_ESC_NR_RM_ALLOC_MEMORY,			print_nvos02_with_fd },
	{ NV_ESC_NR_RM_FREE,				print_nvos00 },
	{ NV_ESC_NR_RM_CONTROL,				print_nvos54 },
	{ NV_ESC_NR_RM_ALLOC,				print_nvos64 },
	{ NV_ESC_NR_RM_MAP_MEMORY,			print_nvos33_with_fd },
	{ NV_ESC_NR_RM_UPDATE_DEVICE_MAPPING_INFO,	print_nvos56 },
	{ NV_ESC_NR_CARD_INFO,				print_card_info },
	{ NV_ESC_NR_REGISTER_FD,			print_register_fd },
	{ NV_ESC_NR_ALLOC_OS_EVENT,			print_alloc_os_event },
	/* nv_ioctl_free_os_event_t has the same layout as the alloc struct. */
	{ NV_ESC_NR_FREE_OS_EVENT,			print_alloc_os_event },
	{ NV_ESC_NR_STATUS_CODE,			print_status_code },
	{ NV_ESC_NR_CHECK_VERSION_STR,			print_rm_api_version },
	{ NV_ESC_NR_IOCTL_XFER_CMD,			print_xfer },
	{ NV_ESC_NR_ATTACH_GPUS_TO_FD,			print_attach_gpus },
	{ NV_ESC_NR_QUERY_DEVICE_INTR,			print_query_device_intr },
	{ NV_ESC_NR_SYS_PARAMS,				print_sys_params },
	{ NV_ESC_NR_SET_NUMA_STATUS,			print_set_numa_status },
	{ NV_ESC_NR_EXPORT_TO_DMABUF_FD,		print_export_to_dma_buf_fd },
	{ NV_ESC_NR_WAIT_OPEN_COMPLETE,			print_wait_open_complete },
	{ NV_ESC_NR_RM_UNMAP_MEMORY,			print_nvos34 },
	{ NV_ESC_NR_RM_SHARE,				print_nvos57 },
	{ NV_ESC_NR_NUMA_INFO,				print_numa_info },
};

/*
 * The device a request belongs to.  strace's own request-number table knows
 * nothing about NVIDIA, and request values of different devices overlap
 * (UVM_RESERVE_VA == FIBMAP == 1), so the fd's path has to drive the choice;
 * the same reason is why sampling must not use strace's -y, which would put
 * the path into the fd argument and break the trace converters.
 */
enum nvidia_device {
	NV_DEVICE_OTHER,
	NV_DEVICE_RM,
	NV_DEVICE_UVM,
	NV_DEVICE_MODESET,
};

static enum nvidia_device
nvidia_device_of(struct tcb *const tcp, const int fd)
{
	char path[PATH_MAX + 1];

	if (getfdpath(tcp, fd, path, sizeof(path)) < 0)
		return NV_DEVICE_OTHER;

	if (nv_is_prefix(path, "/dev/nvidia-modeset"))
		return NV_DEVICE_MODESET;
	if (nv_is_prefix(path, "/dev/nvidia-uvm"))
		return NV_DEVICE_UVM;
	if (nv_is_prefix(path, "/dev/nvidia"))
		return NV_DEVICE_RM;
	return NV_DEVICE_OTHER;
}

static const struct nvidia_decoder *
lookup_uvm_decoder(const uint64_t cmd)
{
	size_t i;

	for (i = 0; i < ARRAY_SIZE(uvm_decoders); ++i) {
		if (uvm_decoders[i].cmd == cmd)
			return &uvm_decoders[i];
	}
	return NULL;
}

static const struct nvidia_rm_decoder *
lookup_rm_decoder(const uint64_t nr)
{
	size_t i;

	for (i = 0; i < ARRAY_SIZE(rm_decoders); ++i) {
		if (rm_decoders[i].cmd == nr)
			return &rm_decoders[i];
	}
	return NULL;
}

/*
 * Called from ioctl_decode_command_number() to print the request name.  The
 * return value records only that a name was printed; the ioctlent lookup is
 * still allowed to run, since it owns the unrelated 'F'-magic framebuffer
 * entries.
 */
int
nvidia_ioctl_decode_command_number(struct tcb *const tcp)
{
	const unsigned int code = tcp->u_arg[1];
	const enum nvidia_device device =
		nvidia_device_of(tcp, (int) tcp->u_arg[0]);
	const char *name = NULL;

	switch (device) {
	case NV_DEVICE_RM:
		/*
		 * RM escapes share magic 'F' with the framebuffer ioctls, so
		 * only request numbers nv_esc_rm knows are claimed here.
		 */
		if (_IOC_TYPE(code) != 'F')
			break;
		/*
		 * NV_ESC_ATTACH_GPUS_TO_FD encodes the GPU count in the size
		 * field (4 * N), so one xlat entry cannot name it.  The
		 * description models N=1..8 as separate const names; larger
		 * requests keep the generic _IOC(...) rendering.
		 */
		if (_IOC_NR(code) == NV_ESC_NR_ATTACH_GPUS_TO_FD) {
			const unsigned int n =
				_IOC_SIZE(code) / sizeof(uint32_t);

			if (_IOC_SIZE(code) % sizeof(uint32_t) != 0 ||
			    n < 1 || n > 8)
				return 0;
			if (n == 1)
				tprints("NV_ESC_ATTACH_GPUS_TO_FD");
			else
				tprintf("NV_ESC_ATTACH_GPUS_TO_FD_%u", n);
			return 1;
		}
		name = xlookup(nv_esc_rm, _IOC_NR(code));
		break;
	case NV_DEVICE_UVM:
		/*
		 * UVM commands are bare integers, so the whole argument is the
		 * command and _IOC_TYPE() is not part of the encoding.
		 */
		name = xlookup(uvm_ioctl, code);
		break;
	default:
		break;
	}

	if (!name)
		return 0;

	tprints(name);
	return 1;
}

/*
 * NVKMS: struct NvKmsIoctlParams { __u32 cmd; __u32 size; __u64 address; }
 * passed through the single _IOWR('m', 0, ...) entry point.  The inner command
 * word is a name space syzkaller does not describe, so its value is printed
 * but never named.
 */
static int
nvidia_modeset_decode(struct tcb *const tcp, const unsigned int code,
		      const kernel_ulong_t arg)
{
	struct nv_ioctl_xfer a;

	if (_IOC_TYPE(code) != NVKMS_IOCTL_MAGIC
	    || _IOC_NR(code) != NVKMS_IOCTL_CMD
	    || _IOC_SIZE(code) != sizeof(a))
		return 0;

	tprints(", ");
	if (umoven_or_printaddr_ignore_syserror(tcp, arg, sizeof(a), &a))
		return RVAL_DECODED | 1;

	tprints("{");
	PRINT_KLX("cmd", a.cmd);
	tprintf(", size=%u, ", a.size);
	PRINT_KLX("address", a.ptr);
	tprints("}");
	return RVAL_DECODED | 1;
}

int
nvidia_ioctl(struct tcb *const tcp, const unsigned int code,
	     const kernel_ulong_t arg)
{
	const enum nvidia_device device =
		nvidia_device_of(tcp, (int) tcp->u_arg[0]);

	/*
	 * Structs are printed on exit: several of the requests are queries
	 * whose result - including the status field - only exists once the
	 * call has returned, and the request name is already printed on entry
	 * by nvidia_ioctl_decode_command_number().
	 */
	if (entering(tcp))
		return 0;

	switch (device) {
	case NV_DEVICE_RM: {
		const struct nvidia_rm_decoder *decoder =
			lookup_rm_decoder(_IOC_NR(code));

		if (!decoder)
			return 0;
		return decoder->print(tcp, arg, _IOC_SIZE(code))
		       ? RVAL_DECODED | 1 : 0;
	}
	case NV_DEVICE_UVM: {
		const struct nvidia_decoder *decoder = lookup_uvm_decoder(code);

		if (!decoder)
			return 0;
		return decoder->print(tcp, arg) ? RVAL_DECODED | 1 : 0;
	}
	case NV_DEVICE_MODESET:
		return nvidia_modeset_decode(tcp, code, arg);
	default:
		return 0;
	}
}
