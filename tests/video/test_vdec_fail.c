// The kernel refuses one ioctl while the decoder's picture buffers are being set up: the decoder must say it is gone
// (E_FATAL, on that call and every later one), so the session reconnects, and not wait for pictures that cannot come.
// ioctl and open are stand ins (-Wl,--wrap): a small M2M device in this file, no decoder needed. GPLv3.
#define _GNU_SOURCE
#include "v4l2_decoder.h"

#include <errno.h>
#include <linux/videodev2.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

static int checks, failed;
#define CHECK(c)                                                              \
	do {                                                                  \
		checks++;                                                     \
		if (!(c)) {                                                   \
			failed++;                                             \
			fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); \
		}                                                             \
	} while (0)

#define CAP V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE

static struct {
	unsigned long fail;    // this ioctl on CAPTURE fails once (ENOMEM), the times before it (skip) not
	int skip;
	int events;            // SOURCE_CHANGE events waiting
	uint32_t w, h;
	int streaming;
	int queued;            // CAPTURE buffers with the driver
	int pictures;          // pictures to hand out
	int last;              // the LAST marker is due (an empty buffer)
	int last_shown;        // or it is on the last of the pictures
	int drained;           // LAST was handed out: EPIPE until STREAMOFF
	int fd;
} K;

int __wrap_open(const char *path, int flags, ...)
{
	(void)path;
	(void)flags;
	K.fd = memfd_create("vdec", 0);
	if (ftruncate(K.fd, 1 << 20))
		return -1;
	return K.fd;
}

static int refuse(int e)
{
	errno = e;
	return -1;
}

static int due(unsigned long req)
{
	if (K.fail != req || K.skip-- > 0)
		return 0;
	K.fail = 0;
	return 1;
}

int __wrap_ioctl(int fd, unsigned long req, ...)
{
	va_list ap;
	va_start(ap, req);
	void *arg = va_arg(ap, void *);
	va_end(ap);
	(void)fd;
	switch (req) {
	case VIDIOC_QUERYCAP:
		((struct v4l2_capability *)arg)->capabilities = V4L2_CAP_VIDEO_M2M_MPLANE | V4L2_CAP_STREAMING;
		return 0;
	case VIDIOC_S_FMT:
	case VIDIOC_G_FMT: {
		struct v4l2_format *f = arg;
		if (f->type != CAP)
			return 0;
		if (due(req))
			return refuse(EIO);
		f->fmt.pix_mp.pixelformat = V4L2_PIX_FMT_NV12;
		f->fmt.pix_mp.width = K.w;
		f->fmt.pix_mp.height = K.h;
		f->fmt.pix_mp.num_planes = 1;
		f->fmt.pix_mp.plane_fmt[0].bytesperline = K.w;
		f->fmt.pix_mp.plane_fmt[0].sizeimage = K.w * K.h * 3 / 2;
		return 0;
	}
	case VIDIOC_REQBUFS: {
		struct v4l2_requestbuffers *rb = arg;
		return rb->type == CAP && rb->count && due(req) ? refuse(ENOMEM) : 0;
	}
	case VIDIOC_QUERYBUF: {
		struct v4l2_buffer *b = arg;
		if (b->type == CAP && due(req))
			return refuse(ENOMEM);
		b->m.planes[0].length = 65536;
		b->m.planes[0].m.mem_offset = b->type == CAP ? 0 : b->index * 65536;
		return 0;
	}
	case VIDIOC_EXPBUF:
		if (due(req))
			return refuse(ENOMEM);
		((struct v4l2_exportbuffer *)arg)->fd = dup(K.fd);
		return 0;
	case VIDIOC_QBUF:
		if (((struct v4l2_buffer *)arg)->type == CAP) {
			if (due(req))
				return refuse(ENOMEM);
			K.queued++;
		}
		return 0;
	case VIDIOC_STREAMON:
	case VIDIOC_STREAMOFF:
		if (*(int *)arg == CAP) {
			if (due(req))
				return refuse(ENOMEM);
			K.streaming = req == VIDIOC_STREAMON;
			if (!K.streaming)
				K.queued = K.drained = 0;
		}
		return 0;
	case VIDIOC_DQEVENT:
		if (!K.events)
			return refuse(ENOENT);
		K.events--;
		((struct v4l2_event *)arg)->type = V4L2_EVENT_SOURCE_CHANGE;
		return 0;
	case VIDIOC_DQBUF: {
		struct v4l2_buffer *b = arg;
		if (b->type == CAP && K.drained)
			return refuse(EPIPE);
		if (b->type != CAP || !K.streaming || !(K.pictures || K.last))
			return refuse(EAGAIN);
		b->index = K.pictures ? 0 : 1;
		b->m.planes[0].bytesused = K.pictures ? 1000 : 0;
		K.queued--;
		if (K.pictures && (--K.pictures || !K.last_shown))
			return 0;
		K.last = K.last_shown = 0;
		K.drained = 1;
		b->flags = V4L2_BUF_FLAG_LAST;
		return 0;
	}
	case VIDIOC_SUBSCRIBE_EVENT: return 0;
	}
	return refuse(EINVAL);
}

static mlxr_vdec *start(void)
{
	memset(&K, 0, sizeof(K));
	K.w = 1920;
	K.h = 1088;
	mlxr_vdec_config c;
	mlxr_vdec_config_defaults(&c);
	mlxr_vdec *d = NULL;
	CHECK(mlxr_vdec_open(&c, &d) == MLXR_VDEC_OK);
	return d;
}

static const struct {
	unsigned long req;
	const char *name;
} kSteps[] = {
	{ VIDIOC_G_FMT, "G_FMT" }, { VIDIOC_REQBUFS, "REQBUFS" }, { VIDIOC_QUERYBUF, "QUERYBUF" },
	{ VIDIOC_EXPBUF, "EXPBUF" }, { VIDIOC_QBUF, "QBUF" }, { VIDIOC_STREAMON, "STREAMON" },
};

int main(void)
{
	mlxr_vframe f;
	for (size_t k = 0; k < sizeof(kSteps) / sizeof(kSteps[0]); k++) {
		// At the stream's start
		mlxr_vdec *d = start();
		CHECK(mlxr_vdec_receive(d, &f, 0) == MLXR_VDEC_AGAIN);
		K.events = 1;
		K.fail = kSteps[k].req;
		int r = mlxr_vdec_receive(d, &f, 0), again = mlxr_vdec_receive(d, &f, 0);
		if (r != MLXR_VDEC_E_FATAL || again != MLXR_VDEC_E_FATAL)
			printf("start, %s refused: %s, then %s\n", kSteps[k].name, mlxr_vdec_status_str(r),
			       mlxr_vdec_status_str(again));
		CHECK(r == MLXR_VDEC_E_FATAL && again == MLXR_VDEC_E_FATAL);
		mlxr_vdec_close(d);

		// At a change of size, with a picture still held first: that is only asked again
		d = start();
		K.events = 1;
		K.pictures = 1;
		CHECK(mlxr_vdec_receive(d, &f, 0) == MLXR_VDEC_OK);
		K.w = 2560;
		K.h = 1440;
		K.events = 1;
		K.last = 1;
		CHECK(mlxr_vdec_receive(d, &f, 0) == MLXR_VDEC_FORMAT_CHANGE);
		mlxr_vframe held = f;
		CHECK(mlxr_vdec_apply_format_change(d) == MLXR_VDEC_E_INVALID);
		CHECK(mlxr_vdec_receive(d, &f, 0) == MLXR_VDEC_FORMAT_CHANGE);
		CHECK(mlxr_vdec_release(d, &held) == MLXR_VDEC_OK);
		K.fail = kSteps[k].req;
		CHECK(mlxr_vdec_apply_format_change(d) != MLXR_VDEC_OK);
		r = mlxr_vdec_receive(d, &f, 0);
		again = mlxr_vdec_receive(d, &f, 0);
		if (r != MLXR_VDEC_E_FATAL || again != MLXR_VDEC_E_FATAL)
			printf("size change, %s refused: %s, then %s\n", kSteps[k].name, mlxr_vdec_status_str(r),
			       mlxr_vdec_status_str(again));
		CHECK(r == MLXR_VDEC_E_FATAL && again == MLXR_VDEC_E_FATAL);
		mlxr_vdec_close(d);
	}
	// The same size again: CAPTURE is restarted with the buffers it has. No picture comes with it, after the empty LAST
	// buffer (way 0) or with that one already out (1)
	static const unsigned long kRestart[] = { 0, VIDIOC_STREAMON, VIDIOC_QBUF };
	for (int k = 0; k < 6; k++) {
		int fail = k / 2, way = k % 2;
		mlxr_vdec *d = start();
		K.events = 1;
		K.pictures = 1;
		CHECK(mlxr_vdec_receive(d, &f, 0) == MLXR_VDEC_OK && mlxr_vdec_release(d, &f) == MLXR_VDEC_OK);
		K.events = 1;
		if (way)
			K.drained = 1;
		else
			K.last = 1;
		K.fail = kRestart[fail];
		int r = mlxr_vdec_receive(d, &f, 0);
		K.pictures = 1;
		memset(&f, 0xAA, sizeof(f));
		int again = mlxr_vdec_receive(d, &f, 0);
		if (fail)
			CHECK(r == MLXR_VDEC_E_FATAL && again == MLXR_VDEC_E_FATAL);
		else
			CHECK(r == MLXR_VDEC_AGAIN && again == MLXR_VDEC_OK && f.width == 1920 && f.index == 0);
		mlxr_vdec_close(d);
	}
	// LAST on a picture and the first ioctl after it refused, a new size (way 0) or the same one: the picture comes out
	// all the same and its buffer goes back, so the next try is not stuck on it
	for (int way = 0; way < 2; way++) {
		mlxr_vdec *d = start();
		K.events = 1;
		K.pictures = 1;
		CHECK(mlxr_vdec_receive(d, &f, 0) == MLXR_VDEC_OK && mlxr_vdec_release(d, &f) == MLXR_VDEC_OK);
		int all = K.queued;
		if (!way) {
			K.w = 2560;
			K.h = 1440;
		}
		K.events = 1;
		K.pictures = 1;
		K.last_shown = 1;
		K.fail = way ? VIDIOC_STREAMOFF : VIDIOC_G_FMT;
		int r = mlxr_vdec_receive(d, &f, 0);
		CHECK(r == MLXR_VDEC_OK && K.fail == 0);
		mlxr_vframe held = f;
		int again = mlxr_vdec_receive(d, &f, 0);
		CHECK(again == (way ? MLXR_VDEC_AGAIN : MLXR_VDEC_FORMAT_CHANGE));
		if (r == MLXR_VDEC_OK)
			CHECK(mlxr_vdec_release(d, &held) == MLXR_VDEC_OK);
		if (!way)
			CHECK(mlxr_vdec_apply_format_change(d) == MLXR_VDEC_OK);
		CHECK(K.queued == all);
		K.pictures = 1;
		CHECK(mlxr_vdec_receive(d, &f, 0) == MLXR_VDEC_OK && f.width == (way ? 1920u : 2560u));
		mlxr_vdec_close(d);
	}
	// And a set up that goes well after it
	mlxr_vdec *d = start();
	K.events = 1;
	K.pictures = 1;
	CHECK(mlxr_vdec_receive(d, &f, 0) == MLXR_VDEC_OK && f.width == 1920);
	mlxr_vdec_close(d);
	printf("video_vdec_fail: %d checks, %d failed\n", checks, failed);
	return failed != 0;
}
