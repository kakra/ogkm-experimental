/* SPDX-License-Identifier: MIT */
/*
 * Frame data of a Vulkan swapchain, shared between the gpuwatch layer
 * (writer, one per swapchain) and gpuwatch (reader).
 *
 * The layer creates /dev/shm/gpuwatch-vk-<pid>-<seq>, where seq counts
 * the swapchains of the process, and maps it. The file is a header page
 * followed by two rings: one record per vkQueuePresentKHR on that
 * swapchain, and one GPU record per frame whose GPU time the layer
 * measured, which comes a few frames later. For each ring the writer
 * stores a record and then publishes it by incrementing its write index
 * (release); a reader loads the index (acquire), copies the records it has
 * not seen, and discards those the writer may have overwritten meanwhile
 * (see gpuwatch_shm_record_valid).
 *
 * All times are CLOCK_MONOTONIC in ns. Fields other than the write
 * indices and reader_heartbeat_ns are written once, before the first
 * record.
 */
#ifndef GPUWATCH_SHM_H
#define GPUWATCH_SHM_H

#include <stdint.h>

#ifdef __cplusplus
#define GPUWATCH_SHM_ALIGN64 alignas(64)
#else
#define GPUWATCH_SHM_ALIGN64 _Alignas(64)
#endif

#define GPUWATCH_SHM_PREFIX "gpuwatch-vk-"
#define GPUWATCH_SHM_MAGIC 0x31766b7774617767ULL /* "gwatwkv1" little endian */
/* Any change of the layout bumps it; readers take only their own. */
#define GPUWATCH_SHM_VERSION 1u
#define GPUWATCH_SHM_HEADER_SIZE 4096u
#define GPUWATCH_SHM_RECORDS 4096u
#define GPUWATCH_SHM_GPU_RECORDS 4096u
/* A reader counts as active while its heartbeat is younger than this. */
#define GPUWATCH_SHM_READER_TIMEOUT_NS 2000000000ULL

/* One present. acquire_ns and wait_ns are the time the presenting thread
 * was blocked in Vulkan since the previous present, both part of app_ns;
 * other threads and waits outside of Vulkan are not seen. */
struct gpuwatch_shm_record {
	uint64_t present_ns;    /* entry into vkQueuePresentKHR */
	uint32_t app_ns;        /* since the previous present returned */
	uint32_t present_spent_ns; /* in the present call below the layer */
	uint32_t acquire_ns;    /* in vkAcquireNextImage(2)KHR */
	uint32_t wait_ns;       /* in fence, semaphore and idle waits */
	uint32_t tid;           /* the presenting thread */
	uint32_t seq;           /* low 32 bits of the record's index */
};

/* The GPU time of one frame: the command buffers submitted on the device
 * since the previous present, from the start of the first to the end of
 * the last of each submission, as measured with timestamp queries. */
struct gpuwatch_shm_gpu_record {
	uint64_t present_ns;    /* of the frame's record */
	uint64_t record_index;  /* the frame's record in the present ring */
	uint32_t busy_ns;       /* union of the submissions' intervals */
	uint32_t span_ns;       /* first start to last end */
	uint32_t submissions;   /* measured submissions in the frame */
	uint32_t seq;           /* low 32 bits of this record's index */
};

struct gpuwatch_shm_header {
	uint64_t magic;
	uint32_t version;
	uint32_t header_size;   /* records start here */
	uint32_t record_size;
	uint32_t record_count;
	int32_t pid;            /* getpid() of the writer */
	uint32_t flags;         /* none defined yet */
	uint32_t gpu_offset;    /* GPU records start here */
	uint32_t gpu_record_size;
	uint32_t gpu_record_count;
	uint32_t reserved1;
	uint64_t start_time;    /* /proc/<pid>/stat field 22, against pid reuse */
	uint64_t created_ns;
	char comm[16];          /* /proc/self/comm */
	char exe[64];           /* base name of argv[0] (the .exe under Wine) */
	char app_name[64];      /* VkApplicationInfo */
	char engine_name[64];
	uint32_t app_version;
	uint32_t engine_version;
	uint32_t api_version;
	uint32_t swapchain_seq;
	uint32_t width;
	uint32_t height;
	uint32_t format;        /* VkFormat */
	uint32_t present_mode;  /* VkPresentModeKHR */
	uint32_t image_count;
	uint32_t reserved0;
	/* Own cache lines: the writer stores write_index every frame, the
	 * reader its heartbeat a few times a second. */
	GPUWATCH_SHM_ALIGN64 uint64_t write_index;  /* records written, monotonic */
	GPUWATCH_SHM_ALIGN64 uint64_t reader_heartbeat_ns;
	GPUWATCH_SHM_ALIGN64 uint64_t gpu_write_index;  /* GPU records written */
	/* How the GPU timing of the device goes, counted since it started:
	 * written by the layer at presents, each field on its own (relaxed),
	 * for diagnosis. */
	GPUWATCH_SHM_ALIGN64 uint64_t gpu_frames;       /* frames with a GPU record */
	uint64_t gpu_frames_incomplete;  /* frames with an unmeasured submission */
	uint64_t gpu_submissions;        /* submissions measured */
	uint64_t gpu_submissions_copy;   /* on queues without graphics/compute: not counted */
	uint64_t gpu_submissions_full;   /* skipped: query ring or frame full */
	uint64_t gpu_submissions_other;  /* skipped: protected, device masks, unknown queue */
	uint64_t gpu_busy_ns;            /* GPU time of the measured frames, summed */
	uint64_t gpu_overlap_ns;         /* left out as earlier frames' work still ran */
};

#ifdef __cplusplus
static_assert(sizeof(gpuwatch_shm_record) == 32, "record layout");
static_assert(sizeof(gpuwatch_shm_gpu_record) == 32, "GPU record layout");
static_assert(sizeof(gpuwatch_shm_header) <= GPUWATCH_SHM_HEADER_SIZE, "header layout");
#else
_Static_assert(sizeof(struct gpuwatch_shm_record) == 32, "record layout");
_Static_assert(sizeof(struct gpuwatch_shm_gpu_record) == 32, "GPU record layout");
_Static_assert(sizeof(struct gpuwatch_shm_header) <= GPUWATCH_SHM_HEADER_SIZE, "header layout");
#endif

#define GPUWATCH_SHM_GPU_OFFSET \
	(GPUWATCH_SHM_HEADER_SIZE + GPUWATCH_SHM_RECORDS * sizeof(struct gpuwatch_shm_record))
#define GPUWATCH_SHM_FILE_SIZE \
	(GPUWATCH_SHM_GPU_OFFSET + GPUWATCH_SHM_GPU_RECORDS * sizeof(struct gpuwatch_shm_gpu_record))

static inline struct gpuwatch_shm_record *gpuwatch_shm_records(struct gpuwatch_shm_header *h)
{
	return (struct gpuwatch_shm_record *)((char *)h + h->header_size);
}

/* Writer: appends a record. Single producer per file. */
static inline void gpuwatch_shm_write(struct gpuwatch_shm_header *h, uint64_t present_ns,
				      uint32_t app_ns, uint32_t present_spent_ns, uint32_t acquire_ns,
				      uint32_t wait_ns, uint32_t tid)
{
	const uint64_t index = __atomic_load_n(&h->write_index, __ATOMIC_RELAXED);
	struct gpuwatch_shm_record *r = &gpuwatch_shm_records(h)[index % h->record_count];
	/* Readers that see any of the stores below also see write_index at
	 * index, so they can tell that the slot is being reused. */
	__atomic_thread_fence(__ATOMIC_RELEASE);
	__atomic_store_n(&r->present_ns, present_ns, __ATOMIC_RELAXED);
	__atomic_store_n(&r->app_ns, app_ns, __ATOMIC_RELAXED);
	__atomic_store_n(&r->present_spent_ns, present_spent_ns, __ATOMIC_RELAXED);
	__atomic_store_n(&r->acquire_ns, acquire_ns, __ATOMIC_RELAXED);
	__atomic_store_n(&r->wait_ns, wait_ns, __ATOMIC_RELAXED);
	__atomic_store_n(&r->tid, tid, __ATOMIC_RELAXED);
	__atomic_store_n(&r->seq, (uint32_t)index, __ATOMIC_RELAXED);
	__atomic_store_n(&h->write_index, index + 1, __ATOMIC_RELEASE);
}

/* Reader: the records written so far. */
static inline uint64_t gpuwatch_shm_written(const struct gpuwatch_shm_header *h)
{
	return __atomic_load_n(&h->write_index, __ATOMIC_ACQUIRE);
}

/* Reader: copies record `index`; check it with gpuwatch_shm_record_valid. */
static inline void gpuwatch_shm_read(const struct gpuwatch_shm_header *h, uint64_t index,
				     struct gpuwatch_shm_record *copy)
{
	const struct gpuwatch_shm_record *r = (const struct gpuwatch_shm_record *)
		((const char *)h + h->header_size) + index % h->record_count;
	copy->present_ns = __atomic_load_n(&r->present_ns, __ATOMIC_RELAXED);
	copy->app_ns = __atomic_load_n(&r->app_ns, __ATOMIC_RELAXED);
	copy->present_spent_ns = __atomic_load_n(&r->present_spent_ns, __ATOMIC_RELAXED);
	copy->acquire_ns = __atomic_load_n(&r->acquire_ns, __ATOMIC_RELAXED);
	copy->wait_ns = __atomic_load_n(&r->wait_ns, __ATOMIC_RELAXED);
	copy->tid = __atomic_load_n(&r->tid, __ATOMIC_RELAXED);
	copy->seq = __atomic_load_n(&r->seq, __ATOMIC_RELAXED);
}

/* Reader: whether a copy of record `index`, made after loading
 * write_index with acquire, is intact. Call after the copy. */
static inline int gpuwatch_shm_record_valid(const struct gpuwatch_shm_header *h, uint64_t index,
					    const struct gpuwatch_shm_record *copy)
{
	__atomic_thread_fence(__ATOMIC_ACQUIRE);
	const uint64_t now = __atomic_load_n(&h->write_index, __ATOMIC_RELAXED);
	/* The writer starts on the slot again once it published index +
	 * record_count - 1, i.e. write_index reached index + record_count. */
	return now - index < h->record_count && copy->seq == (uint32_t)index;
}

/* The same for the GPU ring. */
static inline struct gpuwatch_shm_gpu_record *gpuwatch_shm_gpu_records(struct gpuwatch_shm_header *h)
{
	return (struct gpuwatch_shm_gpu_record *)((char *)h + h->gpu_offset);
}

static inline void gpuwatch_shm_gpu_write(struct gpuwatch_shm_header *h, uint64_t present_ns,
					  uint64_t record_index, uint32_t busy_ns, uint32_t span_ns,
					  uint32_t submissions)
{
	const uint64_t index = __atomic_load_n(&h->gpu_write_index, __ATOMIC_RELAXED);
	struct gpuwatch_shm_gpu_record *r = &gpuwatch_shm_gpu_records(h)[index % h->gpu_record_count];
	__atomic_thread_fence(__ATOMIC_RELEASE);
	__atomic_store_n(&r->present_ns, present_ns, __ATOMIC_RELAXED);
	__atomic_store_n(&r->record_index, record_index, __ATOMIC_RELAXED);
	__atomic_store_n(&r->busy_ns, busy_ns, __ATOMIC_RELAXED);
	__atomic_store_n(&r->span_ns, span_ns, __ATOMIC_RELAXED);
	__atomic_store_n(&r->submissions, submissions, __ATOMIC_RELAXED);
	__atomic_store_n(&r->seq, (uint32_t)index, __ATOMIC_RELAXED);
	__atomic_store_n(&h->gpu_write_index, index + 1, __ATOMIC_RELEASE);
}

static inline uint64_t gpuwatch_shm_gpu_written(const struct gpuwatch_shm_header *h)
{
	return __atomic_load_n(&h->gpu_write_index, __ATOMIC_ACQUIRE);
}

static inline void gpuwatch_shm_gpu_read(const struct gpuwatch_shm_header *h, uint64_t index,
					 struct gpuwatch_shm_gpu_record *copy)
{
	const struct gpuwatch_shm_gpu_record *r = (const struct gpuwatch_shm_gpu_record *)
		((const char *)h + h->gpu_offset) + index % h->gpu_record_count;
	copy->present_ns = __atomic_load_n(&r->present_ns, __ATOMIC_RELAXED);
	copy->record_index = __atomic_load_n(&r->record_index, __ATOMIC_RELAXED);
	copy->busy_ns = __atomic_load_n(&r->busy_ns, __ATOMIC_RELAXED);
	copy->span_ns = __atomic_load_n(&r->span_ns, __ATOMIC_RELAXED);
	copy->submissions = __atomic_load_n(&r->submissions, __ATOMIC_RELAXED);
	copy->seq = __atomic_load_n(&r->seq, __ATOMIC_RELAXED);
}

static inline int gpuwatch_shm_gpu_record_valid(const struct gpuwatch_shm_header *h, uint64_t index,
						const struct gpuwatch_shm_gpu_record *copy)
{
	__atomic_thread_fence(__ATOMIC_ACQUIRE);
	const uint64_t now = __atomic_load_n(&h->gpu_write_index, __ATOMIC_RELAXED);
	return now - index < h->gpu_record_count && copy->seq == (uint32_t)index;
}

#endif
