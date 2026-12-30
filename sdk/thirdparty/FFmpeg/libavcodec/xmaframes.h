/*
 * Port 1687 (host code round 2, 2026-12-27): the XMA frame decoder's samples, read where it made them.
 *
 * This file is part of FFmpeg.
 *
 * FFmpeg is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * FFmpeg is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with FFmpeg; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#ifndef AVCODEC_XMAFRAMES_H
#define AVCODEC_XMAFRAMES_H

#include <stdint.h>

/**
 * What a caller of ff_xmaframes_decoder's decode() can put into AVFrame.opaque, with data[0] NULL and format, channels and nb_samples as the
 * decoder's: take() is called during decode() when a frame is given (got_frame is set then, as always), with the decoder's own samples of each
 * channel. They are good until take() returns; nothing is copied, and the frame's data stays NULL. A frame that does not fit the decoder gets a
 * buffer of FFmpeg's, as any other (AVFrame.buf[0] is set then), and take() is not called.
 */
typedef struct XmaFrameTaker {
    void (*take)(struct XmaFrameTaker *taker, const uint8_t *const *samples);
} XmaFrameTaker;

#endif /* AVCODEC_XMAFRAMES_H */
