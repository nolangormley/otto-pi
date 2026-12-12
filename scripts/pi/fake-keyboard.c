// Creates a virtual USB keyboard via /dev/uinput and types a key sequence, to test
// OTTO's evdev input without hardware. Run as root:  sudo ./fake-keyboard
// Sequence: 2 (synth page), q x3 (blue encoder +3), a (blue -1), z (page A), 1 (arp), F1.
#include <fcntl.h>
#include <linux/uinput.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static void emit(int fd, int type, int code, int val) {
  struct input_event ie = {0};
  ie.type = type; ie.code = code; ie.value = val;
  write(fd, &ie, sizeof(ie));
}
static void tap(int fd, int key) {
  emit(fd, EV_KEY, key, 1); emit(fd, EV_SYN, SYN_REPORT, 0); usleep(80000);
  emit(fd, EV_KEY, key, 0); emit(fd, EV_SYN, SYN_REPORT, 0); usleep(300000);
}
int main(void) {
  int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
  if (fd < 0) { perror("open /dev/uinput"); return 1; }
  ioctl(fd, UI_SET_EVBIT, EV_KEY);
  for (int k = 1; k < 128; k++) ioctl(fd, UI_SET_KEYBIT, k);
  struct uinput_setup us = {0};
  us.id.bustype = BUS_USB; us.id.vendor = 0x1234; us.id.product = 0x5678;
  strcpy(us.name, "otto-test-keyboard");
  ioctl(fd, UI_DEV_SETUP, &us);
  ioctl(fd, UI_DEV_CREATE);
  printf("created; waiting 4 s for OTTO to pick it up\n"); fflush(stdout);
  sleep(4);
  int seq[] = {KEY_2, KEY_Q, KEY_Q, KEY_Q, KEY_A, KEY_Z, KEY_1, KEY_F1};
  for (unsigned i = 0; i < sizeof(seq) / sizeof(seq[0]); i++) tap(fd, seq[i]);
  // alt+q = seq0 (piano key)
  emit(fd, EV_KEY, KEY_LEFTALT, 1); emit(fd, EV_SYN, SYN_REPORT, 0); usleep(50000);
  tap(fd, KEY_Q);
  emit(fd, EV_KEY, KEY_LEFTALT, 0); emit(fd, EV_SYN, SYN_REPORT, 0);
  sleep(1);
  ioctl(fd, UI_DEV_DESTROY);
  close(fd);
  printf("done\n");
  return 0;
}
