#define _GNU_SOURCE
#include <linux/input.h>
#include <linux/uinput.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <time.h>
static void emit(int fd, int type, int code, int value) { struct input_event ev; memset(&ev,0,sizeof ev); ev.type=type; ev.code=code; ev.value=value; write(fd,&ev,sizeof ev); }
static void key(int fd, int code) { emit(fd, EV_KEY, code, 1); emit(fd, EV_SYN, SYN_REPORT, 0); usleep(40000); emit(fd, EV_KEY, code, 0); emit(fd, EV_SYN, SYN_REPORT, 0); usleep(60000); }
int main(int argc, char **argv) {
    if (argc < 2) return 2;
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0) { perror("open /dev/uinput"); return 1; }
    if (ioctl(fd, UI_SET_EVBIT, EV_KEY) < 0) perror("evbit");
    if (ioctl(fd, UI_SET_KEYBIT, KEY_F9) < 0) perror("keybit F9");
    if (ioctl(fd, UI_SET_KEYBIT, KEY_ESC) < 0) perror("keybit ESC");
    struct uinput_setup us;
    memset(&us, 0, sizeof us);
    us.id.bustype = BUS_USB; us.id.vendor = 0x1234; us.id.product = 0x5678; us.id.version = 1;
    snprintf(us.name, sizeof us.name, "obs-settings-test-kbd");
    if (ioctl(fd, UI_DEV_SETUP, &us) < 0) perror("setup");
    if (ioctl(fd, UI_DEV_CREATE) < 0) perror("create");
    usleep(250000);
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "F9") == 0) key(fd, KEY_F9);
        else if (strcmp(argv[i], "ESC") == 0) key(fd, KEY_ESC);
    }
    usleep(150000);
    ioctl(fd, UI_DEV_DESTROY);
    close(fd);
    return 0;
}
