#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include "game_ioctl.h"
#include <pthread.h>

#define MAX_PATTERN_LEN 5
#define LEVEL_COUNT 3 // 입력 하나당 제한 시간(초)

static const char *led_paths[] = {
    "/dev/mydev", "/dev/mydev1", "/dev/mydev2"
};
static int led_fd[] = {-1, -1, -1};
static int key_fd = -1, sensor_fd = -1, buzzer_fd = -1;
static volatile sig_atomic_t stop = 0;

pthread_t thread_id;
pthread_mutex_t g_mutex = PTHREAD_MUTEX_INITIALIZER;

double g_distance = -1.0;
int g_running = 1;
int thread_created = 0;

struct timespec g_measure_time;

static void on_signal(int sig)
{
    (void)sig;
    stop = 1;  
}

static int sleep_ms(int ms)
{
    struct timespec t = {ms / 1000, (ms % 1000) * 1000000L};

    while (!stop) {
        if (nanosleep(&t, &t) == 0) {
            return 0;
        }
        if (errno != EINTR) { 
            perror("nanosleep"); return -1; 
        }
    }
    return -1;
}

static int open_devices(void)
{
    for (int i = 0; i < 3; i++) {
        led_fd[i] = open(led_paths[i], O_RDWR);
        if (led_fd[i] < 0) { 
            perror(led_paths[i]); return -1; 
        }
    }
    key_fd = open("/dev/mydev3", O_RDONLY | O_NONBLOCK);
    if (key_fd < 0) { 
        perror("/dev/mydev3"); return -1; 
    }
    sensor_fd = open("/dev/myhcsr04", O_RDWR);
    if (sensor_fd < 0) { 
        perror("/dev/myhcsr04"); return -1; 
    }
    buzzer_fd = open("/dev/mybuzzer", O_RDWR);
    if (buzzer_fd < 0) { 
        perror("/dev/mybuzzer"); return -1; 
    }
    return 0;
}

static int set_led(int color, int on)
{
    unsigned long cmd;
    int ret;

    /* 색상 번호 1~3을 배열 인덱스 0~2로 바꾼다. */
    if (on) {
        cmd = MY_IOCTL_CMD_LED_ON;
    } else {
        cmd = MY_IOCTL_CMD_LED_OFF;
    }

    ret = ioctl(led_fd[color - 1], cmd);
    if (ret < 0) {
        perror("LED ioctl");
        return -1;
    }
    return 0;
}

static int beep(int hz, int ms)
{
    if (stop) return -1;
    if (ioctl(buzzer_fd, MY_IOCTL_CMD_BUZZER_ON, &hz) < 0) {
        perror("BUZZER_ON"); return -1;
    }
    int ret = sleep_ms(ms);
    if (ioctl(buzzer_fd, MY_IOCTL_CMD_BUZZER_OFF) < 0) {
        perror("BUZZER_OFF"); return -1;
    }
    return ret;
}

static int wait_start(void)
{
    char key;
    ssize_t n = read(key_fd, &key, 1);
    if (n < 0 && errno != EAGAIN && errno != EINTR) {
        perror("KEY read"); return -1;
    }
    puts("Press the physical KEY to start.");

    while (!stop) {
        n = read(key_fd, &key, 1);
        if (n == 1 && key == 'K') {
            return 0;
        }
        if (n < 0 && errno != EAGAIN && errno != EINTR) {
            perror("KEY read"); 
            return -1;
        }
        if (sleep_ms(100) < 0) {
            return -1;
        }
    }
    return -1;
}

static int distance_to_color(double cm)
{
    if (cm >= 5.0 && cm < 15.0) return 1;
    if (cm >= 15.0 && cm < 30.0) return 2;
    if (cm >= 30.0 && cm <= 45.0) return 3;
    return 0;
}

static int measure_color(void)
{
    double cm;
    double age_ms;
    int color;
    int ret;
    struct timespec measured;
    struct timespec now;

    pthread_mutex_lock(&g_mutex);
    cm = g_distance;
    measured = g_measure_time;
    pthread_mutex_unlock(&g_mutex);

    if (cm < 0) {
        printf("Invalid distance\n");
        return 0;
    }

    ret = clock_gettime(CLOCK_MONOTONIC, &now);

    if (ret < 0) {
        return 0;
    }

    /* 4. 측정한 지 얼마나 지났는지 계산 */
    age_ms = (now.tv_sec - measured.tv_sec) * 1000.0
           + (now.tv_nsec - measured.tv_nsec) / 1000000.0;

    /* 5. 너무 오래된 데이터는 사용하지 않음 */
    if (age_ms > 250 || age_ms < 0) {
        printf("Old sensor data\n");
        return 0;
    }

    color = distance_to_color(cm);

    printf("Captured: %.2f cm, color=%d\n", cm, color);

    return color;
}

static void *sensor_thread(void *arg)
{
    int ret;
    int dist_us;
    int running;
    double cm;
    struct timespec measured;
    struct timespec delay;

    (void)arg;

    delay.tv_sec = 0;
    delay.tv_nsec = 100000000L;

    printf("Sensor thread started\n");

    pthread_mutex_lock(&g_mutex);
    running = g_running;
    pthread_mutex_unlock(&g_mutex);

    while (running != 0) {

        /*초음파 거리 측정*/
        dist_us = 0;

        ret = ioctl(sensor_fd, MY_IOCTL_CMD_GET_DIST, &dist_us);

        if (ret < 0) {
            cm = -1.0;
        } 
        else cm = dist_us / 58.0;

        ret = clock_gettime(CLOCK_MONOTONIC, &measured);

        if (ret < 0) {
            cm = -1.0;
            measured.tv_sec = 0;
            measured.tv_nsec = 0;
        }

        /*공유 변수에 측정값 저장*/
        pthread_mutex_lock(&g_mutex);

        g_distance = cm;
        g_measure_time = measured;

        pthread_mutex_unlock(&g_mutex);

        /*다음 측정까지 100ms 대기*/
        nanosleep(&delay, NULL);

        /*계속 실행할지 확인*/
        pthread_mutex_lock(&g_mutex);
        running = g_running;
        pthread_mutex_unlock(&g_mutex);
    }

    printf("Sensor thread terminated\n");

    return NULL;
}

static int show_pattern(const int pattern[], int len)
{
    puts("Remember the LED pattern!");
    for (int i = 0; i < len; i++) {
        if (stop || set_led(pattern[i], 1) < 0) {
            return -1;
        }
        if (sleep_ms(400) < 0 || set_led(pattern[i], 0) < 0) {
            return -1;
        }
        if (sleep_ms(300) < 0) {
            return -1;
        }
    }
    return 0;
}

static int wait_deadline(const struct timespec *deadline)
{
    int ret;
    while (!stop) {
        ret = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, deadline, NULL);
        if (ret == 0) return 0;
        if (ret != EINTR) { 
            errno = ret; 
            perror("clock_nanosleep");
            return -1; 
        }
    }
    return -1;
}

static void close_devices(void)
{
    if (buzzer_fd >= 0) {
        if (ioctl(buzzer_fd, MY_IOCTL_CMD_BUZZER_OFF) < 0) {
            perror("BUZZER_OFF cleanup");
        }
        close(buzzer_fd);
    }
    for (int i = 0; i < 3; i++) {
        if (led_fd[i] >= 0) {
            if (ioctl(led_fd[i], MY_IOCTL_CMD_LED_OFF) < 0) {
                perror("LED_OFF cleanup");
            }
            close(led_fd[i]);
        }
    }
    if (key_fd >= 0) {
        close(key_fd);
    }
    if (sensor_fd >= 0) {
        close(sensor_fd);
    }
}

int main(void)
{
    int pattern[MAX_PATTERN_LEN];
    int answers[MAX_PATTERN_LEN] = {0};
    int pattern_len[LEVEL_COUNT] = {3, 4, 5};
    int slot_sec[LEVEL_COUNT] = {1, 1, 1};
    int score = 0, correct = 1, status = EXIT_FAILURE, ret;
    struct timespec deadline;
    struct sigaction sa = {0};

    sigset_t mask, oldmask;
    int mask_ret;

    /* 1. SIGINT(Ctrl+C), SIGTERM을 받으면 stop을 1로 설정한다. */
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    ret = sigaction(SIGINT, &sa, NULL);
    if (ret < 0) {
        perror("sigaction");
        return EXIT_FAILURE;
    }
    ret = sigaction(SIGTERM, &sa, NULL);
    if (ret < 0) {
        perror("sigaction");
        return EXIT_FAILURE;
    }

    setvbuf(stdout, NULL, _IOLBF, 0);
    
    /* 2. 장치 파일을 열고 LED와 부저를 모두 끈다. */
    ret = open_devices();
    if (ret < 0) {
        goto out;
    }
    for (int i = 1; i <= 3; i++) {
        ret = set_led(i, 0);
        if (ret < 0) {
            goto out;
        }
    }
    ret = ioctl(buzzer_fd, MY_IOCTL_CMD_BUZZER_OFF);
    if (ret < 0) {
        perror("BUZZER_OFF");
        goto out;
    }

    /* 3. 물리 버튼을 누를 때까지 대기한다. */
    ret = wait_start();
    if (ret < 0) {
        goto out;
    }

    /* 센서 스레드는 종료 시그널을 직접 받지 않도록 설정 */
    sigemptyset(&mask);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGTERM);

    ret = pthread_sigmask(SIG_BLOCK, &mask, &oldmask);

    if (ret != 0) {
        printf("pthread_sigmask error: %d\n", ret);
        goto out;
    }

    /* 센서 스레드 생성 */
    ret = pthread_create(&thread_id, NULL, sensor_thread, NULL);

    if (ret == 0) {
        thread_created = 1;
    }

    /* 메인 스레드는 다시 시그널을 받을 수 있도록 복구 */
    mask_ret = pthread_sigmask(SIG_SETMASK, &oldmask, NULL);

    if (ret != 0) {
        printf("pthread_create error: %d\n", ret);
        goto out;
    }

    if (mask_ret != 0) {
        printf("pthread_sigmask error: %d\n", mask_ret);
        goto out;
    }

    /* 4. 랜덤 정답 배열을 만든다: 1=빨강, 2=노랑, 3=초록. */
    srand(time(NULL));

    /*3단계 반복*/
    for (int level = 0; level < LEVEL_COUNT; level++) {

        int len = pattern_len[level];
        int sec = slot_sec[level];

        correct = 1;

        printf("LEVEL %d\n", level + 1);

        /*랜덤 패턴 생성*/
        for (int i = 0; i < len; i++) {
            pattern[i] = rand() % 3 + 1;
        }

        /*시작음*/
        ret = beep(523, 150);
        if (ret < 0) {
            goto out;
        }

        ret = beep(784, 150);
        if (ret < 0) {
            goto out;
        }

        /*LED 패턴 제시*/
        ret = show_pattern(pattern, len);
        if (ret < 0) {
            goto out;
        }

        /*입력 시작 시각 기록*/
        puts("INPUT START!");

        ret = clock_gettime(CLOCK_MONOTONIC, &deadline);
        if (ret < 0) {
            perror("clock_gettime");
            goto out;
        }

        /*사용자 입력 자동 등록*/
        for (int i = 0; i < len; i++) {

            printf("Input %d/%d: %d seconds\n",i + 1, len, sec);
            deadline.tv_sec += sec;
            ret = wait_deadline(&deadline);
            if (ret < 0 || stop) {
                goto out;
            }
            answers[i] = measure_color();
            if (stop) {
                goto out;
            }
            ret = beep(2200, 80);
            if (ret < 0) {
                goto out;
            }
            printf("Registered %d/%d\n", i + 1, len);
        }

        /*모든 입력과 정답 비교*/
        for (int i = 0; i < len; i++) {
            if (answers[i] != pattern[i]) {
                correct = 0;
            }
        }

        /*하나라도 오답이면 게임 종료*/
        if (correct == 0) {
            puts("GAME OVER!");
            ret = beep(330, 250);
            if (ret < 0) {
                goto out;
            }

            ret = beep(220, 250);
            if (ret < 0) {
                goto out;
            }
            break;
        }

        /*모두 정답이면 점수 누적*/
        score += len * 100;

        printf("LEVEL CLEAR! SCORE: %d\n", score);

        ret = beep(784, 150);
        if (ret < 0) {
            goto out;
        }

        ret = beep(1047, 200);
        if (ret < 0) {
            goto out;
        }
        if (level < LEVEL_COUNT - 1) {

            printf("Next level in 3 seconds...\n");

            ret = sleep_ms(3000);

            if (ret < 0) {
                goto out;
            }
        }
    }

    /*모든 단계 성공*/
    if (score == 1200) {
        puts("GAME CLEAR!");
    }

    printf("FINAL SCORE: %d / 1200\n", score);
    status = EXIT_SUCCESS;

    out:
        if (thread_created == 1) {

            /* 센서 스레드에 종료 요청 */
            pthread_mutex_lock(&g_mutex);
            g_running = 0;
            pthread_mutex_unlock(&g_mutex);

            /* 센서 스레드가 완전히 종료될 때까지 대기 */
            ret = pthread_join(thread_id, NULL);

            if (ret != 0) {
                fprintf(stderr, "pthread_join error: %d\n", ret);
                return EXIT_FAILURE;
            }
        }  

        /* 뮤텍스 제거 */
        pthread_mutex_destroy(&g_mutex);

        /* 모든 장치 닫기 */
        close_devices();

        if (stop) {
            puts("Stopped. Outputs off requested.");
            return 130;
        }
    return status;
}

