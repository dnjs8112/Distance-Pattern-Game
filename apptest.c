#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>
#include <sys/ioctl.h>
#include "my_ioctl.h"

#define DEV_NAME "/dev/mybuzzer"
#define RBUF_MAX 100

int main(int argc, char *argv[])
{
	int fd;

	fd = open(DEV_NAME, O_RDWR);
	if(fd == -1) {
		printf("apptest: %s (%d)\n", strerror(errno), __LINE__);
		return EXIT_FAILURE;
	}
	printf("apptest: %s opened\n", DEV_NAME);

	if(argc == 3) {
		if(strcmp(argv[1], "B") == 0) {
			int ret;

			if(strcmp(argv[2], "SCALE") == 0) {
				/* 도 레 미 파 솔 라 시 도 (C4 ~ C5) */
				static const int scale[] = { 262, 294, 330, 349, 392, 440, 494, 523 };
				int i;

				for(i = 0; i < 8; i++) {
					printf("apptest: call ioctl() with MY_IOCTL_CMD_BUZZER_ON (%d Hz)\n", scale[i]);
					ret = ioctl(fd, MY_IOCTL_CMD_BUZZER_ON, &scale[i]);
					if(ret == -1) {
						printf("apptest: %s (%d)\n", strerror(errno), __LINE__);
						break;
					}
					usleep(500 * 1000);
				}
				printf("apptest: call ioctl() with MY_IOCTL_CMD_BUZZER_OFF\n");
				ret = ioctl(fd, MY_IOCTL_CMD_BUZZER_OFF);
				printf("apptest: return value is %d\n", ret);
			}
			else if(strcmp(argv[2], "OFF") == 0) {
				printf("apptest: call ioctl() with MY_IOCTL_CMD_BUZZER_OFF\n");
				ret = ioctl(fd, MY_IOCTL_CMD_BUZZER_OFF);
				printf("apptest: return value is %d\n", ret);
			}
			else {
				int freq = atoi(argv[2]);

				printf("apptest: call ioctl() with MY_IOCTL_CMD_BUZZER_ON (%d Hz)\n", freq);
				ret = ioctl(fd, MY_IOCTL_CMD_BUZZER_ON, &freq);
				printf("apptest: return value is %d\n", ret);
			}
		}
	}

	close(fd);
	printf("apptest: %s closed\n", DEV_NAME);

	return EXIT_SUCCESS;
}
