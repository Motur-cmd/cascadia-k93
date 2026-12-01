/* evgest -- inject a synthetic one-finger tap or swipe into a touchscreen
 * evdev node, in screen pixels (scaled by the device's ABS_MT ranges onto
 * a W x H screen, default 1024x768).
 *   evgest DEV X Y               tap
 *   evgest DEV X0 Y0 X1 Y1       swipe (12 steps over ~240 ms)
 * env EVGEST_W, EVGEST_H: screen size. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/input.h>

static int fd;
static struct input_absinfo ax, ay;
static int W = 1024, H = 768;

static void ev(int type, int code, int val)
{
	struct input_event e;
	memset(&e, 0, sizeof e);
	e.type = type; e.code = code; e.value = val;
	if (write(fd, &e, sizeof e) != sizeof e)
		perror("write");
}

static void pos(double x, double y)
{
	int ux = ax.minimum + (int)(x * (ax.maximum - ax.minimum) / W);
	int uy = ay.minimum + (int)(y * (ay.maximum - ay.minimum) / H);
	ev(EV_ABS, ABS_MT_POSITION_X, ux);
	ev(EV_ABS, ABS_MT_POSITION_Y, uy);
	ev(EV_ABS, ABS_X, ux);
	ev(EV_ABS, ABS_Y, uy);
}

int main(int argc, char **argv)
{
	if (argc != 4 && argc != 6) {
		fprintf(stderr, "usage: evgest DEV X Y | evgest DEV X0 Y0 X1 Y1\n");
		return 2;
	}
	if (getenv("EVGEST_W")) W = atoi(getenv("EVGEST_W"));
	if (getenv("EVGEST_H")) H = atoi(getenv("EVGEST_H"));
	fd = open(argv[1], O_RDWR);
	if (fd < 0) { perror("open"); return 1; }
	if (ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &ax) < 0 ||
	    ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &ay) < 0) {
		perror("EVIOCGABS"); return 1;
	}
	fprintf(stderr, "abs x %d..%d y %d..%d, screen %dx%d\n",
		ax.minimum, ax.maximum, ay.minimum, ay.maximum, W, H);
	double x0 = atof(argv[2]), y0 = atof(argv[3]);
	ev(EV_ABS, ABS_MT_SLOT, 0);
	ev(EV_ABS, ABS_MT_TRACKING_ID, 78);
	pos(x0, y0);
	ev(EV_KEY, BTN_TOUCH, 1);
	ev(EV_SYN, SYN_REPORT, 0);
	if (argc == 6) {
		double x1 = atof(argv[4]), y1 = atof(argv[5]);
		for (int i = 1; i <= 12; i++) {
			usleep(20000);
			pos(x0 + (x1 - x0) * i / 12, y0 + (y1 - y0) * i / 12);
			ev(EV_SYN, SYN_REPORT, 0);
		}
	}
	usleep(80000);
	ev(EV_ABS, ABS_MT_TRACKING_ID, -1);
	ev(EV_KEY, BTN_TOUCH, 0);
	ev(EV_SYN, SYN_REPORT, 0);
	close(fd);
	return 0;
}
