#ifndef GAME_IOCTL_H
#define GAME_IOCTL_H
#include <sys/ioctl.h>
/* Same ioctl ABI as the three original my_ioctl.h files. */
#define MY_IOCTL_CMD_LED_ON     _IO('k', 4)
#define MY_IOCTL_CMD_LED_OFF    _IO('k', 5)
#define MY_IOCTL_CMD_GET_DIST   _IOR('m', 1, int)
#define MY_IOCTL_CMD_BUZZER_ON  _IOW('k', 8, int)
#define MY_IOCTL_CMD_BUZZER_OFF _IO('k', 9)
#endif
