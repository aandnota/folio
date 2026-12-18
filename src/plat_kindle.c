// Kindle 4 (non-touch) backend: FBInk for the e-ink screen, evdev for the buttons.
#include "folio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <signal.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <ucontext.h>
#include "fbink.h"

#ifndef EVIOCGRAB
#define EVIOCGRAB _IOW('E', 0x90, int)
#endif

// The kernel's struct input_event on 32-bit ARM (32-bit timeval), independent of libc time_t size.
struct kev {
	uint32_t sec, usec;
	uint16_t type, code;
	int32_t value;
};

static int fbfd = -1;
static FBInkConfig cfg;
static int evfd[8];
static int nev;
static volatile sig_atomic_t quit;
static char data_dir[1024];

static void on_signal(int s) { (void)s; quit = 1; }

static void on_crash(int sig, siginfo_t *si, void *ctx)
{
	ucontext_t *uc = ctx;
	char buf[900];
	int n = snprintf(buf, sizeof buf,
			 "folio: CRASH signal %d at address %p\n"
			 "folio:   last step: %s %s\n"
			 "folio:   pc=%08lx lr=%08lx sp=%08lx\n",
			 sig, si->si_addr, g_stage, g_stage_arg, uc->uc_mcontext.arm_pc, uc->uc_mcontext.arm_lr,
			 uc->uc_mcontext.arm_sp);
	if (n > 0) write(2, buf, (size_t)n);
	_exit(128 + sig);
}

int plat_init(int argc, char **argv)
{
	// data dir = parent of the directory holding this binary (…/folio/bin/folio → …/folio)
	if (argc > 1) snprintf(data_dir, sizeof data_dir, "%s", argv[1]);
	else {
		char exe[1024];
		ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
		if (n > 0) {
			exe[n] = 0;
			char *s = strrchr(exe, '/');
			if (s) *s = 0;
			s = strrchr(exe, '/');
			if (s) *s = 0;
			snprintf(data_dir, sizeof data_dir, "%s", exe);
		} else snprintf(data_dir, sizeof data_dir, "/mnt/us/extensions/folio");
	}
	struct sigaction sa;
	memset(&sa, 0, sizeof sa);
	sa.sa_sigaction = on_crash;
	sa.sa_flags = SA_SIGINFO;
	sigaction(SIGSEGV, &sa, NULL);
	sigaction(SIGBUS, &sa, NULL);
	sigaction(SIGILL, &sa, NULL);
	sigaction(SIGFPE, &sa, NULL);
	fprintf(stderr, "folio: version 0.1.2\n");
	signal(SIGTERM, on_signal);
	signal(SIGINT, on_signal);

	fbfd = fbink_open();
	if (fbfd < 0) return 0;
	memset(&cfg, 0, sizeof cfg);
	cfg.is_quiet = true;
	cfg.ignore_alpha = true;
	if (fbink_init(fbfd, &cfg) < 0) return 0;

	FBInkState st;
	fbink_get_state(&cfg, &st);
	fprintf(stderr, "folio: device %s (%s), screen %ux%u @ %ubpp\n", st.device_name, st.device_codename,
		st.screen_width, st.screen_height, st.bpp);

	stage("open buttons", NULL);
	for (int i = 0; i < 8; i++) {
		char p[32];
		snprintf(p, sizeof p, "/dev/input/event%d", i);
		int fd = open(p, O_RDONLY | O_NONBLOCK);
		if (fd < 0) continue;
		// grab so the (paused) Kindle UI doesn't replay our presses when it resumes
		ioctl(fd, EVIOCGRAB, 1);
		evfd[nev++] = fd;
	}
	return 1;
}

void plat_present(int x, int y, int w, int h, int flash)
{
	if (fbfd < 0) return;
	static int first = 1;
	if (first) stage("first screen update", NULL);
	cfg.no_refresh = true;
	fbink_print_raw_data(fbfd, canvas, SCR_W, SCR_H, (size_t)SCR_W * SCR_H, 0, 0, &cfg);
	cfg.no_refresh = false;
	cfg.is_flashing = flash ? true : false;
	fbink_refresh(fbfd, (uint32_t)y, (uint32_t)x, (uint32_t)w, (uint32_t)h, &cfg);
	cfg.is_flashing = false;
	if (first) { stage("first screen update done", NULL); first = 0; }
}

static int map_key(int code)
{
	switch (code) {
	case 104: case 191: return K_NEXT;   // left & right page-forward
	case 109: case 193: return K_PREV;   // left & right page-back
	case 103: return K_UP;
	case 108: return K_DOWN;
	case 105: return K_LEFT;
	case 106: return K_RIGHT;
	case 194: case 28: return K_OK;
	case 139: return K_MENU;
	case 158: return K_BACK;
	case 102: return K_HOME;
	case 29: return K_KB;
	}
	return K_NONE;
}

int plat_wait_key(void)
{
	struct pollfd pf[8];
	for (int i = 0; i < nev; i++) {
		pf[i].fd = evfd[i];
		pf[i].events = POLLIN;
	}
	while (!quit) {
		int r = poll(pf, (nfds_t)nev, 1000);
		if (r < 0 && errno != EINTR) return K_QUIT;
		if (r <= 0) continue;
		for (int i = 0; i < nev; i++) {
			if (!(pf[i].revents & POLLIN)) continue;
			struct kev ev;
			while (read(pf[i].fd, &ev, sizeof ev) == (ssize_t)sizeof ev) {
				if (ev.type != 1 /* EV_KEY */ || ev.value != 1) continue;
				int k = map_key(ev.code);
				if (k != K_NONE) return k;
				fprintf(stderr, "folio: unmapped key %u\n", ev.code);
			}
		}
	}
	return K_QUIT;
}

void plat_exit(void)
{
	for (int i = 0; i < nev; i++) {
		ioctl(evfd[i], EVIOCGRAB, 0);
		close(evfd[i]);
	}
	if (fbfd >= 0) fbink_close(fbfd);
}

const char *plat_docs_dir(void)
{
	const char *d = getenv("FOLIO_DOCS");
	return d ? d : "/mnt/us/documents";
}

const char *plat_data_dir(void) { return data_dir; }

int plat_battery(void)
{
	FILE *f = fopen("/sys/devices/system/yoshi_battery/yoshi_battery0/battery_capacity", "r");
	if (!f) return -1;
	int v = -1;
	if (fscanf(f, "%d", &v) != 1) v = -1;
	fclose(f);
	return v;
}
