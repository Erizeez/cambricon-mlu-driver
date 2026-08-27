/*
 * sbts/hpq.h
 *
 * NOTICE:
 * Copyright (C) 2018 Cambricon, Inc. All rights reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the
 * "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sublicense, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to
 * the following conditions:
 *
 * The above copyright notice and this permission notice shall be included
 * in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 * OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
 * IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
 * CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
 * TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
 * SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */
#include <asm/io.h>

#ifndef __HPQ_H
#define __HPQ_H

/* high performance atomic struct
 * producer only write without read
 * cosumer can read with high performance
 * user must INIT!!!!
 */
#define STRUCT_HPAS(name, type) \
struct name { \
	u8 seq; \
	struct name##_as { \
		__le32 rd_seq; \
		__le32 wr_seq; \
		type entry; \
	} *d_as; \
}

#define hpas_read(hpas, val) \
({ \
	unsigned int __ret; \
	unsigned int __time = 9999999; \
	typeof((hpas) + 1) __tmp = hpas; \
	do { \
		__ret = __tmp->d_as->rd_seq; \
		smp_rmb(); \
		memcpy_fromio(val, &__tmp->d_as->entry, sizeof(*val)); \
		__time--; \
		smp_rmb(); \
	} while ((__ret != __tmp->d_as->wr_seq) && __time); \
	(__time ? 1 : 0); \
})

#define hpas_write(hpas, val) \
({ \
	typeof((hpas) + 1) __tmp = hpas; \
	typeof((val) + 1) __val = val; \
	__tmp->seq++; \
	__tmp->d_as->wr_seq = __tmp->seq; \
	 smp_wmb(); \
	memcpy_tocfg(&__tmp->d_as->entry, __val, sizeof(__tmp->d_as->entry)); \
	 smp_wmb(); \
	__tmp->d_as->rd_seq = __tmp->seq; \
	0; \
})

/* be carefull */
#define hpas_init(hpas, buff) \
({ \
	typeof((hpas) + 1) __tmp = hpas; \
	typeof((buff) + 1) __tmpb = buff; \
	memset_io(__tmpb, 0, sizeof(*__tmp->d_as)); \
	__tmp->seq = 0; \
	__tmp->d_as = (typeof(__tmp->d_as)) __tmpb; \
})

#define hpas_reload(hpas, buff) \
({ \
	typeof((hpas) + 1) __tmp = hpas; \
	typeof((buff) + 1) __tmpb = buff; \
	__tmp->d_as = (typeof(__tmp->d_as)) __tmpb; \
	__tmp->seq = 0; \
})

static inline void memcpy_tocfg(void *dst, void *src, int size)
{
	int i = 0;
	int *src_a = (int *)src;
	int *dst_a = (int *)dst;

	BUG_ON(((long)src & 3) || ((long)dst & 3) || (size & 3));

	for (i = 0; i < size/sizeof(*src_a); i++) {
		*(volatile int*)dst_a++ = *(volatile int *)src_a++;
	}
}

#endif
