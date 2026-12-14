# 거리 패턴 기억력 게임 — SW 상위설계서

> Distance Pattern Game · v4.0 최종 구현 반영본 · 2026-12-14
>
> Raspberry Pi 5 / C / Embedded Linux / 교육 프로젝트

## 1. 프로젝트 목적 및 범위

3색 LED로 제시된 순서를 기억하고, 손을 초음파 센서 앞의 지정 거리로 이동하여 제한 시간 안에 입력하는 체험형 게임이다. 순서 기억, 공간 감각, 손의 빠른 이동을 활용한다. 실제 인지 개선이나 재활 효과를 검증한 장치는 아니다. GUI 없이 터미널, LED, KEY, 부저를 사용한다. 기존 수업의 EX15-01, EX90-01, EX90-02를 재사용하고 필요한 기능만 확장하였다.

- 필수: 프로세스 생성, 시그널, 스레드.
- 추가: 커널 원자변수, Wait Queue, timeout, 플랫폼 드라이버 및 DT, 문자 디바이스 확장, 사용자 영역 mutex 및 시간 제어, 셸 스크립트 기반 초기 설정 자동화.
- 범위 제외: 자동 재시작, 커널 타이머/워크큐 기반 센서 주기 제어, threaded IRQ, GUI, 별도 KEY 입력 스레드.
- 제출: 2026-12-15(화) 09:00. 난이도 40%, 완성도 60% (수업 안내 기준).

## 2. 시스템 구성

```mermaid
flowchart TD
    P["start · launcher.c / 부모"] -->|fork + execl| G["distance_game / 자식 프로세스"]
    G --> M["main 스레드 / 게임 진행"]
    G --> S["sensor_thread / 거리 측정"]
    S -->|거리와 시각 기록| D["g_distance / g_measure_time / g_running"]
    D -->|mutex로 보호하여 읽기| M
    M -->|read / ioctl| L["devtest.ko / LED 3개 + KEY"]
    M -->|ioctl| B["buzzertest.ko / PWM 부저"]
    S -->|GET_DIST ioctl| H["hcsr04test.ko / 초음파"]
    L --> LG["GPIO17 / 22 / 23 / 16"]
    H --> HG["TRIG GPIO27 / ECHO GPIO20"]
    B --> BG["GPIO18 / PWM0 CH2"]
    G -.->|종료 상태| P
```

부모는 장치 파일을 직접 열지 않는다. 자식의 메인 스레드가 KEY와 LED, 부저를 처리하고 센서 스레드만 GET_DIST를 호출한다. `waitpid()`는 부모가 자식을 회수하는 데 사용한다.

### 2.1 하드웨어 인터페이스

| 장치 | BCM GPIO | 물리 핀 | 디바이스 파일 | Major:Minor |
|---|---:|---:|---|---|
| 빨강 LED | 17 | 11 | `/dev/mydev` | 120:0 |
| 노랑 LED | 22 | 15 | `/dev/mydev1` | 120:1 |
| 초록 LED | 23 | 16 | `/dev/mydev2` | 120:2 |
| KEY | 16 | 36 | `/dev/mydev3` | 120:3 |
| HC-SR04 TRIG | 27 | 13 | `/dev/myhcsr04` | 120:4 |
| HC-SR04 ECHO | 20 | 38 | 위와 동일 | 120:4 |
| PWM 부저 | 18 | 12 | `/dev/mybuzzer` | 120:8 |

LED 직렬 저항, 공통 GND, KEY 회로 및 초음파 센서 전원 연결을 확인한다. HC-SR04의 5V Echo 출력은 GPIO에 직접 연결하지 않고 3.3V 수준으로 변환한다. 전원을 끈 뒤 배선을 변경한다. 표는 기존 배선 기록과 소스 기준이며 실제 전압 측정 결과는 아니다.

### 2.2 디바이스 트리 및 드라이버

| 디렉토리 | 모듈 | DT overlay | 역할 |
|---|---|---|---|
| `drivers/led_key/` | `devtest.ko` | `my-pdev.dtbo` | 3색 GPIO 출력, KEY falling-edge IRQ |
| `drivers/sensor/` | `hcsr04test.ko` | `my-hcsr04.dtbo` | TRIG 10µs 출력, ECHO rising/falling IRQ |
| `drivers/buzzer/` | `buzzertest.ko` | `my-buzzer.dtbo` | PWM0 CH2, 주파수에 따른 음 출력 |

세 드라이버는 기존 플랫폼 드라이버 구조를 활용한다. LED 및 센서는 RP1 레지스터 리소스를 매핑하며 부저는 PWM 리소스를 사용한다. APP은 폴더 경로가 아니라 `/dev` 장치 파일을 통해 접근한다.

## 3. 기능 요구사항 및 게임 규칙

| ID | 기능 | 최종 구현 기준 |
|---|---|---|
| F01 | 시작 | KEY 1회로 시작, 시작음 재생 |
| F02 | 패턴 생성 | 단계별 신규 랜덤 배열, 색 1~3, 동일 색 반복 허용 |
| F03 | 패턴 제시 | LED 400ms ON / 300ms OFF |
| F04 | 거리 선택 | 아래 거리 구간으로 색상 판정 |
| F05 | 자동 입력 | 각 단계에서 1초 간격으로 최근 거리값의 색 저장, 등록음 출력 |
| F06 | 일괄 채점 | 모든 입력 후 두 배열 비교; 중간 정오답은 출력하지 않음 |
| F07 | 단계 상승 | 모두 일치 시 점수 누적, 성공음 후 다음 단계 전 3초 대기 |
| F08 | 실패 | 오답·무효값 포함 시 실패음 및 최종 점수 후 종료 |
| F09 | 전체 성공 | 1,200점 달성 시 GAME CLEAR 및 최종 점수 출력 |
| F10 | 종료 | 정상/오답 종료와 SIGINT/SIGTERM 처리 시 스레드 종료 및 장치 정리 |

| 색상 | 값 | 유효 거리 |
|---|---:|---|
| 🔴 빨강 | 1 | 5cm 이상, 15cm 미만 |
| 🟡 노랑 | 2 | 15cm 이상, 30cm 미만 |
| 🟢 초록 | 3 | 30cm 이상, 45cm 이하 |
| 무효 | 0 | 그 외 거리, 센서 오류 또는 오래된 측정값 |

| 단계 | 패턴 길이 | 입력당 제한 | 전체 입력 시간 | 단계 점수 | 누적 점수 |
|---|---:|---:|---:|---:|---:|
| LEVEL 1 | 3 | 1초 | 3초 | 300 | 300 |
| LEVEL 2 | 4 | 1초 | 4초 | 400 | 700 |
| LEVEL 3 | 5 | 1초 | 5초 | 500 | 1,200 |

총 입력 시간 12초, LED 제시 8.4초, 단계 사이 대기 6초, 시작음/성공음/마지막 등록음 등을 포함하여 정상 클리어 시 KEY 대기를 제외하면 약 28초(스케줄링 등에 따라 달라짐). 각 슬롯은 절대 시각을 기준으로 하므로 중간 등록음은 다음 슬롯 시간 안에 포함된다.

### 3.1 게임 흐름

```mermaid
flowchart TD
    A[장치 열기 및 출력 OFF] --> B[KEY 시작 대기]
    B --> C[센서 스레드 생성]
    C --> D[단계별 랜덤 패턴 생성 및 시작음]
    D --> E[LED 패턴 제시]
    E --> F[1초마다 거리 색상 자동 등록 및 등록음]
    F --> H{단계의 입력 모두 완료?}
    H -->|아니오| F
    H -->|예| I{패턴과 입력 모두 일치?}
    I -->|아니오| J[실패음 / GAME OVER]
    I -->|예| K[점수 누적 / 성공음]
    K --> L{3단계 완료?}
    L -->|아니오| N[3초 대기]
    N --> D
    L -->|예| O[GAME CLEAR]
    J --> Q[FINAL SCORE 출력]
    O --> Q
    Q --> R[센서 종료 요청 / join / 장치 OFF 및 close]
```

시그널 또는 장치 오류 시 `goto out`을 통해 정리 구간으로 이동한다. 종료 요청 경로는 일반 채점 흐름과 별도이다. 한 판이 끝나면 프로그램은 종료되며 `./start`로 재실행한다.

### 3.2 부저 출력 설정

| 이벤트 | 주파수 및 시간 |
|---|---|
| 각 단계 시작 | 523Hz/150ms → 784Hz/150ms |
| 입력 등록 | 2200Hz/80ms |
| 단계 성공 (최종 단계 포함) | 784Hz/150ms → 1047Hz/200ms |
| 실패 | 330Hz/250ms → 220Hz/250ms |

최종 클리어는 별도의 새로운 멜로디가 아니라 마지막 단계 성공음과 `GAME CLEAR!` 출력으로 구분된다. 단계 사이 대기는 `Next level in 3 seconds...` 1회 출력 후 3초 대기이며 초 단위 카운트다운 출력은 아니다.

## 4. 변수 설계

### 4.1 `app/main.c`

| 변수 / 자료형 | 범위 | 의미 / 초기값 |
|---|---|---|
| `MAX_PATTERN_LEN`, `LEVEL_COUNT` | 매크로 | 5, 3 |
| `pattern[5]` / `int` | main 지역 | 정답 배열(색 1~3) |
| `answers[5]` / `int` | main 지역 | 입력 배열, 초기 0 |
| `pattern_len[3]` / `int` | main 지역 | {3,4,5} |
| `slot_sec[3]` / `int` | main 지역 | {1,1,1} |
| `score`, `correct`, `status`, `ret` / `int` | main 지역 | 누적 점수, 일치 여부, 프로그램 종료값, 함수 실행 결과 |
| `deadline` / `struct timespec` | main 지역 | 입력 등록 목표 시각 |
| `led_paths[]`, `led_fd[]` | 파일 범위 | LED 경로 및 열린 파일 디스크립터(-1 초기값) |
| `key_fd`, `sensor_fd`, `buzzer_fd` / `int` | 파일 범위 | 장치 FD, 초기 -1 |
| `stop` / `volatile sig_atomic_t` | 파일 범위 | 종료 시그널 수신 시 1 |
| `thread_id` / `pthread_t` | 전역 | 센서 스레드 식별자 |
| `thread_created` / `int` | 전역 | 생성 성공 여부, 초기 0 |
| `g_mutex` / `pthread_mutex_t` | 전역 | 공유 데이터 보호 |
| `g_distance` / `double` | 전역 공유 | 최근 거리(cm), 초기 -1.0, 오류 -1.0 |
| `g_measure_time` / `struct timespec` | 전역 공유 | 측정 완료 시각(CLOCK_MONOTONIC) |
| `g_running` / `int` | 전역 공유 | 1 실행, 0 종료 요청 |
| `dist_us`, `cm`, `running`, `measured`, `delay` | sensor_thread 지역 | 측정 원본, 거리, 실행 상태 사본, 측정 시각, 100ms 대기 |
| `mask`, `oldmask` / `sigset_t` | main 지역 | 시그널 차단 목록 및 기존 마스크 |

`g_distance`, `g_measure_time`, `g_running`은 사용자 영역의 공유 변수이며 드라이버 내부 변수가 아니다. 읽기·쓰기 양쪽에서 동일한 mutex를 사용한다. `ioctl()`과 대기 중에는 mutex를 유지하지 않는다.

### 4.2 `app/launcher.c`

| 변수 | 자료형 | 의미 |
|---|---|---|
| `pid` | `pid_t` | fork 반환값(자식 0 / 부모 자식 PID / 실패 -1) |
| `ret` | `pid_t` | waitpid 반환값 |
| `status` | `int` | 자식 종료 정보(인코딩된 값) |
| `exit_code` | `int` | WEXITSTATUS로 추출한 종료 코드 |

### 4.3 드라이버 주요 상태

| 모듈 | 변수 | 역할 |
|---|---|---|
| devtest | `led_gpio[]` | minor 0~2 → GPIO 17,22,23 매핑 |
| devtest | `my_flag` / `atomic_t` | KEY 이벤트 latch, 0 없음 / 1 있음 |
| devtest | `my_waitqueue` | KEY 이벤트 대기 큐 |
| hcsr04test | `my_flag`, `isr_count`, `dist_us` | 응답 완료 여부, 에지 횟수, Echo 펄스폭(µs) |
| hcsr04test | `my_waitqueue` | Echo 응답 대기 큐 |
| buzzertest | `buzzer_pwm` | PWM 디바이스 핸들 |

KEY의 `count`는 인터럽트 로그용이며 원자변수로 변경한 대상은 `my_flag`이다. 여러 버튼 이벤트는 단일 latch에 합쳐질 수 있다.

## 5. 함수 설계

### 5.1 APP 함수 목록

| 함수 | 입력 | 반환 | 역할 |
|---|---|---|---|
| `on_signal(int sig)` | 시그널 번호 | 없음 | stop=1 설정 |
| `sleep_ms(int ms)` | 밀리초 | 0 / -1 | nanosleep, EINTR 처리 |
| `open_devices(void)` | 없음 | 0 / -1 | 장치 파일 6개 open |
| `set_led(int color, int on)` | 색 1~3, ON/OFF | 0 / -1 | 해당 LED fd로 ioctl |
| `beep(int hz, int ms)` | 주파수, 지속 시간 | 0 / -1 | 부저 ON → 대기 → OFF |
| `wait_start(void)` | 없음 | 0 / -1 | KEY nonblocking read, 100ms 간격 확인 |
| `distance_to_color(double cm)` | 거리(cm) | 0~3 | 색상 구간 판정 |
| `measure_color(void)` | 없음 | 0~3 | mutex로 스냅샷 읽기, 신선도 검사 및 색 판정 |
| `sensor_thread(void *arg)` | NULL | NULL | GET_DIST 반복, 거리/시각 저장, 실행 상태 확인 |
| `show_pattern(const int pattern[], int len)` | 정답 배열, 길이 | 0 / -1 | LED 순차 점멸 |
| `wait_deadline(const struct timespec *deadline)` | 목표 시각 주소 | 0 / -1 | 절대 시간 대기 |
| `close_devices(void)` | 없음 | 없음 | 열린 장치 출력 OFF 및 close |
| `main(void)` | 없음 | 0 / 실패 코드 / 130 | 전체 게임, 스레드 관리 및 정리 |

### 5.2 프로세스 및 시그널 흐름

1. `start`가 SIGINT를 무시하도록 설정하고 fork한다.
2. 자식은 SIGINT 기본 동작을 복원하고 execl로 `./distance_game`을 실행한다. execl 성공 시 기존 프로그램으로 돌아오지 않는다.
3. 부모는 waitpid로 기다리며 EINTR일 때만 재호출한다. WIFEXITED와 WEXITSTATUS로 정상 종료 절차의 종료값을 전달한다. 비정상 시그널 종료는 EXIT_FAILURE로 처리한다.
4. 게임은 sigaction으로 SIGINT/SIGTERM 핸들러를 등록한다. 센서 생성 전에 두 시그널을 차단하고, 생성 후 메인의 마스크를 복구한다.
5. 핸들러는 stop만 설정한다. 메인 정리 흐름에서 g_running=0 → pthread_join → mutex destroy → LED/부저 OFF 및 close를 수행한다. 일반 게임 결과는 승패와 관계없이 0, 처리된 종료 요청은 130을 반환한다. pthread_join 실패 경로는 EXIT_FAILURE를 즉시 반환하므로 그 예외 상황에서 장치 정리를 보장하지는 않는다.

### 5.3 센서 스레드 및 시간 제어

```mermaid
sequenceDiagram
    participant M as main
    participant S as sensor_thread
    participant K as hcsr04test.ko
    M->>S: pthread_create
    loop 측정 완료 후 100ms 대기
        S->>K: GET_DIST ioctl, &dist_us
        K-->>S: Echo 펄스폭 또는 오류
        S->>S: cm 계산 / monotonic 시각 기록
        S->>S: mutex lock / 공유값 기록 / unlock
    end
    M->>M: deadline까지 절대시간 대기
    M->>M: mutex lock / 거리·시각 읽기 / unlock
    M->>M: age_ms 검사 후 색상 저장 / 등록음
    M->>S: mutex로 g_running=0
    S-->>M: 종료 및 pthread_join
```

`cm = dist_us / 58.0`으로 거리로 변환한다. 측정값이 오류(-1) 또는 측정 완료 시각 기준 250ms 초과/음수 나이면 무효 색 0을 등록한다. 현재 방식은 제한 시각에 가까운 최근 샘플을 읽는 방식이며 정확히 그 순간 측정한 값이라고 보장하지 않는다.

### 5.4 드라이버 함수 및 변경 범위

| 파일 | 주요 함수 | 역할 / 변경 |
|---|---|---|
| `drivers/led_key/devtest.c` | `led_init`, `led_on`, `led_off`, `device_ioctl` | 기존 단일 LED 예제를 3색 minor별 제어로 확장 |
| 위 파일 | `key_isr`, `device_read` | atomic_set 및 wake_up, atomic_xchg로 이벤트 소비, K 1바이트 반환. blocking 및 nonblocking 분기 |
| `drivers/sensor/hcsr04test.c` | `device_ioctl`, `hcsr04_isr` | 기존 Trigger/Echo 측정 재사용, 100ms timeout 및 오류 반환 추가 |
| `drivers/buzzer/buzzertest.c` | `buzzer_on`, `buzzer_off`, `device_ioctl` | 기존 PWM 예제 재사용(50% duty, 주파수 제어) |
| 세 드라이버 | `driver_probe`, `driver_remove` 등 | 플랫폼 장치 바인딩, 문자 장치 등록 및 리소스 초기화/해제 |

### 5.5 공통 ioctl 인터페이스 (`app/game_ioctl.h`)

| 명령 | 정의 | 데이터 |
|---|---|---|
| LED_ON | `_IO('k', 4)` | 없음 |
| LED_OFF | `_IO('k', 5)` | 없음 |
| GET_DIST | `_IOR('m', 1, int)` | `&dist_us`로 결과 수신 |
| BUZZER_ON | `_IOW('k', 8, int)` | `&hz`로 주파수 전달 |
| BUZZER_OFF | `_IO('k', 9)` | 없음 |

## 6. 소스 구조

```text
distance_pattern_game/
├── app/
│   ├── main.c
│   ├── launcher.c
│   ├── game_ioctl.h
│   ├── Makefile
│   └── setup.sh       # 재부팅 후 드라이버/노드/APP 초기 설정
├── drivers/
│   ├── led_key/    # devtest.c, apptest.c, my_ioctl.h, Makefile, DTS/DTBO
│   ├── sensor/     # hcsr04test.c, apptest.c, my_ioctl.h, Makefile, DTS/DTBO
│   └── buzzer/     # buzzertest.c, apptest.c, my_ioctl.h, Makefile, DTS/DTBO
├── README.md
└── docs/
    ├── PROJECT_PLAN.md
    └── DEV_LOG.md
```

v4.0 ZIP에는 백업 `.bak` 4개와 커널 빌드 결과물(`.ko`, `.o`, `.mod*`, `.cmd` 등)이 포함되어 있다. 소스 보관용 복사본에서는 백업 및 재생성 가능한 빌드 결과물을 제외하고 DTS/DTBO, Makefile, apptest.c는 유지한다. 기존 ZIP의 README는 초기 상태이므로 별도 갱신본을 작성한다. 원본 ZIP 및 C 소스는 변경하지 않았다. 상위설계서는 제출 필수 파일이 아닌 개인 학습/포트폴리오 문서이다.

## 7. 빌드 및 실행

Raspberry Pi 5, 실제 시험 커널 `6.6.62+rpt-rpi-2712` 기준. 실행에는 현재 커널에 대응하는 빌드 디렉토리 및 헤더, gcc, aarch64-linux-gnu-gcc, make, dtoverlay가 필요하다. DTBO는 ZIP에 포함되어 있다. 다른 커널의 기존 .ko를 그대로 사용하지 않는다.

### 7.1 재부팅 직후 초기 설정 및 실행

압축을 푼 프로젝트 경로에 맞춰 이동한다. 아래는 기존 Raspberry Pi 작업 경로 예시다.

```bash
cd ~/work/practice/distance_pattern_game/app
bash setup.sh
sudo ./start
```

`app/setup.sh`는 app 디렉토리에서 실행한다. `set -e`로 명령 실패 시 중단하며 다음 작업을 순서대로 수행한다.

| 순서 | 폴더 | 작업 |
|---|---|---|
| 1 | `../drivers/led_key` | make → dtoverlay -d . my-pdev → insmod devtest.ko |
| 2 | `../drivers/sensor` | make → dtoverlay -d . my-hcsr04 → insmod hcsr04test.ko |
| 3 | `../drivers/buzzer` | make → dtoverlay -d . my-buzzer → insmod buzzertest.ko |
| 4 | 해당 시스템의 `/dev` | mknod로 120:0, 1, 2, 3, 4, 8 장치 파일 생성 |
| 5 | `../../app` | make로 distance_game 및 start 빌드, Setup complete. 출력 |

스크립트는 중복 적재/노드 존재 여부를 검사하지 않는다. 재부팅 직후 장치 설정이 없는 상태에서 한 번만 실행한다. 이미 일부 설정이 존재하거나 스크립트가 중간에 실패한 경우 아래 명령으로 상태를 확인하고 누락된 설정만 수행한다. 같은 이름/번호를 사용하는 다른 교육 예제 모듈을 동시에 적재하지 않는다.

```bash
lsmod | grep -E 'devtest|hcsr04test|buzzertest'
sudo dtoverlay -l
ls -l /dev/mydev* /dev/myhcsr04 /dev/mybuzzer
```

### 7.2 반복 실행 및 APP 수정

초기 설정을 완료한 app 디렉토리에서 `sudo ./start`만 실행한다. APP 소스 수정 후에는 `make`를 먼저 실행한다. Windows PC만 재시작하고 Pi가 계속 실행 중이라면 드라이버 재설정은 필요하지 않다. 드라이버가 변경된 경우에는 게임을 종료하고 기존 모듈을 제거한 후 변경된 모듈을 다시 빌드 및 적재한다.

### 7.3 보조 스크립트의 역할

`setup.sh`는 부팅 시 자동으로 실행되는 서비스가 아니라 사용자가 호출하는 초기 설정 스크립트다. C 게임 소스는 초기 설정과 독립되어 있다. `bash setup.sh`로 실행하므로 스크립트 실행 권한을 따로 부여할 필요가 없으며, 내부의 dtoverlay/insmod/mknod에 sudo를 사용한다. 장치 파일 접근 권한이 있는 계정은 `./start`로 실행할 수 있다.

## 8. 구현 변경 이력 및 검증 결과

| 항목 | 초기 계획 → 최종 변경 |
|---|---|
| 입력 | KEY 매회 확정 → 시간 기반 자동 등록, KEY는 시작 전용 |
| 제한 시간 | 5초 → 4/3/2초 → 실사용 피드백 반영 1/1/1초 |
| 점수 | 단계 수 → 단계별 300/400/500점, 최대 1,200점 |
| LED | 초기 500/300ms → 최종 400/300ms |
| 단계 전환 | 준비 시간 없음 → 3초 대기 |
| 센서 | 단일 측정 → APP 전담 스레드의 반복 측정 및 mutex |
| 실행 | distance_game 직접 실행 → start의 자식 프로세스로 실행 |
| 초기 설정 | 장치별 수동 명령 → app/setup.sh로 빌드/적재/노드 생성 자동화 |

| 시험 | 확인된 결과 / 한계 |
|---|---|
| LED, KEY, 초음파, 부저 개별 동작 | 사용자 실물 테스트 성공 보고 |
| 3단계 순차 게임 | 1,200점 만점 및 오답/무효값으로 실패 확인(이전 버전 포함) |
| 스레드 통합 | started / terminated 로그, 1,200점 성공 |
| Ctrl+C 직접 실행 | distance_game에서 terminated 및 종료 코드 130 확인 |
| launcher 통합 | start로 1초 제한 게임 만점 및 Game exit code: 0 확인 |
| 최종 v4.0 APP 빌드 | 제공 ZIP에서 별도 Linux 환경 GCC로 make 성공, 경고 없음; bash -n setup.sh 통과 |
| 센서 timeout | 소스 구현 확인, 의도적 무응답 및 회복 실물 시험 결과는 미확인 |
| start를 통한 Ctrl+C | 최종 확인 필요 |
| 재부팅 후 전체 설치 | 2026-12-14 사용자 로그: bash setup.sh → Setup complete. → sudo ./start → 1,200점 → Sensor thread terminated → Game exit code: 0 확인 |

남은 검증: 최종 start에서 Ctrl+C 시 exit code 130 및 모든 출력 OFF, 센서 오류/timeout 재확인, 제출용 ZIP과 동작 소스 일치 확인. 재부팅 복구는 사용자 실물 로그로 확인했으나 별도 보드에서 동일 절차를 재실행하지는 않았다. 부모 PID에만 SIGTERM을 보낼 때 자식으로 전달하는 기능, 늦은 Echo에 대한 추가 동기화, KEY 디바운스는 구현하지 않았다. SIGKILL에서는 사용자 영역 정리를 보장할 수 없다. 이러한 기능을 구현했다고 기록하지 않는다. 커널 드라이버 재빌드 및 전체 배선 테스트는 이 문서 작성 환경에서 수행하지 않았다.

## 9. 시연 및 제출

- 시연: KEY → 랜덤 패턴 → 1초 입력 → 단계 성공 → 3초 대기 → 최종 점수, 별도 오답 또는 Ctrl+C 종료.
- 소스코드.zip, 시연영상.mp4, 구현요약.txt를 수업 지정 이름으로 묶어 2026-12-15 09:00까지 제출. 기획서는 제출 ZIP에 넣지 않는다. 상위설계서는 별도의 포트폴리오 및 복습 문서로 관리한다.
- 참고: 제공된 교육 예제 및 기존 기획서 v0.3, 구현요약 v0.3, 최종 v4.0 ZIP, 사용자 실행 로그. 공개 포트폴리오의 구성 참고: https://github.com/ykd330/Project-MotorControl (내용은 본 프로젝트의 실제 구현으로 작성).
