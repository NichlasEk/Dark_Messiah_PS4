#ifndef DM_IMAGE_WORKERS_H
#define DM_IMAGE_WORKERS_H
#include <stdint.h>
/* Synchronous: only disjoint pixel buffers enter workers, never guest CPU/GPU state. */
void dm_image_bgr_intensity(const uint8_t *src,uint8_t *dst,uint32_t width,
                           uint32_t rows,uint32_t src_stride,uint32_t dst_stride);
void dm_image_workers_shutdown(void);
#endif
